#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/tsumeru/threat_classifier.hpp"
#include "kadoka/usi.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::Square;
using kadoka::tsumeru::ThreatKind;
using kadoka::tsumeru::ThreatVerdict;

/* {
  "責務": { "require": "期待条件が偽なら失敗理由を付けて例外を投げる" },
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待条件が偽" }
} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// 1手詰の局面（mate_proof テストと同じ）。黒玉9i→8i は非王手。N=1 では防御側がパスすれば金8c→9b で詰むので詰めろ、N=2 では 9a→8a の後に金8c→8b# で必至
const char* const kMateInOne = "k8/8R/1G7/9/9/9/9/9/K8 b - 1";

/* {
  "責務": { "make_move": "升の番号から通常移動の指し手を作る" },
  "引数": { "from_file": "元の筋", "from_rank": "元の段", "to_file": "先の筋", "to_rank": "先の段" },
  "戻り値": { "move": "通常の移動の指し手" },
  "副作用": "なし",
  "エラー": "なし"
} */
Move make_move(const int from_file, const int from_rank, const int to_file, const int to_rank) {
    Move move;
    move.from = Square{static_cast<std::uint8_t>(from_file), static_cast<std::uint8_t>(from_rank)};
    move.to = Square{static_cast<std::uint8_t>(to_file), static_cast<std::uint8_t>(to_rank)};
    return move;
}

void test_king_step_is_a_mate_threat() {
    const Position root = Position::from_sfen(kMateInOne);
    const ThreatVerdict verdict = kadoka::tsumeru::classify_non_check_move(root, make_move(9, 9, 8, 9), 1);
    require(verdict.kind == ThreatKind::MateThreat, "玉9i→8i は詰めろのはず");
    require(verdict.nodes > 0, "証明に使ったノード数を数えるべき");
}

void test_king_step_is_inevitable_in_two() {
    const Position root = Position::from_sfen(kMateInOne);
    const ThreatVerdict verdict = kadoka::tsumeru::classify_non_check_move(root, make_move(9, 9, 8, 9), 2);
    require(verdict.kind == ThreatKind::Inevitable, "玉9i→8i は2手以内の必至のはず（9a→8a の後に 金8c→8b#）");
}

void test_check_move_is_rejected() {
    const Position root = Position::from_sfen(kMateInOne);
    bool thrown = false;
    try {
        static_cast<void>(kadoka::tsumeru::classify_non_check_move(root, make_move(8, 3, 9, 2), 1));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "王手の手は非王手の分類で拒否するべき");
}

void test_all_non_check_moves_are_classified() {
    const Position root = Position::from_sfen(kMateInOne);
    const std::vector<ThreatVerdict> verdicts = kadoka::tsumeru::classify_non_check_moves(root, 1);
    require(!verdicts.empty(), "非王手の手が分類されるべき");
    bool found_threat = false;
    for (const ThreatVerdict& verdict : verdicts) {
        require(verdict.kind != ThreatKind::Unknown, "予算内の局面では未確定が出ないべき");
        if (verdict.kind == ThreatKind::MateThreat) {
            found_threat = true;
        }
    }
    require(found_threat, "詰めろになる非王手の手が1つ以上あるべき");
}

// 既知の局面（fixed_sfen_v1.txt と同じ）
const char* const kHirate = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
// 固定 SFEN 集合 mate5_3。3c6c+ は N=3 で循環により判定できない
const char* const kCycleThreat = "9/pk7/6R2/9/S8/4K4/4R4/9/9 b - 1";
// 固定 SFEN 集合 po20_3。4h4g は防御側に王手の応手があり、必至にも詰めろにもならない（反撃で受かる）
const char* const kCounterAttack = "ln1g1gbn1/2rsks2l/p2pp1ppp/1pp6/5p3/P1PP1P3/1P2P1PPP/LB1R1KG2/1NS1G1SNL b - 21";

void test_quiet_move_is_inevitable_in_three() {
    // 非王手の寄せ: 1b2b は N=3 で全防御応手に対して詰むので必至
    const Position root = Position::from_sfen(kMateInOne);
    const ThreatVerdict verdict = kadoka::tsumeru::classify_non_check_move(root, make_move(1, 2, 2, 2), 3);
    require(verdict.kind == ThreatKind::Inevitable, "1b2b は N=3 で必至のはず（非王手の正解）");
}

void test_quiet_move_is_threat_in_three() {
    // 詰めろだが必至ではない例: 8c7b は防御側がパスすれば N=3 で詰むが、防御側の応手で詰みが外れる
    const Position root = Position::from_sfen(kMateInOne);
    const ThreatVerdict verdict = kadoka::tsumeru::classify_non_check_move(root, make_move(8, 3, 7, 2), 3);
    require(verdict.kind == ThreatKind::MateThreat, "8c7b は N=3 で詰めろのはず");
}

void test_counterattack_defense_is_none() {
    // 反撃で受かる例: 防御側に王手の応手があるため、必至にも詰めろにもならない
    const Position root = Position::from_sfen(kCounterAttack);
    const ThreatVerdict verdict = kadoka::tsumeru::classify_non_check_move(root, make_move(4, 8, 4, 7), 3);
    require(verdict.kind == ThreatKind::None, "4h4g は反撃の王手があるため None のはず");
    const Position after = root.after_move(verdict.move);
    bool counter = false;
    for (const kadoka::shogi::Move& reply : kadoka::shogi::generate_legal_moves(after)) {
        const Position next = after.after_move(reply);
        if (kadoka::shogi::is_in_check(next, next.side_to_move())) {
            counter = true;
            break;
        }
    }
    require(counter, "防御側に王手の応手があることを確かめるべき");
}

// 反撃で攻め側が負ける例（#192）。先手の 5c3a は必至に見えるが、後手の金 3c→2c の王手で詰みが崩れる。金を除いた局面では必至になる（tools/tsumeru/fixtures/fixture_scan counter の出力）
const char* const kCounterBreaks = "8k/9/4B1g1K/9/9/9/9/9/9 b - 1";
// kCounterBreaks から後手の金（3c）を除いた局面
const char* const kCounterBreaksWithoutGold = "8k/9/4B3K/9/9/9/9/9/9 b - 1";

void test_counter_check_breaks_inevitable() {
    const Position root = Position::from_sfen(kCounterBreaks);
    const Move bishop_move = make_move(5, 3, 3, 1);
    const ThreatVerdict verdict = kadoka::tsumeru::classify_non_check_move(root, bishop_move, 3);
    require(verdict.kind != ThreatKind::Inevitable, "反撃の王手があるため 5c3a は必至ではないはず");
    const Position after = root.after_move(bishop_move);
    bool counter = false;
    for (const kadoka::shogi::Move& reply : kadoka::shogi::generate_legal_moves(after)) {
        if (kadoka::shogi::move_to_usi(reply) == "3c2c" && kadoka::shogi::is_in_check(after.after_move(reply), kadoka::shogi::Color::Black)) {
            counter = true;
        }
    }
    require(counter, "後手の金 3c2c が王手の応手であるべき");
    const Position without = Position::from_sfen(kCounterBreaksWithoutGold);
    const ThreatVerdict counterfactual = kadoka::tsumeru::classify_non_check_move(without, bishop_move, 3);
    require(counterfactual.kind == ThreatKind::Inevitable, "金を除いた局面では 5c3a は必至のはず（反撃で崩れた証拠）");
}

void test_promoted_check_with_cycle_is_unknown() {
    // 未確定の fixture: 3c6c+ は防御側の応手の先で循環し、N=3 の判定が Unknown になる（詰めろにも必至にも決めない）
    const Position root = Position::from_sfen(kCycleThreat);
    Move move = make_move(3, 3, 6, 3);
    move.promote = true;
    const ThreatVerdict verdict = kadoka::tsumeru::classify_non_check_move(root, move, 3);
    require(verdict.kind == ThreatKind::Unknown, "3c6c+ は N=3 で未確定のはず");
}

} // namespace

int main() {
    test_quiet_move_is_inevitable_in_three();
    test_quiet_move_is_threat_in_three();
    test_counterattack_defense_is_none();
    test_counter_check_breaks_inevitable();
    test_promoted_check_with_cycle_is_unknown();
    test_king_step_is_a_mate_threat();
    test_king_step_is_inevitable_in_two();
    test_check_move_is_rejected();
    test_all_non_check_moves_are_classified();
    return 0;
}
