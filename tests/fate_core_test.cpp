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

/*
{
  "責務": { "test_detects_line_opening": "手の前は閉じ、手の後に玉へ届く相手の線（筋の開通）を検出できるかを検査する（#387）" },
  "処理": [
    "1: 白の金（5g）が、5a の白の飛車と 5i の黒の玉の間を遮っている局面を作る（金は玉に利いていない）",
    "2: 金が筋の外へ動くと筋が開くため、LineOpening は金の手（移動元 5g）だけで起き、4h への手を含むことを確かめる"
  ],
  "引数": [],
  "戻り値": []
}
*/
void test_detects_line_opening() {
    // 白の飛車 5a、白の金 5g（遮り）、黒の玉 5i。白番。黒玉は王手されていない。
    const Position position = Position::from_sfen("4r3k/9/9/9/9/9/4g4/9/4K4 w - 1");
    const auto events = detect_future_events(position);
    const bool opened = std::any_of(events.begin(), events.end(), [](const DetectedFutureEvent& event) {
        return event.type == FutureEventType::LineOpening && event.opponent_move.to == Square{4, 8};
    });
    check(opened, "金が 5g から 4h へ動いて筋が開く手が LineOpening として検出されない");
    const bool only_blocker = std::all_of(events.begin(), events.end(), [](const DetectedFutureEvent& event) {
        return event.type != FutureEventType::LineOpening || event.opponent_move.from == Square{5, 7};
    });
    check(only_blocker, "遮りの金を動かさない手が LineOpening として検出された");
}

/*
{
  "責務": { "test_detects_breakthrough": "白の金が自陣（黒から見て7〜9段）へ入り、その先が黒の利きに無い突破を検出できるかを検査する（#387）" },
  "処理": [
    "1: 白の金（2f）が前へ進むと、自陣の 2g・1g・3g へ入る",
    "2: Breakthrough は元が自陣でない金の手で、入った先が自分の利きに無いものとして検出されることを確かめる",
    "3: 自陣の外へ動く手は Breakthrough にならないことを確かめる"
  ],
  "引数": [],
  "戻り値": []
}
*/
void test_detects_breakthrough() {
    // 白の金 2f、白の玉 9a は遠い。黒の玉 5i は 2g の利きが無い。白番。
    const Position position = Position::from_sfen("8k/9/9/9/9/7g1/9/9/4K4 w - 1");
    const auto events = detect_future_events(position);
    const bool entered = std::any_of(events.begin(), events.end(), [](const DetectedFutureEvent& event) {
        return event.type == FutureEventType::Breakthrough && event.opponent_move.to == Square{2, 7} &&
               event.opponent_move.from == Square{2, 6};
    });
    check(entered, "金の 2f→2g が Breakthrough として検出されない");
    const bool inside_camp_only = std::all_of(events.begin(), events.end(), [](const DetectedFutureEvent& event) {
        return event.type != FutureEventType::Breakthrough || event.opponent_move.to.rank >= 7;
    });
    check(inside_camp_only, "自陣の外へ動く手が Breakthrough として検出された");
}

/*
{
  "責務": { "test_detects_important_square_occupation": "白の金が中央（5五周辺の3×3）へ入り、その先が黒の利きに無い占有を検出できるかを検査する（#387）" },
  "処理": [
    "1: 白の金（4c）が前へ進むと、中央の 4d と 5d へ入る",
    "2: ImportantSquareOccupation は中央へ入る手だけで、元が中央の駒ではないことを確かめる"
  ],
  "引数": [],
  "戻り値": []
}
*/
void test_detects_important_square_occupation() {
    // 白の金 4c、白の玉 1a。黒の玉 5i は中央の利きを持たない。白番。
    const Position position = Position::from_sfen("8k/9/5g3/9/9/9/9/9/4K4 w - 1");
    const auto events = detect_future_events(position);
    const bool occupied = std::any_of(events.begin(), events.end(), [](const DetectedFutureEvent& event) {
        return event.type == FutureEventType::ImportantSquareOccupation && event.opponent_move.to == Square{4, 4};
    });
    check(occupied, "金の 4c→4d が ImportantSquareOccupation として検出されない");
    const bool center_only = std::all_of(events.begin(), events.end(), [](const DetectedFutureEvent& event) {
        return event.type != FutureEventType::ImportantSquareOccupation ||
               (event.opponent_move.to.file >= 4 && event.opponent_move.to.file <= 6 &&
                event.opponent_move.to.rank >= 4 && event.opponent_move.to.rank <= 6);
    });
    check(center_only, "中央の外へ入る手が ImportantSquareOccupation として検出された");
}

/*
{
  "責務": { "test_detects_escape_square_removal": "黒の玉 9i の逃げ道（8i）を白の桂の一手が消し、王手ではないため EscapeSquareRemoval になることを検査する（#387）" },
  "処理": [
    "1: 手の前は 8i だけが利きが無く、逃げ道が1つある",
    "2: 白の桂 6e→7g で 8i が利き下に入り、逃げ道が0になる",
    "3: 白の金 8g の手は王手になるか逃げ道が残るため、EscapeSquareRemoval にならない"
  ],
  "引数": [],
  "戻り値": []
}
*/
void test_detects_escape_square_removal() {
    // 黒の玉 9i。白の金 8g が 8h・9h を押さえ、白の桂 6e が 8i を押さえていない。白番。
    const Position position = Position::from_sfen("8k/9/9/9/3n5/9/1g7/9/K8 w - 1");
    const auto events = detect_future_events(position);
    const bool removed = std::any_of(events.begin(), events.end(), [](const DetectedFutureEvent& event) {
        return event.type == FutureEventType::EscapeSquareRemoval && event.opponent_move.to == Square{7, 7} &&
               event.opponent_move.from == Square{6, 5};
    });
    check(removed, "桂の 6e→7g で逃げ道が0にならない（EscapeSquareRemoval が出ない）");
    const std::size_t count = count_events(events, FutureEventType::EscapeSquareRemoval);
    check(count == 1, "逃げ道の除去が桂の一手以外で検出された（王手の手を含む）");
}

} // namespace

int main() {
    const std::vector<std::pair<const char*, void (*)()>> tests = {
        {"detects_mate_attack", test_detects_mate_attack},
        {"detects_material_gain_and_check", test_detects_material_gain_and_check},
        {"detects_promotion", test_detects_promotion},
        {"detects_line_opening", test_detects_line_opening},
        {"detects_breakthrough", test_detects_breakthrough},
        {"detects_important_square_occupation", test_detects_important_square_occupation},
        {"detects_escape_square_removal", test_detects_escape_square_removal},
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
