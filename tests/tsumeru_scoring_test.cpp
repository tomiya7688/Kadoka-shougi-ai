#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/tsumeru/mate_proof.hpp"
#include "kadoka/tsumeru/root_scoring.hpp"
#include "kadoka/tsumeru/search_contract.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>

namespace {

using kadoka::alpha_beta::MaterialEvaluator;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::Square;
using kadoka::tsumeru::Budget;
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

int main() {
    test_tier_order_prefers_proof_over_material();
    test_material_is_clamped_inside_the_tier();
    test_search_picks_the_proven_mate();
    test_unknown_stays_below_the_proven_tier();
    return 0;
}
