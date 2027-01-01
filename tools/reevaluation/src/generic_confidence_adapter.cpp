#include "kadoka/reevaluation/generic_confidence_adapter.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>

namespace {

/* {
  "責務": "数値が有限であることを検査する",
  "処理": ["1: 有限でなければ例外を送出する"],
  "引数": {"value": "検査する値", "name": "エラーへ含める項目名"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "非有限ならstd::invalid_argument"
} */
void require_finite(const double value, const std::string& name) {
    if (!std::isfinite(value))
        throw std::invalid_argument(name + " must be finite");
}

/* {
  "責務": "不一致が提供されていれば[0,1]内であることを検査する",
  "処理": ["1: 提供されていて[0,1]外または非有限なら例外を送出する"],
  "引数": {"disagreement": "検査する評価器間の不一致"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "範囲外ならstd::invalid_argument"
} */
void require_optional_disagreement(const std::optional<double>& disagreement) {
    if (!disagreement)
        return;
    if (!std::isfinite(*disagreement) || *disagreement < 0.0 || *disagreement > 1.0)
        throw std::invalid_argument("engine_disagreement must be within [0, 1] when provided");
}

/* {
  "責務": "信頼度と不一致から共通の根拠を組み立てて検証する",
  "処理": [
    "1: 補数を1から引いて求める",
    "2: 根拠数を、信頼度の根拠1件と不一致の提供有無で数える",
    "3: 共通の検証を通して返す"
  ],
  "引数": {
    "confidence": "0から1の信頼度",
    "engine_disagreement": "評価器間の不一致。未提供はnullopt"
  },
  "戻り値": "共通の信頼度根拠",
  "副作用": "なし",
  "エラー": "共通の検証に失敗すればstd::invalid_argument"
} */
kadoka::reevaluation::ReevaluationEvidence make_evidence(const double confidence,
                                                         const std::optional<double>& engine_disagreement) {
    kadoka::reevaluation::ReevaluationEvidence evidence;
    evidence.confidence = confidence;
    evidence.uncertainty = 1.0 - confidence;
    evidence.engine_disagreement = engine_disagreement;
    evidence.evidence_count = engine_disagreement ? 2 : 1;
    kadoka::reevaluation::validate_evidence(evidence);
    return evidence;
}

} /* namespace */

namespace kadoka::reevaluation {

/* {
  "責務": "得点の差から共通の信頼度根拠を作る",
  "処理": [
    "1: 得点と尺度を検証する",
    "2: 差の絶対値から差/(差+尺度)を計算し、[0,1]に収める",
    "3: 共通の根拠へ写して検証し返す"
  ],
  "引数": {"sample": "得点と任意の不一致を含む信頼度入力"},
  "戻り値": "共通の信頼度根拠",
  "副作用": "なし",
  "エラー": "得点が非有限、尺度が正でない、不一致が[0,1]外ならstd::invalid_argument"
} */
ReevaluationEvidence ScoreMarginConfidenceAdapter::adapt(const ScoreMarginConfidenceInputs& sample) const {
    require_finite(sample.best_score, "best_score");
    require_finite(sample.runner_up_score, "runner_up_score");
    require_finite(sample.margin_scale, "margin_scale");
    if (sample.margin_scale <= 0.0)
        throw std::invalid_argument("margin_scale must be positive");
    require_optional_disagreement(sample.engine_disagreement);

    // 差の絶対値を使う。差が大きいほど信頼度は1へ近づき、差0で0になる。
    const double margin = std::fabs(sample.best_score - sample.runner_up_score);
    const double confidence = std::clamp(margin / (margin + sample.margin_scale), 0.0, 1.0);
    return make_evidence(confidence, sample.engine_disagreement);
}

/* {
  "責務": "確率分布から共通の信頼度根拠を作る",
  "処理": [
    "1: 確率分布と不一致を検証する",
    "2: 正規化エントロピーH/ln(K)を計算し、1から引いて信頼度とする",
    "3: 共通の根拠へ写して検証し返す"
  ],
  "引数": {"sample": "確率分布と任意の不一致を含む信頼度入力"},
  "戻り値": "共通の信頼度根拠",
  "副作用": "なし",
  "エラー": "分布が無効（要素数不足・範囲外・非有限・和が1でない）ならstd::invalid_argument"
} */
ReevaluationEvidence ProbabilityConfidenceAdapter::adapt(const ProbabilityConfidenceInputs& sample) const {
    // 要素数Kで正規化するため、2未満は信頼度が定まらないので拒否する。
    const std::size_t count = sample.outcome_probabilities.size();
    if (count < 2)
        throw std::invalid_argument("outcome_probabilities must have at least 2 entries");

    // 許容誤差1e-9は、浮動小数点の和の誤差を許す数値上の許容値。
    constexpr double sum_tolerance = 1e-9;
    double sum = 0.0;
    for (const double p : sample.outcome_probabilities) {
        if (!std::isfinite(p) || p < 0.0 || p > 1.0)
            throw std::invalid_argument("outcome_probabilities must be within [0, 1]");
        sum += p;
    }
    if (std::fabs(sum - 1.0) > sum_tolerance)
        throw std::invalid_argument("outcome_probabilities must sum to 1");
    require_optional_disagreement(sample.engine_disagreement);

    // 0の確率は寄与0として扱う（0 log 0 = 0）。
    double entropy = 0.0;
    for (const double p : sample.outcome_probabilities) {
        if (p > 0.0)
            entropy -= p * std::log(p);
    }
    const double normalized = std::clamp(entropy / std::log(static_cast<double>(count)), 0.0, 1.0);
    return make_evidence(1.0 - normalized, sample.engine_disagreement);
}

} /* namespace kadoka::reevaluation */
