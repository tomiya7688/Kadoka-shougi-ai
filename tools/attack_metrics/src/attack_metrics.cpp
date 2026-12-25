#include "kadoka/attack_metrics/attack_metrics.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::attack_metrics {
namespace {

// 両側 95% の標準正規分布の分位点
constexpr double kZ95 = 1.959963984540054;

/* {
  "責務": "1件の記録の数値（手数・ノード数・時間）が範囲内かを確かめる",
  "処理": ["plies と nodes が 0 以上かを確かめる", "time_ms が 0 以上の有限値かを確かめる"],
  "引数": {
    "record": "検査する記録",
    "index": "記録の位置（エラー文に使う）"
  },
  "戻り値": "なし（範囲外なら例外を送出する）",
  "副作用": "なし",
  "エラー": "範囲外なら invalid_argument",
  "補足": ["負の手数やノード数は記録の取り違えとして扱う"]
} */
void validate_record(const AttackRecord& record, const std::size_t index) {
    if (record.plies < 0)
        throw std::invalid_argument("records[" + std::to_string(index) + "].plies は 0 以上である必要があります");
    if (record.nodes < 0)
        throw std::invalid_argument("records[" + std::to_string(index) + "].nodes は 0 以上である必要があります");
    if (!std::isfinite(record.time_ms) || record.time_ms < 0.0)
        throw std::invalid_argument("records[" + std::to_string(index) +
                                    "].time_ms は 0 以上の有限値である必要があります");
}

/* {
  "責務": "割合を分母付きで求め、分母が 0 なら nullopt を返す",
  "処理": ["分母が 0 なら nullopt を返す", "分子を分母で割る"],
  "引数": {
    "numerator": "分子",
    "denominator": "分母"
  },
  "戻り値": "割合。分母が 0 のときは nullopt",
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["分母 0 を 0.0 と見なさないことで、データが無い指標を誤って 0 と読まないようにする"]
} */
std::optional<double> ratio(const std::size_t numerator, const std::size_t denominator) {
    if (denominator == 0)
        return std::nullopt;
    return static_cast<double>(numerator) / static_cast<double>(denominator);
}

} // namespace

/* {
  "責務": "攻撃性能の記録の列から AttackMetrics を集計する",
  "処理": [
    "各記録の値の範囲を検査する",
    "結果ごとに件数と寄せ手数を数える",
    "勝ちが確認された局面を分母にして勝ち切り率と信頼区間を求める",
    "詰みの真偽が確認できた記録から詰み発見率・詰み正答率・誤証明率を求める",
    "探索ノード数と時間の平均を求める"
  ],
  "引数": {
    "records": "攻撃性能の記録の列（空でもよい）"
  },
  "戻り値": "集計結果 AttackMetrics",
  "副作用": "なし",
  "エラー": "plies や nodes が負、time_ms が負または非有限の場合は invalid_argument",
  "補足": ["空の列は件数 0 と、すべて nullopt の結果を返す", "unknown の結果は勝ち切り率の分子に入れず、known_win_unknown_count で別に数える"]
} */
AttackMetrics compute_attack_metrics(const std::span<const AttackRecord> records) {
    AttackMetrics metrics;
    metrics.n_records = records.size();

    double win_plies_sum = 0.0;
    double nodes_sum = 0.0;
    double time_sum = 0.0;

    // 詰みの検査に使う件数
    std::size_t mate_judged = 0;
    std::size_t mate_correct = 0;
    std::size_t mate_truth_true = 0;
    std::size_t mate_detected = 0;
    std::size_t mate_claim_judged = 0;
    std::size_t false_proofs = 0;

    for (std::size_t i = 0; i < records.size(); ++i) {
        const AttackRecord& record = records[i];
        validate_record(record, i);

        // 結果ごとに件数を数え、勝ちの手数を寄せ手数の材料にする
        switch (record.outcome) {
        case Outcome::Win:
            ++metrics.win_count;
            win_plies_sum += static_cast<double>(record.plies);
            break;
        case Outcome::Loss:
            ++metrics.loss_count;
            break;
        case Outcome::Draw:
            ++metrics.draw_count;
            break;
        case Outcome::Unknown:
            ++metrics.unknown_count;
            break;
        }

        // 勝ちが確認された局面だけを勝ち切り率の分母にする
        if (record.known_win) {
            ++metrics.known_win_count;
            if (record.outcome == Outcome::Win)
                ++metrics.known_win_win_count;
            if (record.outcome == Outcome::Unknown)
                ++metrics.known_win_unknown_count;
        }

        // 詰みの真偽が確認できた記録だけで正答率と誤証明率を求める
        if (record.mate_truth.has_value()) {
            const bool truth = *record.mate_truth;
            ++mate_judged;
            if (record.mate_claimed == truth)
                ++mate_correct;
            if (truth) {
                ++mate_truth_true;
                if (record.mate_claimed)
                    ++mate_detected;
            }
            if (record.mate_claimed) {
                ++mate_claim_judged;
                if (!truth)
                    ++false_proofs;
            }
        }

        nodes_sum += static_cast<double>(record.nodes);
        time_sum += record.time_ms;
    }

    metrics.win_conversion_rate = ratio(metrics.known_win_win_count, metrics.known_win_count);
    metrics.win_conversion_ci95 = wilson_interval_95(metrics.known_win_win_count, metrics.known_win_count);
    metrics.mate_accuracy = ratio(mate_correct, mate_judged);
    metrics.mate_detection_rate = ratio(mate_detected, mate_truth_true);
    metrics.false_proof_rate = ratio(false_proofs, mate_claim_judged);
    metrics.attack_failure_rate = ratio(metrics.loss_count + metrics.draw_count, metrics.n_records);
    if (metrics.win_count > 0)
        metrics.mean_win_plies = win_plies_sum / static_cast<double>(metrics.win_count);
    if (metrics.n_records > 0) {
        metrics.mean_nodes = nodes_sum / static_cast<double>(metrics.n_records);
        metrics.mean_time_ms = time_sum / static_cast<double>(metrics.n_records);
    }
    return metrics;
}

/* {
  "責務": "成功数と試行数から 95% Wilson 信頼区間を求める",
  "処理": ["試行数 0 は nullopt を返す", "成功数が試行数を超えるなら例外を送出する", "Wilson のスコア区間を [0, 1] に収めて返す"],
  "引数": {
    "successes": "成功数（試行数以下）",
    "trials": "試行数"
  },
  "戻り値": "下限と上限の Interval。試行数 0 のときは nullopt",
  "副作用": "なし",
  "エラー": "成功数が試行数を超える場合は invalid_argument",
  "補足": ["z は 1.959963984540054（両側 95%）を使う"]
} */
std::optional<Interval> wilson_interval_95(const std::size_t successes, const std::size_t trials) {
    if (successes > trials)
        throw std::invalid_argument("successes は trials 以下である必要があります");
    if (trials == 0)
        return std::nullopt;

    const double n = static_cast<double>(trials);
    const double p = static_cast<double>(successes) / n;
    const double z2 = kZ95 * kZ95;
    const double denominator = 1.0 + z2 / n;
    const double center = (p + z2 / (2.0 * n)) / denominator;
    const double half = kZ95 * std::sqrt(p * (1.0 - p) / n + z2 / (4.0 * n * n)) / denominator;

    Interval interval;
    interval.low = std::max(0.0, center - half);
    interval.high = std::min(1.0, center + half);
    return interval;
}

/* {
  "責務": "同じ固定 SFEN 集合での攻撃側と基準側の記録を、局面ごとに対応づけて比べる",
  "処理": [
    "両方の列の件数と id の並びが一致するかを確かめる",
    "各組で、どちらかが unknown なら unknown_pairs に数える",
    "残りの組で勝敗の一致・不一致を 2x2 表に数える",
    "known の組での各側の勝率を求める"
  ],
  "引数": {
    "attacker": "攻撃側の記録の列（固定 SFEN 集合の順）",
    "baseline": "基準側の記録の列（attacker と同じ id の並び）"
  },
  "戻り値": "PairedComparison",
  "副作用": "なし",
  "エラー": "件数が違う、または同じ位置の id が違う場合は invalid_argument",
  "補足": [
    "基準探索の種類と予算は本関数の外で決める（Issue #195 の仕様不足。仮の値は未定）",
    "p 値や合格閾値は定義しない（初回測定の後に決める）"
  ]
} */
PairedComparison compare_paired_outcomes(const std::span<const AttackRecord> attacker,
                                         const std::span<const AttackRecord> baseline) {
    if (attacker.size() != baseline.size())
        throw std::invalid_argument("attacker と baseline の件数は一致している必要があります");

    PairedComparison result;
    result.n_pairs = attacker.size();

    // 勝率の分母に入る known の組の件数
    std::size_t known_pairs = 0;
    std::size_t attacker_wins = 0;
    std::size_t baseline_wins = 0;

    for (std::size_t i = 0; i < attacker.size(); ++i) {
        const AttackRecord& a = attacker[i];
        const AttackRecord& b = baseline[i];
        if (a.id != b.id)
            throw std::invalid_argument("位置 " + std::to_string(i) + " の id が attacker と baseline で一致しません");

        // unknown を含む組は勝敗が確定しないので 2x2 表に入れない
        if (a.outcome == Outcome::Unknown || b.outcome == Outcome::Unknown) {
            ++result.unknown_pairs;
            continue;
        }

        ++known_pairs;
        const bool a_win = a.outcome == Outcome::Win;
        const bool b_win = b.outcome == Outcome::Win;
        if (a_win)
            ++attacker_wins;
        if (b_win)
            ++baseline_wins;

        if (a_win && b_win)
            ++result.both_win;
        else if (a_win)
            ++result.attacker_only_win;
        else if (b_win)
            ++result.baseline_only_win;
        else
            ++result.both_not_win;
    }

    result.attacker_win_rate = ratio(attacker_wins, known_pairs);
    result.baseline_win_rate = ratio(baseline_wins, known_pairs);
    return result;
}

} // namespace kadoka::attack_metrics
