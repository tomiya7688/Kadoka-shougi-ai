#include "kadoka/tsumeru/threat_classifier.hpp"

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

} // namespace

int main() {
    test_king_step_is_a_mate_threat();
    test_king_step_is_inevitable_in_two();
    test_check_move_is_rejected();
    test_all_non_check_moves_are_classified();
    return 0;
}
