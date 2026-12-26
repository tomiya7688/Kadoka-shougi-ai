#include "kadoka/melancholy/metrics.hpp"

#include <optional>

namespace kadoka::melancholy {

/*
{
  "責務": { "measure_set": "仮説（#418）集合の全仮説を走査して SetMetrics を求める" },
  "処理": [
    "全仮説（#418）の状態を数え、Falsified と Revised の件数を求める",
    "各予測について、検査済みの件数と、検査済みかつ外れた件数を数える",
    "予測の正解率と反証率を、分母が0でない時だけ求める",
    "hypothesis_debt で負債の件数を求める"
  ],
  "引数": { "set": "指標を求める仮説（#418）集合。読み取りだけを行う" },
  "戻り値": { "metrics": "件数と指標を納めた SetMetrics" },
  "副作用": ["なし"]
}
*/
SetMetrics measure_set(const HypothesisSet& set) {
    SetMetrics metrics;
    metrics.entries = set.entries().size();
    for (const Hypothesis& h : set.entries()) {
        if (is_live(h.status)) {
            ++metrics.live;
        }
        if (h.status == HypothesisStatus::Falsified) {
            ++metrics.falsified;
        }
        if (h.status == HypothesisStatus::Revised) {
            ++metrics.revised;
        }
        for (const Prediction& p : h.predictions) {
            if (!p.tested) {
                continue;
            }
            ++metrics.predictions_tested;
            if (p.failed) {
                ++metrics.predictions_failed;
            }
        }
    }
    if (metrics.predictions_tested > 0) {
        const double tested = static_cast<double>(metrics.predictions_tested);
        const double failed = static_cast<double>(metrics.predictions_failed);
        metrics.prediction_accuracy = (tested - failed) / tested;
    }
    if (metrics.entries > 0) {
        metrics.falsification_rate = static_cast<double>(metrics.falsified) / static_cast<double>(metrics.entries);
    }
    metrics.debt = hypothesis_debt(set);
    return metrics;
}

} /* namespace kadoka::melancholy */
