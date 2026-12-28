#include "kadoka/hybrid/hybrid_evaluator.hpp"

#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::hybrid;
namespace ab = kadoka::alpha_beta;

/*
{
  "責務": {"require": "条件が偽なら失敗させる"},
  "処理": ["条件が偽なら失敗させる"],
  "引数": {"condition": "条件", "message": "理由"},
  "戻り値": [],
  "エラー": {"std::runtime_error": "条件が偽"}
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {"FixedLearned": "固定の出力を返す試験用の学習評価"},
  "フィールド": {"output": "返す値"}
}
*/
class FixedLearned final : public LearnedEvaluator {
  public:
    std::optional<LearnedEvaluation> output{};

    /*
    {
      "責務": {"evaluate": "固定値を返す"},
      "処理": ["固定値を返す"],
      "引数": {"position": "未使用"},
      "戻り値": {"output": "固定値"}
    }
    */
    std::optional<LearnedEvaluation> evaluate(const kadoka::shogi::Position&) const override {
        return output;
    }
};

/*
{
  "責務": {"test_fusion": "融合、欠損fallback、不一致度、破棄を検査する"},
  "処理": ["融合、欠損fallback、不一致度、破棄を検査する"],
  "引数": {},
  "戻り値": [],
  "エラー": {"std::runtime_error": "期待と異なる"}
}
*/
void test_fusion() {
    const kadoka::score_fusion::WeightedFusion fusion;
    const HybridConfig config;

    auto score = fuse_hybrid(100, LearnedEvaluation{300.0, 1.0, 0.25}, config, fusion);
    require(score.fused_cp == 200 && score.learned_used, "weighted mean in cp");
    require(score.disagreement == 0.5 && score.policy_entropy == 0.25, "disagreement and entropy");

    score = fuse_hybrid(100, LearnedEvaluation{300.0, 0.25, {}}, config, fusion);
    require(score.fused_cp == 140, "confidence reduces learned weight");

    score = fuse_hybrid(100, std::nullopt, config, fusion);
    require(score.fused_cp == 100 && !score.disagreement, "learned missing falls back");

    score = fuse_hybrid(std::nullopt, LearnedEvaluation{300.0, 1.0, {}}, config, fusion);
    require(score.fused_cp == 300 && !score.disagreement, "handcrafted missing falls back");
    require(!fuse_hybrid(std::nullopt, std::nullopt, config, fusion).fused_cp, "both missing");

    HybridConfig strict = config;
    strict.min_learned_confidence = 0.5;
    score = fuse_hybrid(100, LearnedEvaluation{900.0, 0.4, {}}, strict, fusion);
    require(score.fused_cp == 100 && !score.learned_used && score.learned_cp == 900.0, "low confidence ignored");

    score = fuse_hybrid(100, LearnedEvaluation{std::numeric_limits<double>::quiet_NaN(), 1.0, {}}, config, fusion);
    require(score.fused_cp == 100 && score.learned_rejected && !score.learned_cp, "broken output rejected");

    score = fuse_hybrid(0, LearnedEvaluation{1e12, 1.0, {}}, config, fusion);
    require(score.fused_cp == kMaxEvaluationCp, "clamped below mate score");

    HybridConfig bad = config;
    bad.handcrafted_weight = 0.0;
    try {
        validate(bad);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("zero handcrafted weight must be rejected");
}

/*
{
  "責務": {"test_search_integration": "αβ探索に接続し、静的主体の決定性と融合の経由を検査する"},
  "処理": ["αβ探索に接続し、静的主体の決定性と融合の経由を検査する"],
  "引数": {},
  "戻り値": [],
  "エラー": {"std::runtime_error": "期待と異なる"}
}
*/
void test_search_integration() {
    const kadoka::score_fusion::WeightedFusion fusion;
    const ab::MaterialEvaluator material;
    FixedLearned learned;
    learned.output = LearnedEvaluation{0.0, 1.0, {}};
    const HybridEvaluator hybrid(material, &learned, fusion);
    const HybridEvaluator static_only(material, nullptr, fusion);
    const kadoka::shogi::Position position = kadoka::shogi::Position::startpos();
    ab::SearchOptions options;
    options.max_depth = 2;

    const auto base = ab::AlphaBetaSearch(material).search(position, options);
    const auto fallback = ab::AlphaBetaSearch(static_only).search(position, options);
    const auto first = ab::AlphaBetaSearch(hybrid).search(position, options);
    const auto second = ab::AlphaBetaSearch(hybrid).search(position, options);
    require(base.score == fallback.score && base.nodes == fallback.nodes, "no model equals handcrafted");
    require(first.score == second.score && first.nodes == second.nodes, "deterministic");
    require(first.best_move && base.best_move && first.best_move->to == base.best_move->to, "zero model keeps move");

    learned.output = LearnedEvaluation{400.0, 1.0, {}};
    require(hybrid.evaluate(position) == 200, "evaluator goes through fusion");
    require(hybrid.breakdown(position).handcrafted_cp == 0, "breakdown keeps handcrafted");
}

} // namespace

/*
{
  "責務": {"main": "全試験を実行する"},
  "処理": ["全試験を実行する"],
  "引数": {},
  "戻り値": {"code": "成功は0、失敗は1"}
}
*/
int main() {
    try {
        test_fusion();
        test_search_integration();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
