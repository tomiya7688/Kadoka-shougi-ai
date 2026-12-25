#undef NDEBUG
#include "kadoka/kirari_policy/flow_features.hpp"
#include "kadoka/kirari_policy/kirari_policy.hpp"
#include "kadoka/movegen.hpp"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::kirari;

namespace {

// {
//   責務: [find_step: 盤上の駒の移動（from から to）を合法手から探す],
//   引数: [position: 局面] [from_file: 元の筋] [from_rank: 元の段] [to_file: 先の筋] [to_rank: 先の段],
//   戻り値: [見つかった手。無ければ例外]
// }
Move find_step(const Position& position, std::uint8_t from_file, std::uint8_t from_rank, std::uint8_t to_file,
               std::uint8_t to_rank) {
    for (const Move& move : generate_legal_moves(position)) {
        if (move.from && move.from->file == from_file && move.from->rank == from_rank && move.to.file == to_file &&
            move.to.rank == to_rank) {
            return move;
        }
    }
    throw std::logic_error("expected step is not legal in the fixture");
}

// {
//   責務: [legal_chain: 初期局面から合法手の先頭を繰り返して、決定的な局面列を作る],
//   引数: [plies: 進める手数],
//   戻り値: [初期局面から始まる局面列（plies + 1 個）]
// }
std::vector<Position> legal_chain(std::size_t plies) {
    std::vector<Position> chain{Position::startpos()};
    for (std::size_t i = 0; i < plies; ++i) {
        const std::vector<Move> moves = generate_legal_moves(chain.back());
        assert(!moves.empty());
        chain.push_back(chain.back().after_move(moves.front()));
    }
    return chain;
}

// {
//   責務: [same_slots: 2 つのスロット列が全成分で一致するかを判定する],
//   引数: [lhs: 一方のスロット列] [rhs: もう一方のスロット列],
//   戻り値: [全成分が一致すれば true]
// }
bool same_slots(const std::vector<FlowSlot>& lhs, const std::vector<FlowSlot>& rhs) {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        if (lhs[i].present != rhs[i].present || lhs[i].gained_self != rhs[i].gained_self ||
            lhs[i].lost_self != rhs[i].lost_self || lhs[i].gained_enemy != rhs[i].gained_enemy ||
            lhs[i].lost_enemy != rhs[i].lost_enemy) {
            return false;
        }
    }
    return true;
}

// {
//   責務: [count_attacked: 1 色について、利きのある升数を数える],
//   引数: [map: 利きの地図] [color: 色の添字],
//   戻り値: [利きのある升数]
// }
int count_attacked(const ControlMap& map, std::size_t color) {
    int count = 0;
    for (const bool attacked : map[color]) {
        count += attacked ? 1 : 0;
    }
    return count;
}

} // namespace

int main() {
    // 不正な入力は拒否する（空の履歴、H の上限超え）
    {
        const std::vector<Position> empty;
        bool rejected_empty = false;
        try {
            (void)control_flow_slots(empty, 2);
        } catch (const std::invalid_argument&) {
            rejected_empty = true;
        }
        assert(rejected_empty);

        const std::vector<Position> one{Position::startpos()};
        bool rejected_long = false;
        try {
            (void)control_flow_slots(one, kMaxHistoryLength + 1U);
        } catch (const std::invalid_argument&) {
            rejected_long = true;
        }
        assert(rejected_long);
        assert(control_flow_slots(one, kMaxHistoryLength).size() == kMaxHistoryLength);
    }

    // 履歴が 1 局面しかなければ、全スロットは欠損で増減は 0 になる
    {
        const std::vector<Position> one{Position::startpos()};
        const std::vector<FlowSlot> slots = control_flow_slots(one, 3);
        assert(slots.size() == 3U);
        for (const FlowSlot& slot : slots) {
            assert(!slot.present);
            assert(slot.gained_self == 0 && slot.lost_self == 0);
            assert(slot.gained_enemy == 0 && slot.lost_enemy == 0);
        }
        const std::vector<double> values = flow_slot_values(slots);
        assert(values.size() == 3U * kFlowSlotDim);
        for (const double value : values) {
            assert(value == 0.0);
        }
    }

    // 同じ局面が続けば利きは変わらず、組は存在する
    {
        const Position start = Position::startpos();
        const std::vector<Position> same{start, start};
        const std::vector<FlowSlot> slots = control_flow_slots(same, 1);
        assert(slots.size() == 1U);
        assert(slots[0].present);
        assert(slots[0].gained_self == 0 && slots[0].lost_self == 0);
        assert(slots[0].gained_enemy == 0 && slots[0].lost_enemy == 0);
        const std::vector<double> values = flow_slot_values(slots);
        assert(values.size() == kFlowSlotDim);
        assert(values[4] == 1.0);
    }

    // 7g7f の後の組では、現局面の手番は後手なので、相手（先手）の利きが 7e に新たに付く
    {
        const Position start = Position::startpos();
        const Position after = start.after_move(find_step(start, 7, 7, 7, 6));
        const std::vector<Position> history{start, after};
        const std::vector<FlowSlot> slots = control_flow_slots(history, 1);
        assert(slots.size() == 1U);
        assert(slots[0].present);

        const ControlMap before_map = control_map(start);
        const ControlMap after_map = control_map(after);
        // 7e（筋 7・段 5）の盤の添字は (段-1)*9+(筋-1) = 42。黒の歩が 7f に進むと 7e に利きが付く
        const std::size_t seventh_file_fifth_rank = (5U - 1U) * 9U + (7U - 1U);
        assert(!before_map[static_cast<std::size_t>(Color::Black)][seventh_file_fifth_rank]);
        assert(after_map[static_cast<std::size_t>(Color::Black)][seventh_file_fifth_rank]);
        assert(slots[0].gained_enemy >= 1);
    }

    // 増減の差は利きの個数の差に一致する（手番側と相手側の両方）
    {
        const std::vector<Position> chain = legal_chain(8);
        const std::vector<FlowSlot> slots = control_flow_slots(chain, 6);
        const Color self = chain.back().side_to_move();
        const Color enemy = self == Color::Black ? Color::White : Color::Black;
        for (std::size_t k = 0; k < slots.size(); ++k) {
            const std::size_t count = chain.size();
            if (k + 2U > count) {
                assert(!slots[k].present);
                continue;
            }
            assert(slots[k].present);
            const ControlMap before_map = control_map(chain[count - 2U - k]);
            const ControlMap after_map = control_map(chain[count - 1U - k]);
            const int self_delta = count_attacked(after_map, static_cast<std::size_t>(self)) -
                                   count_attacked(before_map, static_cast<std::size_t>(self));
            const int enemy_delta = count_attacked(after_map, static_cast<std::size_t>(enemy)) -
                                    count_attacked(before_map, static_cast<std::size_t>(enemy));
            assert(slots[k].gained_self - slots[k].lost_self == self_delta);
            assert(slots[k].gained_enemy - slots[k].lost_enemy == enemy_delta);
            assert(slots[k].gained_self + slots[k].lost_self <= static_cast<int>(kFlowSquareCount));
            assert(slots[k].gained_enemy + slots[k].lost_enemy <= static_cast<int>(kFlowSquareCount));
        }
    }

    // 履歴の窓の外の局面は使わない。直近 H 組だけで決まり、先頭側の局面を足しても同じ
    {
        const std::vector<Position> chain = legal_chain(6);
        const std::vector<Position> recent{chain[4], chain[5], chain[6]};
        const std::vector<FlowSlot> full = control_flow_slots(chain, 2);
        const std::vector<FlowSlot> windowed = control_flow_slots(recent, 2);
        assert(same_slots(full, windowed));
    }

    // 履歴が足りないスロットは欠損になり、足りる分は存在する
    {
        const std::vector<Position> chain = legal_chain(2);
        const std::vector<Position> short_history{chain[1], chain[2]};
        const std::vector<FlowSlot> slots = control_flow_slots(short_history, 4);
        assert(slots.size() == 4U);
        assert(slots[0].present);
        assert(!slots[1].present);
        assert(!slots[2].present);
        assert(!slots[3].present);
        assert(slots[1].gained_self == 0 && slots[1].lost_enemy == 0);
    }

    // 値への変換は、各スロット 5 成分（増減 4 つを 81 で割った値と存在）
    {
        const Position start = Position::startpos();
        const Position after = start.after_move(find_step(start, 7, 7, 7, 6));
        const std::vector<Position> history{start, after};
        const std::vector<FlowSlot> slots = control_flow_slots(history, 2);
        const std::vector<double> values = flow_slot_values(slots);
        assert(values.size() == 2U * kFlowSlotDim);
        const auto scale = static_cast<double>(kFlowSquareCount);
        assert(values[0] == slots[0].gained_self / scale);
        assert(values[1] == slots[0].lost_self / scale);
        assert(values[2] == slots[0].gained_enemy / scale);
        assert(values[3] == slots[0].lost_enemy / scale);
        assert(values[4] == 1.0);
        // 2 組目は欠損なので存在成分だけが 0 になる
        assert(values[5] == 0.0 && values[6] == 0.0 && values[7] == 0.0 && values[8] == 0.0 && values[9] == 0.0);
    }

    // 同じ入力なら同じ結果になる（再現性）
    {
        const std::vector<Position> chain = legal_chain(5);
        assert(same_slots(control_flow_slots(chain, 4), control_flow_slots(chain, 4)));
        assert(flow_slot_values(control_flow_slots(chain, 4)) == flow_slot_values(control_flow_slots(chain, 4)));
    }

    return 0;
}
