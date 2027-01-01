#include "kadoka/ai_package/hybrid_evaluation.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::shogi::ai_package {
namespace {

/*
{
  "責務": {
    "require_positive_finite": "尺度が正の有限値かを検査する"
  },
  "引数": {
    "value": "検査する値",
    "name": "エラー文に出す項目名"
  },
  "エラー": {
    "std::invalid_argument": "値がNaN、無限大、または0以下"
  },
  "副作用": {
    "なし": "値は変更しない"
  }
}
*/
void require_positive_finite(double value, const char* name) {
    if (!std::isfinite(value) || value <= 0.0)
        throw std::invalid_argument(std::string(name) + " must be finite and positive");
}

/*
{
  "責務": {
    "require_nonnegative_finite": "重みや不一致量が0以上の有限値かを検査する"
  },
  "引数": {
    "value": "検査する値",
    "name": "エラー文に出す項目名"
  },
  "エラー": {
    "std::invalid_argument": "値がNaN、無限大、または負"
  },
  "副作用": {
    "なし": "値は変更しない"
  }
}
*/
void require_nonnegative_finite(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(std::string(name) + " must be finite and nonnegative");
}

} // namespace

std::string_view to_string(HybridEvaluationSource source) {
    switch (source) {
    case HybridEvaluationSource::None:
        return "none";
    case HybridEvaluationSource::HandcraftedOnly:
        return "handcrafted_only";
    case HybridEvaluationSource::LearnedOnly:
        return "learned_only";
    case HybridEvaluationSource::Fused:
        return "fused";
    }
    return "none";
}

/*
{
  "責務": {
    "HybridEvaluator::HybridEvaluator": "設定を検査して保持する"
  },
  "処理": [
    "1: 尺度が正の有限値かを検査する",
    "2: 両方の重みが0以上の有限値かを検査する",
    "3: 統合方式の参照と設定を保持する"
  ],
  "引数": {
    "fusion": "評価の統合方式",
    "config": "尺度と重みの設定"
  },
  "エラー": {
    "std::invalid_argument": "尺度または重みが不正"
  },
  "副作用": {
    "なし": "状態は設定の保持のみ"
  }
}
*/
HybridEvaluator::HybridEvaluator(const score_fusion::ScoreFusion& fusion, HybridEvaluatorConfig config)
    : fusion_(fusion), config_(config) {
    require_positive_finite(config_.cp_scale, "cp_scale");
    require_nonnegative_finite(config_.handcrafted_weight, "handcrafted_weight");
    require_nonnegative_finite(config_.learned_weight, "learned_weight");
}

/*
{
  "責務": {
    "HybridEvaluator::evaluate": "手書き評価と学習評価を統合し、出どころと不一致量を返す"
  },
  "処理": [
    "1: 両成分を同じ尺度で正規化し、欠損は値なしとして ScoreFusion へ渡す",
    "2: 統合できた時は尺度を掛けて評価値へ戻す",
    "3: 存在する成分の組合せから出どころを決める（統合できなければNone）",
    "4: 両方ある時だけ |手書き - 学習| を不一致量として求める"
  ],
  "引数": {
    "input": "1局面分の両成分と学習評価の信頼度"
  },
  "戻り値": "統合結果",
  "エラー": {
    "std::invalid_argument": "成分の値や信頼度が不正（ScoreFusionが検査する）"
  },
  "副作用": {
    "なし": "入力は変更しない"
  }
}
*/
HybridEvaluation HybridEvaluator::evaluate(const HybridEvaluationInput& input) const {
    // 手書き評価の信頼度は1とする（手書き評価には信頼度の入力が無いため、重みだけで扱う）。
    const score_fusion::FusionInput inputs[] = {
        {input.handcrafted_cp, config_.cp_scale, config_.handcrafted_weight, 1.0},
        {input.learned_cp, config_.cp_scale, config_.learned_weight, input.learned_confidence},
    };
    const std::optional<double> normalized = fusion_.fuse(inputs);

    HybridEvaluation result;
    result.handcrafted_cp = input.handcrafted_cp;
    result.learned_cp = input.learned_cp;
    if (normalized) {
        result.fused_cp = *normalized * config_.cp_scale;
    }

    const bool has_handcrafted = input.handcrafted_cp.has_value();
    const bool has_learned = input.learned_cp.has_value();
    if (normalized) {
        if (has_handcrafted && has_learned) {
            result.source = HybridEvaluationSource::Fused;
        } else if (has_handcrafted) {
            result.source = HybridEvaluationSource::HandcraftedOnly;
        } else if (has_learned) {
            result.source = HybridEvaluationSource::LearnedOnly;
        }
    }

    if (has_handcrafted && has_learned) {
        result.disagreement_cp = std::fabs(*input.handcrafted_cp - *input.learned_cp);
    }
    return result;
}

/*
{
  "責務": {
    "to_confidence_inputs": "探索の1反復の観測を、既存ConfidenceScorerの入力へ変換する"
  },
  "処理": [
    "1: 尺度が正の有限値かを検査する",
    "2: 不一致量があれば有限で0以上かを検査する",
    "3: 不一致量を尺度で割り、1で頭打ちにして engine_disagreement とする",
    "4: 残りの観測を対応する欄へ写す"
  ],
  "引数": {
    "observation": "探索の1反復の観測",
    "config": "不一致量の正規化尺度"
  },
  "戻り値": "ConfidenceScorerへ渡す入力（出典ratingは含めない）",
  "エラー": {
    "std::invalid_argument": "尺度が不正、または不一致量が負・非有限"
  },
  "副作用": {
    "なし": "引数は変更しない"
  }
}
*/
confidence::ConfidenceInputs to_confidence_inputs(const SearchIterationObservation& observation,
                                                  const ConfidenceAdapterConfig& config) {
    require_positive_finite(config.disagreement_scale_cp, "disagreement_scale_cp");

    confidence::ConfidenceInputs inputs;
    inputs.search_depth = observation.depth;
    inputs.search_nodes = observation.nodes;
    inputs.search_time_ms = observation.time_ms;
    inputs.candidate_gap_cp = observation.candidate_gap_cp;
    inputs.policy_entropy = observation.policy_entropy;
    if (observation.disagreement_cp) {
        require_nonnegative_finite(*observation.disagreement_cp, "disagreement_cp");
        // 尺度を超える不一致は、0から1の範囲の上限（1）として扱う。
        inputs.engine_disagreement = std::min(1.0, *observation.disagreement_cp / config.disagreement_scale_cp);
    }
    return inputs;
}

/*
{
  "責務": {
    "score_search_iteration": "探索の1反復の観測を既存ConfidenceScorerで採点する"
  },
  "処理": [
    "1: to_confidence_inputsで入力へ変換する",
    "2: scorerへ渡して結果を得る"
  ],
  "引数": {
    "scorer": "信頼度計算方式",
    "observation": "探索の1反復の観測",
    "config": "不一致量の正規化尺度"
  },
  "戻り値": "confidenceとuncertaintyを含む結果",
  "エラー": {
    "std::invalid_argument": "入力が不正、またはscorerが根拠不足を報告した場合"
  },
  "副作用": {
    "なし": "引数は変更しない"
  }
}
*/
confidence::ConfidenceResult score_search_iteration(const confidence::ConfidenceScorer& scorer,
                                                    const SearchIterationObservation& observation,
                                                    const ConfidenceAdapterConfig& config) {
    return scorer.score(to_confidence_inputs(observation, config));
}

} // namespace kadoka::shogi::ai_package
