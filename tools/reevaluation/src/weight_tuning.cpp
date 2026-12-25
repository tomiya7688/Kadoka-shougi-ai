#include "kadoka/reevaluation/weight_tuning.hpp"

#include <cmath>
#include <stdexcept>

namespace {

/* {
  "責務": "既定の重み（信頼度の補数と不一致を等しく扱う）を表す",
  "処理": ["1: 0.5を返す（reevaluation.hppの既定と揃える）"],
  "引数": {},
  "戻り値": "既定の信頼度の補数の重み",
  "副作用": "なし",
  "エラー": "なし"
} */
constexpr double kDefaultUncertaintyWeight = 0.5;

/* {
  "責務": "観測1件の契約（識別子・根拠・対局数）を検証する",
  "処理": [
    "1: SampleKeyと根拠を検証する",
    "2: league_gamesが1以上か確かめる",
    "3: league_lossesがleague_games以下か確かめる"
  ],
  "引数": {"observation": "検証する観測"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "契約違反があればstd::invalid_argument"
} */
void validate_observation(const kadoka::reevaluation::LeagueReevaluationObservation& observation) {
    kadoka::reevaluation::validate_sample_key(observation.key);
    kadoka::reevaluation::validate_evidence(observation.evidence);
    if (observation.league_games == 0)
        throw std::invalid_argument("league_games must be at least 1");
    if (observation.league_losses > observation.league_games)
        throw std::invalid_argument("league_losses must not exceed league_games");
}

/* {
  "責務": "重み調整の設定が探索できる値であることを検証する",
  "処理": [
    "1: min_observationsが1以上か確かめる",
    "2: grid_stepsが1以上か確かめる",
    "3: min_weightが有限で0以上0.5未満か確かめる"
  ],
  "引数": {"config": "検証する設定"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "範囲外の値があればstd::invalid_argument"
} */
void validate_config(const kadoka::reevaluation::WeightTuningConfig& config) {
    if (config.min_observations == 0)
        throw std::invalid_argument("min_observations must be at least 1");
    if (config.grid_steps == 0)
        throw std::invalid_argument("grid_steps must be at least 1");
    if (!std::isfinite(config.min_weight) || config.min_weight < 0.0 || config.min_weight >= 0.5)
        throw std::invalid_argument("min_weight must be finite, nonnegative and less than 0.5");
}

/* {
  "責務": "信頼度の補数の重みを与えた時の、対局数重み付き二乗誤差を計算する",
  "処理": [
    "1: 不一致の未提供を0として各観測の優先度を重み付き平均で求める",
    "2: 観測された誤り率との差を二乗し、対局数で重み付けして合計する",
    "3: 対局数の合計で割る"
  ],
  "引数": {
    "observations": "検証済みの観測の一覧",
    "uncertainty_weight": "信頼度の補数の重み（0から1）"
  },
  "戻り値": "対局数重み付き平均二乗誤差",
  "副作用": "なし",
  "エラー": "なし"
} */
double weighted_loss(const std::vector<kadoka::reevaluation::LeagueReevaluationObservation>& observations,
                     const double uncertainty_weight) {
    const double disagreement_weight = 1.0 - uncertainty_weight;
    double squared_sum = 0.0;
    double games_total = 0.0;
    for (const auto& observation : observations) {
        const double disagreement = observation.evidence.engine_disagreement.value_or(0.0);
        const double priority =
            uncertainty_weight * observation.evidence.uncertainty + disagreement_weight * disagreement;
        const double observed =
            static_cast<double>(observation.league_losses) / static_cast<double>(observation.league_games);
        const double games = static_cast<double>(observation.league_games);
        squared_sum += games * (priority - observed) * (priority - observed);
        games_total += games;
    }
    return squared_sum / games_total;
}

} /* namespace */

namespace kadoka::reevaluation {

/* {
  "責務": "リーグ対局の観測から、優先度の重みを格子探索で調整する",
  "処理": [
    "1: 設定と観測を検証する",
    "2: 観測数が不足なら既定の重み0.5・0.5を返す",
    "3: 既定の重みで対局数重み付き二乗誤差を求める",
    "4: 下限を守る格子上の信頼度の補数の重みを順に評価し、誤差が厳密に小さいものを採る",
    "5: 結果と誤差の前後を返す"
  ],
  "引数": {
    "observations": "リーグ対局の観測の一覧",
    "config": "標本数・探索の細かさ・下限"
  },
  "戻り値": "調整後の重みと結果の要約",
  "副作用": "なし",
  "エラー": "観測や設定が契約を満たさない時はstd::invalid_argument"
} */
WeightTuningResult tune_priority_weights(const std::vector<LeagueReevaluationObservation>& observations,
                                         const WeightTuningConfig& config) {
    validate_config(config);
    for (const auto& observation : observations)
        validate_observation(observation);

    WeightTuningResult result;
    result.used_observations = observations.size();
    result.uncertainty_weight = kDefaultUncertaintyWeight;
    result.disagreement_weight = 1.0 - kDefaultUncertaintyWeight;
    result.loss_before = observations.empty() ? 0.0 : weighted_loss(observations, kDefaultUncertaintyWeight);
    result.loss_after = result.loss_before;

    if (observations.size() < config.min_observations) {
        result.used_observations = 0;
        return result;
    }

    const double span = 1.0 - 2.0 * config.min_weight;
    double best_weight = kDefaultUncertaintyWeight;
    double best_loss = result.loss_before;
    for (std::size_t step = 0; step <= config.grid_steps; ++step) {
        const double candidate =
            config.min_weight + span * static_cast<double>(step) / static_cast<double>(config.grid_steps);
        const double loss = weighted_loss(observations, candidate);
        if (loss < best_loss) {
            best_loss = loss;
            best_weight = candidate;
        }
    }

    result.uncertainty_weight = best_weight;
    result.disagreement_weight = 1.0 - best_weight;
    result.loss_after = best_loss;
    result.adjusted = best_weight != kDefaultUncertaintyWeight;
    return result;
}

} /* namespace kadoka::reevaluation */
