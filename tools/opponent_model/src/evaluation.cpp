#include "kadoka/opponent_model/evaluation.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::opponent_model {
namespace {

/* {
  "責務": "得点が0以上1以下の有限値であることを検証する",
  "処理": ["NaN、無限大、範囲外を拒否する"],
  "引数": {"score": "検証する得点"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "範囲外または非有限なら std::invalid_argument",
  "補足": "勝ち1、引き分け0.5、負け0の得点を前提とする"
} */
void validate_score(double score) {
    if (!std::isfinite(score) || score < 0.0 || score > 1.0) {
        throw std::invalid_argument("得点は0以上1以下の有限値であること");
    }
}

/* {
  "責務": "相手IDが空でないことを検証する",
  "処理": ["空文字なら例外を送出する"],
  "引数": {"id": "検証する相手ID"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "空なら std::invalid_argument",
  "補足": "識別子の文字種は制限しない"
} */
void validate_id(const std::string& id) {
    if (id.empty()) {
        throw std::invalid_argument("相手IDは空文字を許さない");
    }
}

/* {
  "責務": "バイト列の 64bit FNV-1a ハッシュを求める",
  "処理": ["オフセット基数から始め、各バイトを XOR してから素数を掛ける"],
  "引数": {"text": "ハッシュするバイト列"},
  "戻り値": "64bit ハッシュ値",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "暗号用途ではなく、分割と指紋を決定的にするためだけに使う"
} */
std::uint64_t fnv1a(const std::string& text) {
    std::uint64_t hash = 1469598103934665603ULL;
    for (const unsigned char byte : text) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }
    return hash;
}

} // namespace

CalibrationReport compute_calibration(const std::vector<CalibrationSample>& samples, std::size_t bin_count) {
    if (bin_count == 0) {
        throw std::invalid_argument("区間数は1以上であること");
    }
    CalibrationReport report;
    report.bins.resize(bin_count);
    std::vector<double> predicted_sum(bin_count, 0.0);
    std::vector<std::size_t> occurred_count(bin_count, 0);
    for (std::size_t i = 0; i < bin_count; ++i) {
        report.bins[i].lower = static_cast<double>(i) / static_cast<double>(bin_count);
        report.bins[i].upper = static_cast<double>(i + 1) / static_cast<double>(bin_count);
    }
    for (const CalibrationSample& sample : samples) {
        if (!std::isfinite(sample.predicted) || sample.predicted < 0.0 || sample.predicted > 1.0) {
            throw std::invalid_argument("予測確率は0以上1以下の有限値であること");
        }
        // 1.0 は最後の区間へ入れ、区間の添字が範囲外にならないようにする
        const std::size_t index =
            std::min(static_cast<std::size_t>(sample.predicted * static_cast<double>(bin_count)), bin_count - 1);
        report.bins[index].count += 1;
        predicted_sum[index] += sample.predicted;
        if (sample.occurred) {
            occurred_count[index] += 1;
        }
    }
    report.sample_count = samples.size();
    double weighted_error = 0.0;
    for (std::size_t i = 0; i < bin_count; ++i) {
        CalibrationBin& bin = report.bins[i];
        if (bin.count == 0) {
            continue;
        }
        const double count = static_cast<double>(bin.count);
        bin.mean_predicted = predicted_sum[i] / count;
        bin.observed_rate = static_cast<double>(occurred_count[i]) / count;
        const double gap = std::fabs(bin.mean_predicted - bin.observed_rate);
        weighted_error += (count / static_cast<double>(samples.size())) * gap;
        report.max_calibration_error = std::max(report.max_calibration_error, gap);
    }
    report.expected_calibration_error = weighted_error;
    return report;
}

ExploitGainReport measure_exploit_gain(const std::vector<PairedGame>& games) {
    if (games.size() < 2) {
        throw std::invalid_argument("搾取利得の統計量には2局以上が必要");
    }
    std::vector<double> gains;
    gains.reserve(games.size());
    for (const PairedGame& game : games) {
        validate_id(game.opponent_id);
        validate_score(game.baseline_score);
        validate_score(game.exploit_score);
        gains.push_back(game.exploit_score - game.baseline_score);
    }
    const double n = static_cast<double>(gains.size());
    double sum = 0.0;
    for (const double gain : gains) {
        sum += gain;
    }
    const double mean = sum / n;
    double squared = 0.0;
    for (const double gain : gains) {
        squared += (gain - mean) * (gain - mean);
    }
    // 不偏分散（n - 1 で割る）から平均の標準誤差を求める
    const double variance = squared / (n - 1.0);
    const double standard_error = std::sqrt(variance / n);
    // 正規近似の両側95%の z 値（1.96）
    const double z_95 = 1.96;
    ExploitGainReport report;
    report.games = gains.size();
    report.mean_gain = mean;
    report.standard_error = standard_error;
    report.ci_low = mean - z_95 * standard_error;
    report.ci_high = mean + z_95 * standard_error;
    return report;
}

void MatchupMatrix::record(const std::string& row, const std::string& column, double score) {
    validate_id(row);
    validate_id(column);
    if (row == column) {
        throw std::invalid_argument("対戦表の行と列は異なる相手であること");
    }
    validate_score(score);
    Cell& from_row = cells_[{row, column}];
    from_row.score_sum += score;
    from_row.games += 1;
    // 列の相手から見た得点は 1 - score として反対側にも記録する
    Cell& from_column = cells_[{column, row}];
    from_column.score_sum += 1.0 - score;
    from_column.games += 1;
}

std::optional<double> MatchupMatrix::win_rate(const std::string& row, const std::string& column) const {
    const auto found = cells_.find({row, column});
    if (found == cells_.end() || found->second.games == 0) {
        return std::nullopt;
    }
    return found->second.score_sum / static_cast<double>(found->second.games);
}

std::vector<std::string> MatchupMatrix::opponent_ids() const {
    std::set<std::string> ids;
    for (const auto& entry : cells_) {
        ids.insert(entry.first.first);
    }
    return std::vector<std::string>(ids.begin(), ids.end());
}

HeldOutSplit split_held_out(const std::vector<std::string>& opponent_ids, std::size_t heldout_count,
                            std::uint64_t seed) {
    std::set<std::string> unique;
    for (const std::string& id : opponent_ids) {
        validate_id(id);
        if (!unique.insert(id).second) {
            throw std::invalid_argument("相手IDは重複させないこと");
        }
    }
    if (heldout_count == 0 || heldout_count >= opponent_ids.size()) {
        throw std::invalid_argument("held-out の相手数は1以上かつ総数未満であること");
    }
    // 種と ID から決定的な順序を作り、先頭を held-out に使う
    std::vector<std::pair<std::uint64_t, std::string>> ordered;
    ordered.reserve(unique.size());
    for (const std::string& id : unique) {
        ordered.emplace_back(fnv1a(std::to_string(seed) + ":" + id), id);
    }
    std::sort(ordered.begin(), ordered.end());
    HeldOutSplit split;
    for (std::size_t i = 0; i < ordered.size(); ++i) {
        if (i < heldout_count) {
            split.heldout.push_back(ordered[i].second);
        } else {
            split.train.push_back(ordered[i].second);
        }
    }
    std::sort(split.heldout.begin(), split.heldout.end());
    std::sort(split.train.begin(), split.train.end());
    return split;
}

TrapRiskReport evaluate_trap_risk(const std::vector<TrapResult>& results, double max_regression) {
    if (!std::isfinite(max_regression) || max_regression < 0.0) {
        throw std::invalid_argument("max_regression は0以上の有限値であること");
    }
    TrapRiskReport report;
    std::size_t failures = 0;
    double worst = 0.0;
    bool first = true;
    for (const TrapResult& result : results) {
        validate_score(result.baseline_score);
        validate_score(result.trap_score);
        const double delta = result.trap_score - result.baseline_score;
        if (result.trap_applied) {
            report.applied_count += 1;
            if (result.trap_score < result.baseline_score) {
                failures += 1;
            }
        }
        if (delta < -max_regression) {
            report.regression_count += 1;
        }
        if (first || delta < worst) {
            worst = delta;
            first = false;
        }
    }
    if (report.applied_count > 0) {
        report.trap_failure_rate = static_cast<double>(failures) / static_cast<double>(report.applied_count);
    }
    report.worst_case_regression = first ? 0.0 : worst;
    return report;
}

std::uint64_t model_fingerprint(const ModelConfig& config, std::string_view version) {
    if (version.empty()) {
        throw std::invalid_argument("モデル版名は空文字を許さない");
    }
    // 設定の各値を固定表記で連結する。追加や並べ替えは指紋を変えるため、順序を変えないこと
    char buffer[256];
    const int written =
        std::snprintf(buffer, sizeof(buffer), "%.17g|%.17g|%.17g|%.17g|%.17g", config.prior_strength,
                      config.min_confidence, config.max_robust_drop_cp, config.model_risk_penalty, config.min_coverage);
    if (written < 0 || static_cast<std::size_t>(written) >= sizeof(buffer)) {
        throw std::invalid_argument("設定の指紋の表記が長すぎる");
    }
    return fnv1a(std::string(version) + "|" + buffer);
}

} // namespace kadoka::opponent_model
