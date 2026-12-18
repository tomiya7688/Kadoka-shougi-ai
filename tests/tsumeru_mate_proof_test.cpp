#include "kadoka/tsumeru/mate_proof.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>

namespace {

using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::Square;
using kadoka::tsumeru::MateProof;
using kadoka::tsumeru::ProofBudget;
using kadoka::tsumeru::ProofStatus;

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

/* {
  "責務": { "expect_invalid_argument": "関数が std::invalid_argument を投げることを確かめる" },
  "引数": { "action": "試す処理", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "処理を1回実行する",
  "エラー": { "std::runtime_error": "例外が投げられなかった、または別の例外だった" }
} */
template <typename Action> void expect_invalid_argument(const Action& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// 手番は黒。白玉9aに金8c→9b が王手し、飛1b が9bを横から守るため玉は取れず、8a・8b も金の利きで逃げられない（1手詰）
const char* const kMateInOne = "k8/8R/1G7/9/9/9/9/9/K8 b - 1";

/* {
  "責務": { "make_move": "升の番号と成りの有無から指し手を作る" },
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

void test_mate_in_one_is_proved_and_verified() {
    const Position root = Position::from_sfen(kMateInOne);
    const auto result = kadoka::tsumeru::prove_mate_in(root, 1);
    require(result.status == ProofStatus::Proved, "1手詰は証明されるべき");
    require(result.proof.has_value(), "証明済みなら証明木を持つべき");
    require(result.proof->branches.empty(), "詰みの節は防御応手を持たないべき");
    require(kadoka::tsumeru::verify_mate_proof(root, *result.proof, 1), "証明木は再検証を通るべき");
    require(result.nodes >= 1, "展開した局面を数えるべき");
}

void test_tampered_proof_is_rejected() {
    const Position root = Position::from_sfen(kMateInOne);
    MateProof proof = *kadoka::tsumeru::prove_mate_in(root, 1).proof;

    // 王手でない手に差し替えた証明は拒否する（黒玉を9iから8iへ）
    proof.attacker_move = make_move(9, 9, 8, 9);
    require(!kadoka::tsumeru::verify_mate_proof(root, proof, 1), "王手でない手の証明は拒否するべき");

    // 防御応手が余分にある証明は拒否する（詰みの節に応手を足す）
    MateProof extra = *kadoka::tsumeru::prove_mate_in(root, 1).proof;
    kadoka::tsumeru::DefenseBranch branch;
    branch.defender_move = make_move(9, 1, 8, 1);
    extra.branches.push_back(branch);
    require(!kadoka::tsumeru::verify_mate_proof(root, extra, 1), "余分な応手のある証明は拒否するべき");
}

void test_mate_needs_matching_move_limit() {
    const Position root = Position::from_sfen(kMateInOne);
    const MateProof proof = *kadoka::tsumeru::prove_mate_in(root, 1).proof;
    require(!kadoka::tsumeru::verify_mate_proof(root, proof, 0), "手数0の検証は拒否するべき");
}

void test_start_position_has_no_mate_in_one() {
    const auto result = kadoka::tsumeru::prove_mate_in(Position::startpos(), 1);
    require(result.status == ProofStatus::NoMateWithinDepth, "初期局面は王手限定の1手詰が無いと判定するべき");
    require(!result.proof.has_value(), "不詰なら証明木を持たないべき");
}

void test_budget_exhaustion_is_reported() {
    const Position root = Position::from_sfen(kMateInOne);
    ProofBudget budget;
    budget.node_limit = 1;
    const auto result = kadoka::tsumeru::prove_mate_in(root, 1, budget);
    require(result.status == ProofStatus::BudgetExhausted, "予算切れは BudgetExhausted と報告するべき");
    require(!result.proof.has_value(), "予算切れでは証明木を持たないべき");
}

void test_invalid_inputs_are_rejected() {
    const Position root = Position::from_sfen(kMateInOne);
    expect_invalid_argument([&]() { static_cast<void>(kadoka::tsumeru::prove_mate_in(root, 0)); },
                            "手数0を拒否するべき");
    ProofBudget zero;
    zero.node_limit = 0;
    expect_invalid_argument([&]() { static_cast<void>(kadoka::tsumeru::prove_mate_in(root, 1, zero)); },
                            "予算0を拒否するべき");
    // 合法でない手（黒玉が9iから2升先の9gへ跳ぶ手）を拒否する
    expect_invalid_argument(
        [&]() { static_cast<void>(kadoka::tsumeru::prove_after_move(root, make_move(9, 9, 9, 7), 1)); },
        "合法でない手を拒否するべき");
    // 王手されている局面で手番を入れ替える（パス）のは拒否する
    expect_invalid_argument(
        [&]() { static_cast<void>(kadoka::tsumeru::null_move(Position::from_sfen("4k4/9/9/9/9/9/9/9/4R3K w - 1"))); },
        "王手されている局面のパスを拒否するべき");
}

void test_prove_after_move_covers_all_replies() {
    const Position root = Position::from_sfen(kMateInOne);
    const Move mate = make_move(8, 3, 9, 2); // 金8c→9b
    const auto result = kadoka::tsumeru::prove_after_move(root, mate, 1);
    require(result.status == ProofStatus::Proved, "金8c→9b は1手詰として証明されるべき");
    require(result.branches.empty(), "詰みでは防御応手が無いべき");
    require(kadoka::tsumeru::verify_move_proof(root, mate, result.branches, 1), "手の証明は再検証を通るべき");
    require(!kadoka::tsumeru::verify_move_proof(root, mate, result.branches, 0), "手数0の検証は拒否するべき");
}

void test_null_move_swaps_side_only() {
    const Position root = Position::from_sfen(kMateInOne);
    const Position passed = kadoka::tsumeru::null_move(root);
    require(root.side_to_move() == kadoka::shogi::Color::Black, "元の局面は黒番のはず");
    require(passed.side_to_move() == kadoka::shogi::Color::White, "パスの局面は白番になるべき");
    require(passed.board().size() == root.board().size(), "盤面は変わらないべき");
}

} // namespace

int main() {
    test_mate_in_one_is_proved_and_verified();
    test_tampered_proof_is_rejected();
    test_mate_needs_matching_move_limit();
    test_start_position_has_no_mate_in_one();
    test_budget_exhaustion_is_reported();
    test_invalid_inputs_are_rejected();
    test_prove_after_move_covers_all_replies();
    test_null_move_swaps_side_only();
    return 0;
}
