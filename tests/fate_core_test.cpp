#include "kadoka/fate/fate_core_adapter.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::fate;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

/*
{
  "責務": { "check": "条件がfalseならテストを失敗させる" },
  "処理": ["1: 条件を確認する", "2: falseなら失敗理由を例外で通知する"],
  "引数": {
    "condition": "検証条件",
    "message": "失敗理由"
  },
  "戻り値": []
}
*/
void check(const bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "move_of": "移動元と移動先から通常の手を作る補助" },
  "引数": {
    "from_file": "移動元の筋",
    "from_rank": "移動元の段",
    "to_file": "移動先の筋",
    "to_rank": "移動先の段",
    "promote": "成るなら true"
  },
  "戻り値": { "move": "作った手" }
}
*/
Move move_of(std::uint8_t from_file, std::uint8_t from_rank, std::uint8_t to_file, std::uint8_t to_rank,
             bool promote = false) {
    Move move;
    move.from = Square{from_file, from_rank};
    move.to = Square{to_file, to_rank};
    move.promote = promote;
    return move;
}

/*
{
  "責務": { "count_events": "検出結果のうち、指定の種類の件数を数える" },
  "引数": {
    "events": "検出結果",
    "type": "数える未来事象の種類"
  },
  "戻り値": { "count": "件数" }
}
*/
std::size_t count_events(const std::vector<DetectedFutureEvent>& events, FutureEventType type) {
    return static_cast<std::size_t>(std::count_if(
        events.begin(), events.end(), [&](const DetectedFutureEvent& event) { return event.type == type; }));
}

// 相手の白が 9g の金を 9h へ進めると、後手の玉 9i に詰みがかかる局面。
// 9a の白の香が 9h を守るため、玉は取れない。白の玉は 1a。
void test_detects_mate_attack() {
    const Position position = Position::from_sfen("l7k/9/9/9/9/9/g8/9/K8 w - 1");
    const auto events = detect_future_events(position);
    const bool found = std::any_of(events.begin(), events.end(), [](const DetectedFutureEvent& event) {
        return event.type == FutureEventType::MateAttack && event.opponent_move.to == Square{9, 8};
    });
    check(found, "9g→9h の金打ちによる詰みが MateAttack として検出されない");
    check(count_events(events, FutureEventType::KingZoneInvasion) >= 1,
          "詰みでない王手（9g→8h の金）が KingZoneInvasion として検出されない");
}

// 白の飛車 1e が黒の飛車 9e を取る。取る駒の価値は飛車の10。
// 飛車 5e への移動は玉 5i への王手として検出される。
void test_detects_material_gain_and_check() {
    const Position position = Position::from_sfen("8k/9/9/9/R7r/9/9/9/4K4 w - 1");
    const auto events = detect_future_events(position);
    const bool capture = std::any_of(events.begin(), events.end(), [](const DetectedFutureEvent& event) {
        return event.type == FutureEventType::MajorMaterialGain && event.captured_value == 10 &&
               event.opponent_move.to == Square{9, 5};
    });
    check(capture, "飛車取り（価値10）が MajorMaterialGain として検出されない");
    check(count_events(events, FutureEventType::MajorMaterialGain) == 1, "大きな駒得の件数が1件でない");
    const bool check_move = std::any_of(events.begin(), events.end(), [](const DetectedFutureEvent& event) {
        return event.type == FutureEventType::KingZoneInvasion && event.opponent_move.to == Square{5, 5};
    });
    check(check_move, "飛車 5e への王手が KingZoneInvasion として検出されない");
    check(count_events(events, FutureEventType::MateAttack) == 0, "詰みでない局面で MateAttack が出た");
}

// 白の歩 9f が 9g へ成る手は Promotion として検出される。
void test_detects_promotion() {
    const Position position = Position::from_sfen("8k/9/9/9/9/p8/9/9/4K4 w - 1");
    const auto events = detect_future_events(position);
    const bool promoted = std::any_of(events.begin(), events.end(), [](const DetectedFutureEvent& event) {
        return event.type == FutureEventType::Promotion && event.opponent_move.promote &&
               event.opponent_move.to == Square{9, 7};
    });
    check(promoted, "歩の成りが Promotion として検出されない");
    check(count_events(events, FutureEventType::MajorMaterialGain) == 0, "取る手が無いのに大きな駒得が出た");
}

// 黒の飛車 9e が白の飛車 1e を取ると、白の取れる駒が無くなり DestroyCost は 0。
// 黒の玉 5i→5h は、白の飛車に黒の飛車 9e を取られるため DestroyCost は飛車の10。
void test_destroy_cost() {
    const Position before = Position::from_sfen("8k/9/9/9/R7r/9/9/9/4K4 b - 1");
    const double capture_cost = destroy_cost_of_move(before, move_of(9, 5, 1, 5));
    check(capture_cost == 0.0, "飛車取りの後に取られる駒が無いのに DestroyCost が0でない");
    const double king_cost = destroy_cost_of_move(before, move_of(5, 9, 5, 8));
    check(king_cost == 10.0, "玉を動かした後に取られる飛車（価値10）が DestroyCost に入らない");
}

// 合法手でない候補手は拒否される。
void test_destroy_cost_rejects_illegal_move() {
    const Position before = Position::from_sfen("8k/9/9/9/R7r/9/9/9/4K4 b - 1");
    bool thrown = false;
    try {
        (void)destroy_cost_of_move(before, move_of(5, 9, 5, 5));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, "合法手でない候補手が拒否されない");
}

// 玉が盤上に無い局面は拒否される。
void test_detect_rejects_missing_king() {
    const Position position = Position::from_sfen("8k/9/9/9/R7r/9/9/9/9 w - 1");
    bool thrown = false;
    try {
        (void)detect_future_events(position);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    check(thrown, "自玉が無い局面が拒否されない");
}

} // namespace

int main() {
    const std::vector<std::pair<const char*, void (*)()>> tests = {
        {"detects_mate_attack", test_detects_mate_attack},
        {"detects_material_gain_and_check", test_detects_material_gain_and_check},
        {"detects_promotion", test_detects_promotion},
        {"destroy_cost", test_destroy_cost},
        {"destroy_cost_rejects_illegal_move", test_destroy_cost_rejects_illegal_move},
        {"detect_rejects_missing_king", test_detect_rejects_missing_king},
    };

    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "ok: " << name << '\n';
        } catch (const std::exception& error) {
            std::cerr << "failed: " << name << ": " << error.what() << '\n';
            return 1;
        }
    }
    return 0;
}
