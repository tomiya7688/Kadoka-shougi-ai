#include "kadoka/hybrid/hybrid_evaluator.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace kadoka::hybrid {
namespace {

/*
{
  "責務": {"is_probability": "値が0以上1以下の有限値かを判定する"},
  "処理": ["値が0以上1以下の有限値かを判定する"],
  "引数": {"value": "検査する値"},
  "戻り値": {"valid": "範囲内ならtrue"}
}
*/
bool is_probability(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/*
{
  "責務": {"clamp_cp": "cp値を上限内の整数に丸める"},
  "処理": ["cp値を上限内の整数に丸める"],
  "引数": {"value": "丸める前のcp値（有限値）"},
  "戻り値": {"cp": "丸めた値"}
}
*/
int clamp_cp(const double value) {
    const double limit = kMaxEvaluationCp;
    return static_cast<int>(std::llround(std::clamp(value, -limit, limit)));
}

} // namespace

void validate(const HybridConfig& config) {
    if (!std::isfinite(config.handcrafted_weight) || config.handcrafted_weight <= 0.0)
        throw std::invalid_argument("handcrafted_weight must be finite and positive");
    if (!std::isfinite(config.learned_weight) || config.learned_weight < 0.0)
        throw std::invalid_argument("learned_weight must be finite and non-negative");
    if (!is_probability(config.min_learned_confidence))
        throw std::invalid_argument("min_learned_confidence must be within [0, 1]");
    if (!std::isfinite(config.disagreement_reference_cp) || config.disagreement_reference_cp <= 0.0)
        throw std::invalid_argument("disagreement_reference_cp must be finite and positive");
}

HybridScore fuse_hybrid(const std::optional<int> handcrafted_cp, const std::optional<LearnedEvaluation>& learned,
                        const HybridConfig& config, const score_fusion::ScoreFusion& fusion) {
    validate(config);
    HybridScore score;
    score.handcrafted_cp = handcrafted_cp;

    std::array<score_fusion::FusionInput, 2> inputs{};
    inputs[0].weight = config.handcrafted_weight;
    if (handcrafted_cp)
        inputs[0].value = static_cast<double>(*handcrafted_cp);
    inputs[1].weight = config.learned_weight;

    if (learned) {
        const bool valid = std::isfinite(learned->value_cp) && is_probability(learned->confidence) &&
                           (!learned->policy_entropy || is_probability(*learned->policy_entropy));
        if (!valid) {
            // 壊れた出力は静的評価へfallbackし、破棄した事実を残す。
            score.learned_rejected = true;
        } else {
            score.learned_cp = learned->value_cp;
            if (config.learned_weight > 0.0 && learned->confidence > 0.0 &&
                learned->confidence >= config.min_learned_confidence) {
                inputs[1].value = learned->value_cp;
                inputs[1].confidence = learned->confidence;
                score.policy_entropy = learned->policy_entropy;
                score.learned_used = true;
            }
        }
    }

    if (const auto fused = fusion.fuse(inputs))
        score.fused_cp = clamp_cp(*fused);
    if (score.learned_used && handcrafted_cp) {
        const double difference = std::abs(static_cast<double>(*handcrafted_cp) - *score.learned_cp);
        // 差が非常に大きい場合も有限の比にする。
        score.disagreement =
            std::isfinite(difference) ? difference / (difference + config.disagreement_reference_cp) : 1.0;
    }
    return score;
}

HybridEvaluator::HybridEvaluator(const alpha_beta::Evaluator& handcrafted, const LearnedEvaluator* learned,
                                 const score_fusion::ScoreFusion& fusion, const HybridConfig& config)
    : handcrafted_(handcrafted), learned_(learned), fusion_(fusion), config_(config) {
    validate(config_);
}

int HybridEvaluator::evaluate(const shogi::Position& position) const {
    const HybridScore score = breakdown(position);
    // 手書き評価は常にあり重みが正なので、融合値は必ず存在する。
    return score.fused_cp.value();
}

HybridScore HybridEvaluator::breakdown(const shogi::Position& position) const {
    std::optional<LearnedEvaluation> learned;
    if (learned_ != nullptr)
        learned = learned_->evaluate(position);
    return fuse_hybrid(handcrafted_.evaluate(position), learned, config_, fusion_);
}

} // namespace kadoka::hybrid
