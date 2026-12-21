#include "kadoka/minimax_regret/minimax_regret.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::minimax_regret {
namespace {

// 切り上げの件数を求めるときに許す誤差（件数の単位）。
constexpr double kCountTolerance = 1e-9;

/* {
  "責務": {
    "require_finite": "値が有限であることを確かめる"
  },
  "処理": [
    "有限性を検証する"
  ],
  "引数": {
    "value": "検査する値",
    "message": "失敗時の理由"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "非有限ならinvalid_argument"
  ]
} */
void require_finite(const double value, const char* message) {
    if (!std::isfinite(value))
        throw std::invalid_argument(message);
}

/* {
  "責務": {
    "require_inputs": "後悔と確率の列の件数・有限性・空でないことを確かめる"
  },
  "処理": [
    "件数の一致と空でないことを検証する",
    "後悔と確率の有限性を検証する",
    "確率が負でないことを検証する"
  ],
  "引数": {
    "regrets": "場合ごとの後悔",
    "weights": "場合ごとの確率"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不正な入力はinvalid_argument"
  ]
} */
void require_inputs(std::span<const double> regrets, std::span<const double> weights) {
    if (regrets.empty())
        throw std::invalid_argument("regret list must not be empty");
    if (regrets.size() != weights.size())
        throw std::invalid_argument("regret and weight counts must match");
    for (const double value : regrets)
        require_finite(value, "regret must be finite");
    for (const double weight : weights) {
        require_finite(weight, "probability must be finite");
        if (weight < 0.0)
            throw std::invalid_argument("probability must not be negative");
    }
}

/* {
  "責務": {
    "mean_of": "値の列の算術平均を求める"
  },
  "処理": [
    "合計を件数で割る"
  ],
  "引数": {
    "values": "値の列（空でないこと）"
  },
  "戻り値": {
    "mean": "算術平均"
  },
  "副作用": [],
  "エラー": [
    "なし"
  ]
} */
double mean_of(std::span<const double> values) {
    double total = 0.0;
    for (const double value : values)
        total += value;
    return total / static_cast<double>(values.size());
}

} // namespace

RegretMatrix::RegretMatrix(const std::size_t candidate_count, std::vector<Scenario> scenarios)
    : candidate_count_(candidate_count), scenarios_(std::move(scenarios)),
      values_(candidate_count * scenarios_.size(), std::nullopt) {
    for (const Scenario& scenario : scenarios_) {
        require_finite(scenario.probability, "scenario probability must be finite");
        if (scenario.probability < 0.0)
            throw std::invalid_argument("scenario probability must not be negative");
    }
}

void RegretMatrix::set_value(const std::size_t candidate, const std::size_t scenario, const double value) {
    if (candidate >= candidate_count_ || scenario >= scenarios_.size())
        throw std::out_of_range("regret matrix index is out of range");
    require_finite(value, "matrix value must be finite");
    values_[candidate * scenarios_.size() + scenario] = value;
}

std::size_t RegretMatrix::candidate_count() const noexcept {
    return candidate_count_;
}

std::size_t RegretMatrix::scenario_count() const noexcept {
    return scenarios_.size();
}

const std::vector<Scenario>& RegretMatrix::scenarios() const noexcept {
    return scenarios_;
}

std::optional<double> RegretMatrix::value(const std::size_t candidate, const std::size_t scenario) const {
    if (candidate >= candidate_count_ || scenario >= scenarios_.size())
        throw std::out_of_range("regret matrix index is out of range");
    return values_[candidate * scenarios_.size() + scenario];
}

RegretMatrix plausible_only(const RegretMatrix& matrix, const double min_probability) {
    require_finite(min_probability, "minimum probability must be finite");
    if (min_probability < 0.0)
        throw std::invalid_argument("minimum probability must not be negative");

    // 残す場合の元の添字を集める。
    std::vector<std::size_t> kept;
    std::vector<Scenario> scenarios;
    for (std::size_t s = 0; s < matrix.scenario_count(); ++s) {
        const Scenario& scenario = matrix.scenarios()[s];
        if (scenario.plausible && scenario.probability >= min_probability) {
            kept.push_back(s);
            scenarios.push_back(scenario);
        }
    }

    RegretMatrix filtered(matrix.candidate_count(), std::move(scenarios));
    for (std::size_t c = 0; c < matrix.candidate_count(); ++c) {
        for (std::size_t i = 0; i < kept.size(); ++i) {
            const auto value = matrix.value(c, kept[i]);
            if (value.has_value())
                filtered.set_value(c, i, *value);
        }
    }
    return filtered;
}

/* {
  "責務": {
    "hindsight_best": "場合ごとの後知恵最善を求める。欠損を含む列は未定にする"
  },
  "処理": [
    "場合の添字を確かめる",
    "列に欠損が1つでもあれば nullopt を返す",
    "全候補の評価値の最大を求める"
  ],
  "引数": {
    "matrix": "評価行列",
    "scenario": "場合の添字"
  },
  "戻り値": {
    "best": "後知恵最善の評価値。欠損がある、または候補が無ければ nullopt"
  },
  "副作用": [],
  "エラー": [
    "場合の添字が範囲外なら out_of_range"
  ],
  "補足": [
    "欠損を除いて最大を取ると、真の最善が欠けた場合に欠損の無い候補が後悔0で選ばれるため、列ごと未定にする（#374 欠損の扱いの修正）"
  ]
} */
std::optional<double> hindsight_best(const RegretMatrix& matrix, const std::size_t scenario) {
    if (scenario >= matrix.scenario_count())
        throw std::out_of_range("scenario index is out of range");
    std::optional<double> best;
    for (std::size_t c = 0; c < matrix.candidate_count(); ++c) {
        const auto value = matrix.value(c, scenario);
        // 欠損が1つでもあれば、真の最善がその中にあり得るため未定にする。
        if (!value.has_value())
            return std::nullopt;
        if (!best.has_value() || *value > *best)
            best = value;
    }
    return best;
}

std::optional<double> regret(const RegretMatrix& matrix, const std::size_t candidate, const std::size_t scenario) {
    const auto value = matrix.value(candidate, scenario);
    const auto best = hindsight_best(matrix, scenario);
    if (!value.has_value() || !best.has_value())
        return std::nullopt;
    return *best - *value;
}

std::string MinimaxRegretCriterion::name() const {
    return "minimax_regret";
}

double MinimaxRegretCriterion::aggregate(std::span<const double> regrets, std::span<const double> weights) const {
    require_inputs(regrets, weights);
    return *std::max_element(regrets.begin(), regrets.end());
}

std::string ExpectedRegretCriterion::name() const {
    return "expected_regret";
}

/* {
  "責務": {
    "ExpectedRegretCriterion::defined_for": "確率の合計が正のときだけ期待後悔を定義できると返す"
  },
  "処理": [
    "確率の合計を求める",
    "合計が正なら true を返す"
  ],
  "引数": {
    "weights": "場合ごとの確率"
  },
  "戻り値": {
    "defined": "確率の合計が正なら true"
  },
  "副作用": [],
  "エラー": [
    "なし"
  ]
} */
bool ExpectedRegretCriterion::defined_for(std::span<const double> weights) const {
    double total_weight = 0.0;
    for (const double weight : weights)
        total_weight += weight;
    return total_weight > 0.0;
}

double ExpectedRegretCriterion::aggregate(std::span<const double> regrets, std::span<const double> weights) const {
    require_inputs(regrets, weights);
    double total_weight = 0.0;
    double weighted = 0.0;
    for (std::size_t i = 0; i < regrets.size(); ++i) {
        total_weight += weights[i];
        weighted += weights[i] * regrets[i];
    }
    // 確率の合計が0では平均を定義できないため拒否する（選択では defined_for で nullopt にして呼ばない）。
    if (total_weight <= 0.0)
        throw std::invalid_argument("total probability must be positive");
    return weighted / total_weight;
}

CvarRegretCriterion::CvarRegretCriterion(const double alpha) : alpha_(alpha) {
    if (!std::isfinite(alpha) || alpha <= 0.0 || alpha > 1.0)
        throw std::invalid_argument("CVaR alpha must be finite and within (0, 1]");
}

std::string CvarRegretCriterion::name() const {
    return "cvar_regret";
}

double CvarRegretCriterion::aggregate(std::span<const double> regrets, std::span<const double> weights) const {
    require_inputs(regrets, weights);
    std::vector<double> sorted(regrets.begin(), regrets.end());
    // 後悔の大きい順に並べ、上側の件数を数える。
    std::sort(sorted.begin(), sorted.end(), std::greater<double>());
    // 件数は alpha × 件数 を切り上げ、少なくとも1件にする。誤差で1件多くならないよう小さく見て切り上げる。
    const auto count =
        static_cast<std::size_t>(std::ceil(alpha_ * static_cast<double>(sorted.size()) - kCountTolerance));
    const std::size_t top = std::max<std::size_t>(count, 1);
    return mean_of(std::span<const double>(sorted.data(), top));
}

RobustRegretCriterion::RobustRegretCriterion(const double lambda) : lambda_(lambda) {
    if (!std::isfinite(lambda) || lambda < 0.0)
        throw std::invalid_argument("robust regret lambda must be finite and not negative");
}

std::string RobustRegretCriterion::name() const {
    return "robust_regret";
}

double RobustRegretCriterion::aggregate(std::span<const double> regrets, std::span<const double> weights) const {
    require_inputs(regrets, weights);
    const double mean = mean_of(regrets);
    double squared = 0.0;
    for (const double value : regrets)
        squared += (value - mean) * (value - mean);
    // ばらつきは母標準偏差とする（場合の列全体を対象にする）。
    const double spread = std::sqrt(squared / static_cast<double>(regrets.size()));
    return mean + lambda_ * spread;
}

std::optional<std::size_t> select_regret(const RegretCriterion& criterion, const RegretMatrix& matrix) {
    if (matrix.scenario_count() == 0)
        return std::nullopt;

    // 場合ごとの後知恵最善と、確率の列を一度だけ求める。
    std::vector<std::optional<double>> best(matrix.scenario_count());
    std::vector<double> weights(matrix.scenario_count());
    for (std::size_t s = 0; s < matrix.scenario_count(); ++s) {
        best[s] = hindsight_best(matrix, s);
        weights[s] = matrix.scenarios()[s].probability;
    }
    // 方式が確率の列で定義できないとき（期待後悔で確率の合計が0など）は、例外にせず選ばない。
    if (!criterion.defined_for(weights))
        return std::nullopt;

    std::optional<std::size_t> chosen;
    double chosen_value = std::numeric_limits<double>::infinity();
    for (std::size_t c = 0; c < matrix.candidate_count(); ++c) {
        std::vector<double> regrets;
        regrets.reserve(matrix.scenario_count());
        bool complete = true;
        for (std::size_t s = 0; s < matrix.scenario_count(); ++s) {
            const auto value = matrix.value(c, s);
            // 欠損は0で補わず、この候補手は選ばない。
            if (!value.has_value() || !best[s].has_value()) {
                complete = false;
                break;
            }
            regrets.push_back(*best[s] - *value);
        }
        if (!complete)
            continue;
        const double aggregated = criterion.aggregate(regrets, weights);
        // 厳密に小さいときだけ更新するので、同点は先の候補が残る。
        if (!chosen.has_value() || aggregated < chosen_value) {
            chosen = c;
            chosen_value = aggregated;
        }
    }
    return chosen;
}

AnytimeSelection anytime_minimax_regret(std::span<const std::vector<RegretInterval>> intervals_per_candidate) {
    // 候補手ごとの最大後悔の区間（下限の最大と上限の最大）を求める。場合が無い候補は除く。
    std::vector<std::optional<RegretInterval>> worst(intervals_per_candidate.size());
    for (std::size_t c = 0; c < intervals_per_candidate.size(); ++c) {
        for (const RegretInterval& interval : intervals_per_candidate[c]) {
            require_finite(interval.lower, "regret interval lower bound must be finite");
            require_finite(interval.upper, "regret interval upper bound must be finite");
            if (interval.lower > interval.upper)
                throw std::invalid_argument("regret interval lower bound must not exceed upper bound");
            if (!worst[c].has_value()) {
                worst[c] = interval;
            } else {
                worst[c]->lower = std::max(worst[c]->lower, interval.lower);
                worst[c]->upper = std::max(worst[c]->upper, interval.upper);
            }
        }
    }

    // 他の候補の上限より下限が大きい候補は、Minimax Regret で選ばれ得ないため除く。
    // 上限が全体で最小の候補は除かれないので、残りは空にならない。
    AnytimeSelection selection{std::nullopt, {}, false};
    for (std::size_t c = 0; c < worst.size(); ++c) {
        if (!worst[c].has_value())
            continue;
        bool dominated = false;
        for (std::size_t o = 0; o < worst.size(); ++o) {
            if (o == c || !worst[o].has_value())
                continue;
            if (worst[c]->lower > worst[o]->upper) {
                dominated = true;
                break;
            }
        }
        if (!dominated)
            selection.remaining.push_back(c);
    }

    // 残りの中で上限が最小の候補を、途中で打ち切っても使える最良の既知候補とする（同点は先）。
    for (const std::size_t c : selection.remaining) {
        if (!selection.best.has_value() || worst[c]->upper < worst[*selection.best]->upper)
            selection.best = c;
    }

    // 他の残りの下限が best の上限以上なら、best は他の候補より悪くないと確定する。
    if (selection.best.has_value()) {
        const RegretInterval& leader = *worst[*selection.best];
        selection.settled = std::all_of(selection.remaining.begin(), selection.remaining.end(), [&](std::size_t c) {
            return c == *selection.best || worst[c]->lower >= leader.upper;
        });
    }
    return selection;
}

double realized_regret(const double hindsight_best_value, const double played_value) {
    require_finite(hindsight_best_value, "hindsight best value must be finite");
    require_finite(played_value, "played value must be finite");
    return hindsight_best_value - played_value;
}

CalibrationSummary calibrate_regret(std::span<const double> predicted, std::span<const double> realized) {
    if (predicted.empty())
        throw std::invalid_argument("calibration input must not be empty");
    if (predicted.size() != realized.size())
        throw std::invalid_argument("predicted and realized counts must match");
    double absolute_error = 0.0;
    for (std::size_t i = 0; i < predicted.size(); ++i) {
        require_finite(predicted[i], "predicted regret must be finite");
        require_finite(realized[i], "realized regret must be finite");
        absolute_error += std::abs(predicted[i] - realized[i]);
    }
    const auto count = static_cast<double>(predicted.size());
    return CalibrationSummary{predicted.size(), mean_of(predicted), mean_of(realized), absolute_error / count};
}

} // namespace kadoka::minimax_regret
