#include "kadoka/rule_belief/belief_metrics.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::rule_belief {

namespace {

/*
{
  "責務": { "check_probability": "確率として使える値（有限で0以上1以下）かを検査する" },
  "処理": ["値が有限で0以上1以下かを検査する"],
  "引数": { "p": "検査する値", "name": "エラー文に出す引数名" },
  "エラー": { "std::invalid_argument": "範囲外または非有限" }
}
*/
void check_probability(const double p, const char* name) {
    if (!std::isfinite(p) || p < 0.0 || p > 1.0) {
        throw std::invalid_argument(std::string(name) + " must be finite and within [0, 1]");
    }
}

} // namespace

/*
{
  "責務": { "binary_entropy_bits": "確率 p の二値エントロピーをビット単位で返す" },
  "処理": [
    "p が有限で 0 以上 1 以下かを検査する",
    "p が 0 または 1 なら 0 を返す",
    "-p log2 p - (1-p) log2 (1-p) を計算する"
  ],
  "引数": { "p": "確率" },
  "戻り値": { "entropy": "0以上1以下のビット数" },
  "エラー": { "std::invalid_argument": "p が範囲外または非有限" }
}
*/
double binary_entropy_bits(const double p) {
    check_probability(p, "p");
    if (p == 0.0 || p == 1.0) {
        return 0.0;
    }
    const double entropy = -p * std::log2(p) - (1.0 - p) * std::log2(1.0 - p);
    return std::clamp(entropy, 0.0, 1.0);
}

/*
{
  "責務": { "summarize_beliefs": "graph の命題を走査し、件数・不確実性・反例の要約を作る" },
  "処理": [
    "命題IDの昇順に各命題の状態を判定する",
    "信頼度の二値エントロピーを平均する（空なら0）",
    "反例数と reopen 回数を合計する"
  ],
  "引数": { "graph": "要約する Rule Belief Graph" },
  "戻り値": { "summary": "要約値" }
}
*/
BeliefSummary summarize_beliefs(const RuleBeliefGraph& graph) {
    BeliefSummary summary;
    double entropy_sum = 0.0;
    for (const std::string& id : graph.ids()) {
        summary.hypothesis_count += 1;
        switch (graph.status(id)) {
        case HypothesisStatus::Confirmed:
            summary.confirmed_count += 1;
            break;
        case HypothesisStatus::Uncertain:
            summary.uncertain_count += 1;
            break;
        case HypothesisStatus::Contested:
            summary.contested_count += 1;
            break;
        }
        entropy_sum += binary_entropy_bits(graph.confidence(id));
        const RuleHypothesis& hypothesis = graph.hypothesis(id);
        summary.total_contradictions += hypothesis.contradictions;
        summary.total_reopens += hypothesis.reopen_count;
    }
    if (summary.hypothesis_count > 0) {
        summary.mean_entropy_bits = entropy_sum / static_cast<double>(summary.hypothesis_count);
    }
    return summary;
}

/*
{
  "責務": { "expected_calibration_error": "予測確率と実際の結果のずれを、等間隔の区間ごとの重み付き平均で測る（ECE）" },
  "処理": [
    "bins が 1 以上かを検査する",
    "各サンプルの予測確率が有限で 0 以上 1 以下かを検査する",
    "予測確率 p を floor(p * bins) の区間へ入れる（p = 1 は最後の区間）",
    "区間ごとに 予測平均 と 観測の正例率 の差の絶対値を、件数の比で重み付けして合計する"
  ],
  "引数": {
    "samples": "予測と結果の組の一覧（空なら誤差は0）",
    "bins": "区間数（1以上）"
  },
  "戻り値": { "ece": "0以上1以下の較正誤差" },
  "エラー": { "std::invalid_argument": "bins が 0、または予測確率が範囲外・非有限" }
}
*/
double expected_calibration_error(const std::vector<CalibrationSample>& samples, const std::size_t bins) {
    if (bins == 0) {
        throw std::invalid_argument("bins must be at least 1");
    }
    if (samples.empty()) {
        return 0.0;
    }
    struct Bucket {
        std::size_t count = 0;
        double predicted_sum = 0.0;
        std::size_t positive = 0;
    };
    std::vector<Bucket> buckets(bins);
    for (const CalibrationSample& sample : samples) {
        check_probability(sample.predicted, "predicted");
        const auto raw_index = static_cast<std::size_t>(std::floor(sample.predicted * static_cast<double>(bins)));
        const std::size_t index = std::min(raw_index, bins - 1);
        buckets[index].count += 1;
        buckets[index].predicted_sum += sample.predicted;
        if (sample.observed) {
            buckets[index].positive += 1;
        }
    }
    const double total = static_cast<double>(samples.size());
    double ece = 0.0;
    for (const Bucket& bucket : buckets) {
        if (bucket.count == 0) {
            continue;
        }
        const double count = static_cast<double>(bucket.count);
        const double mean_predicted = bucket.predicted_sum / count;
        const double observed_rate = static_cast<double>(bucket.positive) / count;
        ece += (count / total) * std::fabs(mean_predicted - observed_rate);
    }
    return std::clamp(ece, 0.0, 1.0);
}

} // namespace kadoka::rule_belief
