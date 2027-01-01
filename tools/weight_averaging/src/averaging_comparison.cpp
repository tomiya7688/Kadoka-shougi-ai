#include "kadoka/training/averaging_comparison.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::training {

namespace {

/* {
  "責務": "設定されている値が有限であることを確かめる。未設定の値は検査しない",
  "引数": {
    "value": "検査する任意の値",
    "name": "エラー文に使う指標名"
  },
  "戻り値": [],
  "エラー": "設定済みの値が非有限なら invalid_argument"
} */
void require_finite_if_set(const std::optional<double>& value, const char* name) {
    if (value && !std::isfinite(*value))
        throw std::invalid_argument(std::string("averaging comparison: ") + name + " must be finite");
}

/* {
  "責務": "候補の設定済みの値がすべて有限であることを検査する",
  "引数": {
    "candidate": "検査する候補の評価値"
  },
  "戻り値": [],
  "エラー": "設定済みの値が非有限なら invalid_argument"
} */
void validate(const CandidateMetrics& candidate) {
    require_finite_if_set(candidate.validation_loss, "validation_loss");
    require_finite_if_set(candidate.league_rating, "league_rating");
    require_finite_if_set(candidate.old_generation_regression, "old_generation_regression");
    require_finite_if_set(candidate.policy_entropy, "policy_entropy");
    require_finite_if_set(candidate.calibration_error, "calibration_error");
}

/* {
  "責務": "比較指標に対応する候補の値を取り出す",
  "引数": {
    "candidate": "候補の評価値",
    "metric": "取り出す指標"
  },
  "戻り値": "設定されていれば値、未設定なら std::nullopt"
} */
std::optional<double> value_of(const CandidateMetrics& candidate, ComparedMetric metric) {
    switch (metric) {
    case ComparedMetric::validation_loss:
        return candidate.validation_loss;
    case ComparedMetric::league_rating:
        return candidate.league_rating;
    case ComparedMetric::old_generation_regression:
        return candidate.old_generation_regression;
    case ComparedMetric::calibration_error:
        return candidate.calibration_error;
    }
    throw std::invalid_argument("averaging comparison: unknown metric");
}

/* {
  "責務": "指標の向きを返す。損失・回帰量・校正誤差は低いほど良く、league rating は高いほど良い",
  "引数": {
    "metric": "判定する指標"
  },
  "戻り値": "低いほど良ければ true、高いほど良ければ false"
} */
bool lower_is_better(ComparedMetric metric) {
    return metric != ComparedMetric::league_rating;
}

} /* namespace */

/* {
  "責務": "候補の評価値のうち未設定の指標名を一覧にする",
  "処理": [
    "1: 設定済みの値が有限であることを検査する",
    "2: 5指標を順に見て、未設定の名前を追加する"
  ],
  "引数": {
    "candidate": "検査する候補の評価値"
  },
  "戻り値": "未設定の指標名の一覧。すべて設定済みなら空",
  "副作用": "なし（I/Oを行わない）",
  "エラー": "設定済みの値が非有限なら invalid_argument"
} */
std::vector<std::string> missing_metrics(const CandidateMetrics& candidate) {
    validate(candidate);
    std::vector<std::string> missing;
    if (!candidate.validation_loss)
        missing.emplace_back("validation_loss");
    if (!candidate.league_rating)
        missing.emplace_back("league_rating");
    if (!candidate.old_generation_regression)
        missing.emplace_back("old_generation_regression");
    if (!candidate.policy_entropy)
        missing.emplace_back("policy_entropy");
    if (!candidate.calibration_error)
        missing.emplace_back("calibration_error");
    return missing;
}

/* {
  "責務": "指定した指標で最も良い候補の種類を返す",
  "処理": [
    "1: 全候補の値を検査し、候補の種類の重複を拒否する",
    "2: 指標を設定済みの候補だけを対象に、向きに従って最良値と同値の有無を追う",
    "3: 同値の候補が最良値に並んだままなら同順位として std::nullopt を返す"
  ],
  "引数": {
    "candidates": "比較する候補の一覧",
    "metric": "判定する指標"
  },
  "戻り値": "最良の候補の種類。対象がない・同順位なら std::nullopt",
  "副作用": "なし（I/Oを行わない）",
  "エラー": "値が非有限、または候補の種類が重複していれば invalid_argument"
} */
std::optional<CandidateKind> best_candidate(const std::vector<CandidateMetrics>& candidates, ComparedMetric metric) {
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        validate(candidates[i]);
        for (std::size_t j = 0; j < i; ++j) {
            if (candidates[j].kind == candidates[i].kind)
                throw std::invalid_argument("averaging comparison: candidate kinds must be unique");
        }
    }

    std::optional<std::size_t> best_index;
    double best_value = 0.0;
    bool tied = false;
    const bool lower = lower_is_better(metric);
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const std::optional<double> value = value_of(candidates[i], metric);
        if (!value)
            continue;
        if (!best_index) {
            best_index = i;
            best_value = *value;
            tied = false;
            continue;
        }
        const bool better = lower ? (*value < best_value) : (*value > best_value);
        if (better) {
            best_index = i;
            best_value = *value;
            tied = false;
        } else if (*value == best_value) {
            tied = true;
        }
    }

    if (!best_index || tied)
        return std::nullopt;
    return candidates[*best_index].kind;
}

} /* namespace kadoka::training */
