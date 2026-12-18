#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/tsumeru/mate_proof.hpp"
#include "kadoka/tsumeru/root_scoring.hpp"
#include "kadoka/tsumeru/search_contract.hpp"

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>

namespace {

using kadoka::alpha_beta::MaterialEvaluator;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::Square;
using kadoka::tsumeru::Budget;
using kadoka::tsumeru::MaterialMode;
using kadoka::tsumeru::RootScorer;
using kadoka::tsumeru::ScoreTier;
using kadoka::tsumeru::ScoringConfig;
using kadoka::tsumeru::SearchInput;
using kadoka::tsumeru::SearchOutput;
using kadoka::tsumeru::StopReason;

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

// 1手詰の局面（mate_proof テストと同じ）
const char* const kMateInOne = "k8/8R/1G7/9/9/9/9/9/K8 b - 1";

void test_tier_order_prefers_proof_over_material() {
    const int proven_low = kadoka::tsumeru::tier_score(ScoreTier::Proven, -4000000);
    const int threat_high = kadoka::tsumeru::tier_score(ScoreTier::MateThreat, 4000000);
    const int unproven_high = kadoka::tsumeru::tier_score(ScoreTier::Unproven, 4000000);
    require(proven_low > threat_high, "証明済みの勝ちは、詰めろより駒の価値が低くても上であるべき");
    require(threat_high > unproven_high, "詰めろは、未証明の高い駒の価値より上であるべき");
}

void test_material_is_clamped_inside_the_tier() {
    constexpr int kLimit = kadoka::tsumeru::kTierWidth / 2 - 1;
    require(kadoka::tsumeru::tier_score(ScoreTier::Unproven, 1000000000) ==
                kadoka::tsumeru::tier_score(ScoreTier::Unproven, kLimit),
            "駒の価値の差は層の幅を超えないように clamp するべき");
    require(kadoka::tsumeru::tier_score(ScoreTier::Proven, 1000000000) <
                kadoka::tsumeru::tier_score(ScoreTier::Proven, 0) + kadoka::tsumeru::kTierWidth,
            "層の中に収まるべき");
}

void test_search_picks_the_proven_mate() {
    const Position root = Position::from_sfen(kMateInOne);
    const MaterialEvaluator evaluator;
    ScoringConfig config;
    config.mate_moves = 1;
    SearchInput input;
    input.position = root;
    input.seed = 5;
    input.version = "scoring-test";
    const SearchOutput output =
        kadoka::tsumeru::search_root(input, kadoka::tsumeru::make_tsumeru_scorer(config, evaluator));
    require(output.stop_reason == StopReason::Found, "候補があれば Found で止まるべき");
    // 1手詰の手は複数ある（金8c→9b、飛1b→9b+ など）。選んだ手が証明済みの詰みであることを確かめる
    require(output.best_move.has_value(), "証明済みの手を選ぶべき");
    require(kadoka::tsumeru::prove_after_move(root, *output.best_move, 1).status ==
                kadoka::tsumeru::ProofStatus::Proved,
            "選んだ手は1手詰として証明できるべき");
    require(output.best_score.has_value() && *output.best_score >= 2 * kadoka::tsumeru::kTierWidth - 5000000,
            "証明済みの層の評価値を返すべき");
}

void test_unknown_stays_below_the_proven_tier() {
    const Position root = Position::from_sfen(kMateInOne);
    const MaterialEvaluator evaluator;
    ScoringConfig config;
    config.mate_moves = 1;
    config.budget.node_limit = 1;
    // 玉9i→8i は防御応手があるため、ノード1つでは証明できず未確定の層になるべき
    const auto scorer = kadoka::tsumeru::make_tsumeru_scorer(config, evaluator);
    Move king_step;
    king_step.from = Square{9, 9};
    king_step.to = Square{8, 9};
    const Position after = root.after_move(king_step);
    const std::optional<int> score = scorer(root, king_step, after);
    require(score.has_value() && *score < kadoka::tsumeru::kTierWidth / 2,
            "未確定の手の評価値は証明済みの層に届かないべき");

    // 未確定だけの局面でも探索は駒の価値で選び、Found で止まるべき
    SearchInput input;
    input.position = root;
    input.version = "scoring-test";
    const SearchOutput output = kadoka::tsumeru::search_root(input, scorer);
    require(output.stop_reason == StopReason::Found, "未確定だけでも Found で止まるべき");
}

} // namespace

/* {
  "責務": { "shared_evaluator": "テスト全体で寿命が続く駒の価値の評価関数を返す（RootScorer は評価関数を参照で持つため）" },
  "戻り値": { "evaluator": "駒の価値の評価関数" },
  "副作用": "なし",
  "エラー": "なし"
} */
const MaterialEvaluator& shared_evaluator() {
    static const MaterialEvaluator evaluator;
    return evaluator;
}

// 既知の局面（fixed_sfen_v1.txt と同じ）
const char* const kHirate = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
const char* const kMateInThree = "B4k3/9/9/4K2R1/9/9/9/2R6/9 b - 1";
const char* const kMateInFive = "7N1/3K1k3/3R5/9/9/1R7/9/9/9 b - 1";
const char* const kCycle = "8k/6R2/9/6G2/9/9/9/9/K8 b - 1";
const char* const kCycleThreat = "9/pk7/6R2/9/S8/4K4/4R4/9/9 b - 1";

/* {
  "責務": { "make_move_to": "升（筋・段は1始まり）への通常の移動の指し手を作る" },
  "引数": { "from_file": "元の筋", "from_rank": "元の段", "to_file": "先の筋", "to_rank": "先の段" },
  "戻り値": { "move": "通常の移動の指し手" },
  "副作用": "なし",
  "エラー": "なし"
} */
Move make_move_to(const int from_file, const int from_rank, const int to_file, const int to_rank) {
    Move move;
    move.from = Square{static_cast<std::uint8_t>(from_file), static_cast<std::uint8_t>(from_rank)};
    move.to = Square{static_cast<std::uint8_t>(to_file), static_cast<std::uint8_t>(to_rank)};
    return move;
}

void test_non_check_inevitable_is_in_the_proven_tier() {
    // 非王手の寄せ（必至）は、証明済みの層に入るべき（未証明の高得点より上）
    const Position root = Position::from_sfen(kMateInOne);
    ScoringConfig config;
    config.mate_moves = 3;
    const RootScorer scorer = kadoka::tsumeru::make_tsumeru_scorer(config, shared_evaluator());
    const Move quiet = make_move_to(1, 2, 2, 2);
    const std::optional<int> score = scorer(root, quiet, root.after_move(quiet));
    require(score.has_value() && *score >= 2 * kadoka::tsumeru::kTierWidth - (kadoka::tsumeru::kTierWidth / 2 - 1),
            "必至の非王手は証明済みの層の評価値のはず");
}

void test_unknown_candidate_stays_unproven() {
    // 全候補が未確定でも、未確定の手は証明済みの層に入らない
    const Position root = Position::from_sfen(kCycleThreat);
    ScoringConfig config;
    config.mate_moves = 3;
    const RootScorer scorer = kadoka::tsumeru::make_tsumeru_scorer(config, shared_evaluator());
    Move move = make_move_to(3, 3, 6, 3);
    move.promote = true;
    const std::optional<int> score = scorer(root, move, root.after_move(move));
    require(score.has_value() && *score < kadoka::tsumeru::kTierWidth, "未確定の手は未証明の層のはず");
}

void test_initial_position_returns_a_move() {
    // 初期局面: 詰みがなくても、合法手を1つ返す（停止理由は Found）
    const Position root = Position::from_sfen(kHirate);
    SearchInput input;
    input.position = root;
    input.budget.node_limit = 2000;
    input.seed = 1;
    input.version = "scoring-test";
    ScoringConfig config;
    config.mate_moves = 3;
    const SearchOutput output =
        kadoka::tsumeru::search_root(input, kadoka::tsumeru::make_tsumeru_scorer(config, shared_evaluator()));
    require(output.stop_reason == StopReason::Found, "初期局面は候補があるので Found のはず");
    require(output.best_move.has_value(), "初期局面でも合法手を返すべき");
    require(output.best_score.has_value() && *output.best_score < kadoka::tsumeru::kTierWidth,
            "初期局面に証明済みの勝ちは無いはず");
}

void test_all_unknown_candidates_still_return_a_move() {
    // 全候補 unknown の局面（循環）でも、候補から1手を返す
    const Position root = Position::from_sfen(kCycle);
    SearchInput input;
    input.position = root;
    input.budget.node_limit = 2000;
    input.seed = 3;
    input.version = "scoring-test";
    ScoringConfig config;
    config.mate_moves = 4;
    const SearchOutput output =
        kadoka::tsumeru::search_root(input, kadoka::tsumeru::make_tsumeru_scorer(config, shared_evaluator()));
    require(output.best_move.has_value(), "未確定だけの局面でも手を返すべき");
    // 手ごとに、証明できていない手は証明済みの層に入らないことを確かめる
    const RootScorer scorer = kadoka::tsumeru::make_tsumeru_scorer(config, shared_evaluator());
    for (const Move& move : kadoka::shogi::generate_legal_moves(root)) {
        const kadoka::tsumeru::MoveProofResult proof = kadoka::tsumeru::prove_after_move(root, move, 4);
        const std::optional<int> score = scorer(root, move, root.after_move(move));
        require(score.has_value(), "合法手の評価値は空ではないはず");
        if (proof.status != kadoka::tsumeru::ProofStatus::Proved) {
            require(*score < 2 * kadoka::tsumeru::kTierWidth, "証明できていない手は証明済みの層に入らないはず");
        }
    }
}

void test_proven_mate_in_three_is_chosen() {
    // 王手の連発で逃がす局面を避ける: N=3 の詰みを証明できる手を選ぶ（証明済みの層が最優先）
    const Position root = Position::from_sfen(kMateInThree);
    SearchInput input;
    input.position = root;
    input.budget.node_limit = 2000;
    input.seed = 2;
    input.version = "scoring-test";
    ScoringConfig config;
    config.mate_moves = 3;
    const SearchOutput output =
        kadoka::tsumeru::search_root(input, kadoka::tsumeru::make_tsumeru_scorer(config, shared_evaluator()));
    require(output.best_move.has_value(), "詰みの局面で手を返すべき");
    require(kadoka::tsumeru::prove_after_move(root, *output.best_move, 3).status ==
                kadoka::tsumeru::ProofStatus::Proved,
            "選んだ手は N=3 で証明できるべき");
}

void test_same_seed_gives_same_move() {
    // 同点の解消は seed で決まる（同じ入力と seed なら同じ手）
    const Position root = Position::from_sfen(kHirate);
    SearchInput input;
    input.position = root;
    input.budget.node_limit = 500;
    input.seed = 7;
    input.version = "scoring-test";
    ScoringConfig config;
    config.mate_moves = 3;
    const RootScorer scorer = kadoka::tsumeru::make_tsumeru_scorer(config, shared_evaluator());
    const SearchOutput first = kadoka::tsumeru::search_root(input, scorer);
    const SearchOutput second = kadoka::tsumeru::search_root(input, scorer);
    require(first.best_move.has_value() && second.best_move.has_value(), "同点の解消のテストには手が必要");
    require(first.best_move->from == second.best_move->from && first.best_move->to == second.best_move->to,
            "同じ seed なら同じ手を選ぶべき");
}

void test_none_mode_ignores_material() {
    // 重みの比較（#193）: 駒の価値を使わない測り方では、未証明の手の評価値は 0
    const Position root = Position::from_sfen(kHirate);
    ScoringConfig config;
    config.mate_moves = 3;
    config.material_mode = MaterialMode::None;
    const RootScorer scorer = kadoka::tsumeru::make_tsumeru_scorer(config, shared_evaluator());
    const Move move = make_move_to(7, 7, 7, 6);
    const std::optional<int> score = scorer(root, move, root.after_move(move));
    require(score.has_value() && *score == 0, "None の測り方では未証明の手の評価値は 0 のはず");
}

int main() {
    test_non_check_inevitable_is_in_the_proven_tier();
    test_unknown_candidate_stays_unproven();
    test_initial_position_returns_a_move();
    test_all_unknown_candidates_still_return_a_move();
    test_proven_mate_in_three_is_chosen();
    test_same_seed_gives_same_move();
    test_none_mode_ignores_material();
    test_tier_order_prefers_proof_over_material();
    test_material_is_clamped_inside_the_tier();
    test_search_picks_the_proven_mate();
    test_unknown_stays_below_the_proven_tier();
    return 0;
}
