#include "kadoka/kirari_policy/flow_features.hpp"

#include "kadoka/attack.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::shogi::kirari {

namespace {

/*
{
  "責務": { "square_at": "盤の添字（0 から 80）を升に直す" },
  "処理": ["添字を 9 で割った商を段、余りを筋として 1 から 9 の値にする（square_index の逆写像）"],
  "引数": { "index": "盤の添字" },
  "戻り値": { "square": "その添字の升" }
}
*/
Square square_at(std::size_t index) {
    return Square{static_cast<std::uint8_t>(index % 9U + 1U), static_cast<std::uint8_t>(index / 9U + 1U)};
}

/*
{
  "責務": { "opponent": "手番の反対色を返す" },
  "引数": { "side": "色" },
  "戻り値": { "color": "反対の色" }
}
*/
Color opponent(Color side) {
    return side == Color::Black ? Color::White : Color::Black;
}

/*
{
  "責務": { "count_changes": "2 つの利きの地図の間で、利きが新たに付いた升数と消えた升数を数える" },
  "処理": [
    "全ての升について、後で有って前で無いものを gained、前で有って後で無いものを lost として数える"
  ],
  "引数": {
    "before": "前の局面の利きの有無（1 色分）",
    "after": "後の局面の利きの有無（同じ色）"
  },
  "戻り値": { "changes": "gained と lost の組。順に first と second" }
}
*/
std::pair<int, int> count_changes(const std::array<bool, kFlowSquareCount>& before,
                                  const std::array<bool, kFlowSquareCount>& after) {
    int gained = 0;
    int lost = 0;
    for (std::size_t i = 0; i < kFlowSquareCount; ++i) {
        if (!before[i] && after[i]) {
            ++gained;
        } else if (before[i] && !after[i]) {
            ++lost;
        }
    }
    return {gained, lost};
}

/*
{
  "責務": { "slot_between": "前後 2 局面の組から、手番基準の利きの増減スロットを作る" },
  "処理": [
    "前後の利きの地図を求め、現局面の手番の色と相手の色について増減を数える",
    "存在を true にする"
  ],
  "引数": {
    "before": "前の局面",
    "after": "後の局面",
    "self": "現局面の手番の色"
  },
  "戻り値": { "slot": "その組の利きの増減" }
}
*/
FlowSlot slot_between(const Position& before, const Position& after, Color self) {
    const ControlMap before_map = control_map(before);
    const ControlMap after_map = control_map(after);
    const auto self_index = static_cast<std::size_t>(self);
    const auto enemy_index = static_cast<std::size_t>(opponent(self));
    const auto [gained_self, lost_self] = count_changes(before_map[self_index], after_map[self_index]);
    const auto [gained_enemy, lost_enemy] = count_changes(before_map[enemy_index], after_map[enemy_index]);
    FlowSlot slot;
    slot.present = true;
    slot.gained_self = gained_self;
    slot.lost_self = lost_self;
    slot.gained_enemy = gained_enemy;
    slot.lost_enemy = lost_enemy;
    return slot;
}

} // namespace

ControlMap control_map(const Position& position) {
    ControlMap map{};
    for (std::size_t index = 0; index < kFlowSquareCount; ++index) {
        const Square square = square_at(index);
        map[static_cast<std::size_t>(Color::Black)][index] = is_square_attacked(position, square, Color::Black);
        map[static_cast<std::size_t>(Color::White)][index] = is_square_attacked(position, square, Color::White);
    }
    return map;
}

std::vector<FlowSlot> control_flow_slots(std::span<const Position> history, std::uint32_t history_length) {
    if (history.empty()) {
        throw std::invalid_argument("history must not be empty");
    }
    if (history_length > kMaxHistoryLength) {
        throw std::invalid_argument("history_length exceeds kMaxHistoryLength");
    }
    // 現局面の手番を基準にする。先後反転した同形の局面で同じ増減になるため
    const Color self = history.back().side_to_move();
    std::vector<FlowSlot> slots(history_length);
    const std::size_t count = history.size();
    for (std::size_t k = 0; k < history_length; ++k) {
        // k 番目の組は末尾から k+1 個前と k 個前。履歴が足りなければ欠損のまま残す
        if (k + 2U > count) {
            break;
        }
        slots[k] = slot_between(history[count - 2U - k], history[count - 1U - k], self);
    }
    return slots;
}

std::vector<double> flow_slot_values(const std::vector<FlowSlot>& slots) {
    std::vector<double> values;
    values.reserve(slots.size() * kFlowSlotDim);
    const auto scale = static_cast<double>(kFlowSquareCount);
    for (const FlowSlot& slot : slots) {
        values.push_back(static_cast<double>(slot.gained_self) / scale);
        values.push_back(static_cast<double>(slot.lost_self) / scale);
        values.push_back(static_cast<double>(slot.gained_enemy) / scale);
        values.push_back(static_cast<double>(slot.lost_enemy) / scale);
        values.push_back(slot.present ? 1.0 : 0.0);
    }
    return values;
}

} // namespace kadoka::shogi::kirari
