#include "kadoka/reevaluation/game_confidence_adapters.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {

using kadoka::reevaluation::ReevaluationEvidence;

/* {
  "責務": "提供された根拠を等重みで平均するための和と件数を保持する",
  "フィールド": {"sum": "根拠の和", "count": "根拠の件数"}
} */
struct Terms {
    double sum = 0.0;
    std::size_t count = 0;

    /* {
      "責務": "0から1の根拠を1件加える",
      "処理": ["1: 和と件数を更新する"],
      "引数": {"value": "0から1の根拠"},
      "戻り値": "なし",
      "副作用": "sumとcountを更新する"
    } */
    void add(const double value) {
        sum += value;
        ++count;
    }
};

/* {
  "責務": "値が有限な[0,1]内であることを検査する",
  "処理": ["1: 非有限または範囲外なら例外を送出する"],
  "引数": {"value": "検査する値"},
  "戻り値": "なし",
  "エラー": "範囲外または非有限ならstd::invalid_argument"
} */
void require_unit(const double value) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument("confidence input must be within [0, 1]");
}

/* {
  "責務": "不一致の根拠を加え、平均から共通の信頼度根拠を作る",
  "処理": [
    "1: 不一致があれば検証して1-不一致を加える",
    "2: 根拠の平均と補数を設定して検証する"
  ],
  "引数": {"terms": "ゲーム固有の根拠", "disagreement": "評価器間の不一致"},
  "戻り値": "共通の信頼度根拠",
  "エラー": "不一致が範囲外、または根拠が0件ならstd::invalid_argument"
} */
ReevaluationEvidence finish(Terms terms, const std::optional<double>& disagreement) {
    if (disagreement) {
        require_unit(*disagreement);
        terms.add(1.0 - *disagreement);
    }
    if (terms.count == 0)
        throw std::invalid_argument("at least one confidence evidence is required");
    ReevaluationEvidence evidence;
    evidence.confidence = std::clamp(terms.sum / static_cast<double>(terms.count), 0.0, 1.0);
    evidence.uncertainty = 1.0 - evidence.confidence;
    evidence.engine_disagreement = disagreement;
    evidence.evidence_count = terms.count;
    kadoka::reevaluation::validate_evidence(evidence);
    return evidence;
}

} /* namespace */

namespace kadoka::reevaluation {

/* {
  "責務": "完全情報ゲームの入力を共通の信頼度根拠へ変換する",
  "処理": [
    "1: 勝率差と探索深さを根拠に加える",
    "2: 不一致を検証して平均する",
    "3: 証明済みなら信頼度1・根拠数1にする（不一致は優先度のために残す）"
  ],
  "引数": {"inputs": "chessまたはothelloの信頼度入力"},
  "戻り値": "共通の信頼度根拠",
  "副作用": "なし",
  "エラー": "範囲外の値、または根拠がない場合はstd::invalid_argument"
} */
ReevaluationEvidence PerfectInformationConfidenceAdapter::adapt(const PerfectInformationInputs& inputs) const {
    Terms terms;
    if (inputs.top_move_margin) {
        require_unit(*inputs.top_move_margin);
        terms.add(*inputs.top_move_margin);
    }
    if (inputs.search) {
        if (inputs.search->reference_depth == 0)
            throw std::invalid_argument("reference_depth must be at least 1");
        terms.add(std::min(1.0, static_cast<double>(inputs.search->depth) /
                                    static_cast<double>(inputs.search->reference_depth)));
    }
    if (inputs.proven) {
        if (inputs.engine_disagreement)
            require_unit(*inputs.engine_disagreement);
        return ReevaluationEvidence{1.0, 0.0, inputs.engine_disagreement, 1};
    }
    return finish(terms, inputs.engine_disagreement);
}

/* {
  "責務": "Tetrisの入力を共通の信頼度根拠へ変換する",
  "処理": [
    "1: score_scaleが有限な正の値か確かめる",
    "2: 得点をscore_scaleで割り、Welford法で母分散を求める",
    "3: ばらつき・得点差・不一致の根拠を平均する"
  ],
  "引数": {"inputs": "Tetrisの信頼度入力"},
  "戻り値": "共通の信頼度根拠",
  "副作用": "なし",
  "エラー": "無効な値、または根拠がない場合はstd::invalid_argument"
} */
ReevaluationEvidence TetrisConfidenceAdapter::adapt(const TetrisConfidenceInputs& inputs) const {
    if (!std::isfinite(inputs.score_scale) || inputs.score_scale <= 0.0)
        throw std::invalid_argument("score_scale must be finite and positive");
    Terms terms;
    if (!inputs.rollout_scores.empty()) {
        if (inputs.rollout_scores.size() < 2)
            throw std::invalid_argument("rollout_scores needs at least two samples");
        double mean = 0.0;
        double squared = 0.0;
        double count = 0.0;
        for (const double score : inputs.rollout_scores) {
            const double scaled = score / inputs.score_scale;
            if (!std::isfinite(scaled))
                throw std::invalid_argument("rollout score must be finite");
            count += 1.0;
            const double delta = scaled - mean;
            mean += delta / count;
            squared += delta * (scaled - mean);
        }
        /* 極端な値で分散が非有限になる場合は、ばらつき最大とみなします。 */
        const double deviation = std::sqrt(squared / count);
        terms.add(std::isfinite(deviation) ? 1.0 - std::min(1.0, deviation) : 0.0);
    }
    if (inputs.placement_margin) {
        if (!std::isfinite(*inputs.placement_margin) || *inputs.placement_margin < 0.0)
            throw std::invalid_argument("placement_margin must be finite and nonnegative");
        terms.add(std::min(1.0, *inputs.placement_margin / inputs.score_scale));
    }
    return finish(terms, inputs.engine_disagreement);
}

/* {
  "責務": "Mahjongの入力を共通の信頼度根拠へ変換する",
  "処理": [
    "1: 行動分布を検証し、合法行動数で正規化したエントロピーの補数を加える",
    "2: 隠れ情報サンプルの一致率を加える",
    "3: 不一致と合わせて平均する"
  ],
  "引数": {"inputs": "Mahjongの信頼度入力"},
  "戻り値": "共通の信頼度根拠",
  "副作用": "なし",
  "エラー": "無効な値、または根拠がない場合はstd::invalid_argument"
} */
ReevaluationEvidence MahjongConfidenceAdapter::adapt(const MahjongConfidenceInputs& inputs) const {
    Terms terms;
    if (!inputs.action_probabilities.empty()) {
        double sum = 0.0;
        double entropy = 0.0;
        for (const double probability : inputs.action_probabilities) {
            require_unit(probability);
            sum += probability;
            if (probability > 0.0)
                entropy -= probability * std::log(probability);
        }
        if (std::abs(sum - 1.0) > 1e-6)
            throw std::invalid_argument("action_probabilities must sum to 1");
        const std::size_t actions = inputs.action_probabilities.size();
        const double normalized = actions > 1 ? entropy / std::log(static_cast<double>(actions)) : 0.0;
        terms.add(1.0 - std::clamp(normalized, 0.0, 1.0));
    }
    if (inputs.belief_stability) {
        const BeliefStability& stability = *inputs.belief_stability;
        if (stability.total == 0 || stability.agreeing > stability.total)
            throw std::invalid_argument("belief_stability needs 0 <= agreeing <= total and total >= 1");
        terms.add(static_cast<double>(stability.agreeing) / static_cast<double>(stability.total));
    }
    return finish(terms, inputs.engine_disagreement);
}

} /* namespace kadoka::reevaluation */
