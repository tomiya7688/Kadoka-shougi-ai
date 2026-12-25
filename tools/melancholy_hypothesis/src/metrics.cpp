#include "kadoka/melancholy/metrics.hpp"

namespace kadoka::melancholy {

namespace {

/*
{
  "責務": { "has_tested_prediction": "仮説（#418）が1つ以上の検査済み予測を持つかを判定する" },
  "引数": { "h": "判定する仮説（#418）" },
  "戻り値": { "result": "tested が true の予測が1つ以上あれば true" }
}
*/
bool has_tested_prediction(const Hypothesis& h) {
    for (const Prediction& prediction : h.predictions) {
        if (prediction.tested) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "is_terminal": "仮説（#418）が反証または改訂で終了した状態かを判定する" },
  "引数": { "h": "判定する仮説（#418）" },
  "戻り値": { "result": "状態が Falsified または Revised なら true" }
}
*/
bool is_terminal(const Hypothesis& h) {
    return h.status == HypothesisStatus::Falsified || h.status == HypothesisStatus::Revised;
}

/*
{
  "責務": { "has_successor": "指定した仮説（#418）の改訂後継が集合内にあるかを判定する" },
  "引数": { "set": "仮説（#418）集合", "id": "後継を探す元の仮説の識別子" },
  "戻り値": { "result": "parent が id に等しい仮説（#418）が1つでもあれば true" }
}
*/
bool has_successor(const HypothesisSet& set, std::uint32_t id) {
    for (const Hypothesis& candidate : set.entries()) {
        if (candidate.parent.has_value() && candidate.parent.value() == id) {
            return true;
        }
    }
    return false;
}

} /* namespace */

/*
{
  "責務": { "prediction_accuracy": "集合内の検査済み予測のうち、反例にならず支持された割合を求める" },
  "処理": [
    "全仮説（#418）の予測を走査し、tested が true のものだけを数える",
    "failed が false のものを支持として数える",
    "検査済みが 0 件なら未定義を返す"
  ],
  "引数": { "set": "仮説（#418）集合" },
  "戻り値": { "accuracy": "支持された検査済み予測の割合（0以上1以下）。検査済みが無ければ nullopt" },
  "副作用": ["なし（集合は変更しない）"]
}
*/
std::optional<double> prediction_accuracy(const HypothesisSet& set) {
    std::size_t tested = 0;
    std::size_t held = 0;
    for (const Hypothesis& h : set.entries()) {
        for (const Prediction& prediction : h.predictions) {
            if (!prediction.tested) {
                continue;
            }
            ++tested;
            if (!prediction.failed) {
                ++held;
            }
        }
    }
    if (tested == 0) {
        return std::nullopt;
    }
    return static_cast<double>(held) / static_cast<double>(tested);
}

/*
{
  "責務": { "falsification_rate": "検査済み予測を持つ仮説（#418）のうち、反証された（Falsified）仮説の割合を求める" },
  "処理": [
    "tested な予測を1つ以上持つ仮説（#418）を分母に数える",
    "そのうち状態が Falsified の仮説（#418）を分子に数える",
    "分母が 0 なら未定義を返す"
  ],
  "引数": { "set": "仮説（#418）集合" },
  "戻り値": { "rate": "反証された仮説（#418）の割合（0以上1以下）。分母が 0 なら nullopt" },
  "副作用": ["なし（集合は変更しない）"]
}
*/
std::optional<double> falsification_rate(const HypothesisSet& set) {
    std::size_t tested_hypotheses = 0;
    std::size_t falsified = 0;
    for (const Hypothesis& h : set.entries()) {
        if (!has_tested_prediction(h)) {
            continue;
        }
        ++tested_hypotheses;
        if (h.status == HypothesisStatus::Falsified) {
            ++falsified;
        }
    }
    if (tested_hypotheses == 0) {
        return std::nullopt;
    }
    return static_cast<double>(falsified) / static_cast<double>(tested_hypotheses);
}

/*
{
  "責務": { "revision_coverage_rate": "反証または改訂で終了した仮説（#418）のうち、改訂後継が作られた割合を求める" },
  "処理": [
    "状態が Falsified または Revised の仮説（#418）を分母に数える",
    "その仮説（#418）の id を parent に持つ仮説が集合内にあれば分子に数える",
    "分母が 0 なら未定義を返す"
  ],
  "引数": { "set": "仮説（#418）集合" },
  "戻り値": { "rate": "後継を持つ終了仮説（#418）の割合（0以上1以下）。分母が 0 なら nullopt" },
  "副作用": ["なし（集合は変更しない）"]
}
*/
std::optional<double> revision_coverage_rate(const HypothesisSet& set) {
    std::size_t terminal = 0;
    std::size_t covered = 0;
    for (const Hypothesis& h : set.entries()) {
        if (!is_terminal(h)) {
            continue;
        }
        ++terminal;
        if (has_successor(set, h.id)) {
            ++covered;
        }
    }
    if (terminal == 0) {
        return std::nullopt;
    }
    return static_cast<double>(covered) / static_cast<double>(terminal);
}

/*
{
  "責務": { "compute_metrics": "仮説集合（#418）の同一性指標の組を一度に計算する" },
  "引数": { "set": "仮説（#418）集合" },
  "戻り値": { "metrics": "3つの指標の組" },
  "副作用": ["なし（集合は変更しない）"]
}
*/
HypothesisMetrics compute_metrics(const HypothesisSet& set) {
    HypothesisMetrics metrics;
    metrics.prediction_accuracy = prediction_accuracy(set);
    metrics.falsification_rate = falsification_rate(set);
    metrics.revision_coverage_rate = revision_coverage_rate(set);
    return metrics;
}

/*
{
  "責務": { "falsification_gain": "ablation の Full と SupportOnly の得点差（#418）を求める" },
  "処理": [
    "Full と SupportOnly の出現数を数え、それぞれ得点を保持する",
    "どちらかが0件または2件以上なら未定義を返す",
    "どちらかの得点が未測定なら未定義を返す",
    "Full の得点から SupportOnly の得点を引いて返す"
  ],
  "引数": { "scores": "ablation 構成ごとの得点の列" },
  "戻り値": { "gain": "Full - SupportOnly。比較できなければ nullopt" },
  "副作用": ["なし"]
}
*/
std::optional<double> falsification_gain(const std::vector<AblationScore>& scores) {
    std::optional<double> full;
    std::optional<double> support_only;
    int full_count = 0;
    int support_count = 0;
    for (const AblationScore& entry : scores) {
        if (entry.config == AblationConfig::Full) {
            ++full_count;
            full = entry.score;
        } else if (entry.config == AblationConfig::SupportOnly) {
            ++support_count;
            support_only = entry.score;
        }
    }
    if (full_count != 1 || support_count != 1 || !full.has_value() || !support_only.has_value()) {
        return std::nullopt;
    }
    return *full - *support_only;
}

} /* namespace kadoka::melancholy */
