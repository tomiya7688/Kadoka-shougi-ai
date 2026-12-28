#include "kadoka/training/training_template_search.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <utility>

namespace kadoka::shogi::training {

namespace {

// 評価回数の下限と上限。上限は1000件とし、探索の時間を抑える。
constexpr std::size_t kMinTrials = 1;
constexpr std::size_t kMaxTrials = 1000;

// 対数の一様分布へ切り替える最大値と最小値の比。100倍は2桁以上の範囲を表す。
constexpr double kLogScaleMinRatio = 100.0;

// 学習率の項目名。参照テンプレートと同じ名前で、学習率の調整はこの項目を対象にする。
constexpr char kLearningRateName[] = "learning_rate";

// 学習率の局所探索で、幅が範囲の何倍より小さくなったら終える比率。
constexpr double kMinLearningRateStepRatio = 1e-9;

/*
{
  "責務": {
    "unit_uniform": "0以上1未満の一様な実数を乱数から作る"
  },
  "処理": [
    "mt19937_64の64ビット出力の上位53ビットを取り、2の53乗で割る"
  ],
  "引数": {
    "rng": "乱数の状態。1回の呼び出しで1つ進む"
  },
  "戻り値": {
    "double": "0以上1未満の値"
  },
  "副作用": {
    "rng": "状態を1つ進める"
  },
  "エラー": {}
}
*/
double unit_uniform(std::mt19937_64& rng) {
    // 標準ライブラリの分布は実装によって値が異なるため、出力から直接作って再現性を保つ
    return static_cast<double>(rng() >> 11) * (1.0 / 9007199254740992.0);
}

/*
{
  "責務": {
    "sample_value": "1つのハイパーパラメータの範囲から候補の値を1つ選ぶ"
  },
  "処理": [
    "対数の一様分布なら対数の空間で、そうでなければ通常の空間で一様に写す",
    "範囲の外へ出た値は範囲内へ丸める",
    "整数の項目は四捨五入して範囲内へ丸める"
  ],
  "引数": {
    "range": "ハイパーパラメータの範囲",
    "rng": "乱数の状態"
  },
  "戻り値": {
    "double": "範囲内の候補の値"
  },
  "副作用": {
    "rng": "状態を1つ進める"
  },
  "エラー": {}
}
*/
double sample_value(const HyperparameterRange& range, std::mt19937_64& rng) {
    const double u = unit_uniform(rng);
    double value = 0.0;
    if (uses_log_scale(range)) {
        const double low = std::log(range.minimum);
        const double high = std::log(range.maximum);
        value = std::exp(low + u * (high - low));
    } else {
        value = range.minimum + u * (range.maximum - range.minimum);
    }
    value = std::clamp(value, range.minimum, range.maximum);
    if (range.integer) {
        value = std::clamp(std::round(value), range.minimum, range.maximum);
    }
    return value;
}

/*
{
  "責務": {
    "default_values": "テンプレートの既定値を、パラメータ名の対応として作る"
  },
  "処理": [
    "各範囲の既定値を名前と組にする"
  ],
  "引数": {
    "tmpl": "既定値を取り出すテンプレート"
  },
  "戻り値": {
    "map<string, double>": "パラメータ名から既定値への対応"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::map<std::string, double> default_values(const TrainingTemplate& tmpl) {
    std::map<std::string, double> values;
    for (const HyperparameterRange& range : tmpl.hyperparameters)
        values[range.name] = range.default_value;
    return values;
}

/*
{
  "責務": {
    "sample_candidate": "全パラメータの範囲から1組の候補を乱数で作る"
  },
  "処理": [
    "テンプレートの範囲の並び順に、各パラメータの値を選ぶ"
  ],
  "引数": {
    "tmpl": "候補を作るテンプレート",
    "rng": "乱数の状態"
  },
  "戻り値": {
    "map<string, double>": "パラメータ名から候補の値への対応"
  },
  "副作用": {
    "rng": "パラメータの数だけ状態を進める"
  },
  "エラー": {}
}
*/
std::map<std::string, double> sample_candidate(const TrainingTemplate& tmpl, std::mt19937_64& rng) {
    std::map<std::string, double> values;
    for (const HyperparameterRange& range : tmpl.hyperparameters)
        values[range.name] = sample_value(range, rng);
    return values;
}

/*
{
  "責務": {
    "validate_search_config": "探索の評価回数と評価関数を確認する"
  },
  "処理": [
    "評価関数が空でないかを確認する",
    "評価回数が1以上1000以下かを確認する"
  ],
  "引数": {
    "config": "確認する探索設定",
    "evaluate": "確認する評価関数"
  },
  "戻り値": {
    "void": "問題がなければ何も返さない"
  },
  "副作用": {},
  "エラー": {
    "TrainingTemplateRegistryError": "評価関数が空（InvalidField）、評価回数が範囲外（OutOfRange）のとき"
  }
}
*/
void validate_search_config(const TemplateSearchConfig& config, const TemplateScoreFunction& evaluate) {
    if (!evaluate)
        throw TrainingTemplateRegistryError(TemplateRegistryErrorCode::InvalidField, "evaluate", "評価関数が空です");
    if (config.trials < kMinTrials || config.trials > kMaxTrials)
        throw TrainingTemplateRegistryError(TemplateRegistryErrorCode::OutOfRange, "trials",
                                            "評価回数は1以上1000以下である必要があります");
}

} // namespace

/*
{
  "責務": {
    "uses_log_scale": "パラメータの範囲を対数の一様分布で候補にするかを判定する"
  },
  "処理": [
    "最小値が正で、最大値が最小値の100倍以上なら対数の一様分布を使うと判定する"
  ],
  "引数": {
    "range": "判定するハイパーパラメータの範囲"
  },
  "戻り値": {
    "bool": "対数の一様分布を使うならtrue"
  },
  "副作用": {},
  "エラー": {}
}
*/
bool uses_log_scale(const HyperparameterRange& range) {
    return range.minimum > 0.0 && range.maximum >= range.minimum * kLogScaleMinRatio;
}

/*
{
  "責務": {
    "search_template_hyperparameters": "テンプレートの探索範囲の中から、評価関数の評価値が最大になる候補を乱数で探す"
  },
  "処理": [
    "テンプレートを検証し、評価関数と評価回数を確認する",
    "1件目は既定値を評価する",
    "2件目以降は乱数で候補を作って評価する",
    "各評価値が有限かを確認し、最大の評価値の候補を選ぶ（同点は先の候補）"
  ],
  "引数": {
    "tmpl": "探索するテンプレート",
    "config": "乱数種と評価回数",
    "evaluate": "評価関数"
  },
  "戻り値": {
    "TemplateSearchResult": "全候補の記録と最良の候補の位置"
  },
  "副作用": {
    "evaluate": "評価関数を候補の数だけ呼ぶ"
  },
  "エラー": {
    "TrainingTemplateRegistryError": "テンプレートが無効、評価関数が空、評価回数が範囲外、評価値が有限でないとき"
  }
}
*/
TemplateSearchResult search_template_hyperparameters(const TrainingTemplate& tmpl, const TemplateSearchConfig& config,
                                                     const TemplateScoreFunction& evaluate) {
    require_valid_training_template(tmpl);
    validate_search_config(config, evaluate);

    std::mt19937_64 rng(config.seed);
    TemplateSearchResult result;
    result.trials.reserve(config.trials);

    for (std::size_t index = 0; index < config.trials; ++index) {
        TemplateSearchTrial trial;
        trial.values = index == 0 ? default_values(tmpl) : sample_candidate(tmpl, rng);
        trial.score = evaluate(trial.values);
        if (!std::isfinite(trial.score))
            throw TrainingTemplateRegistryError(TemplateRegistryErrorCode::OutOfRange, "score",
                                                "評価値は有限の数である必要があります");
        result.trials.push_back(std::move(trial));
        // 厳密な大小で比べるため、同点なら先に評価した候補が残る（既定値を優先する）
        if (result.trials[index].score > result.trials[result.best_index].score)
            result.best_index = index;
    }
    return result;
}

/*
{
  "責務": {
    "tune_learning_rate_by_validation_loss": "テンプレートの learning_rate の範囲で、検証損失が最小になる学習率を決定的に探す"
  },
  "処理": [
    "テンプレートを検証し、損失関数・評価回数・learning_rate の範囲（最小値が正）を確認する",
    "既定値を評価して開始点にする。探索は対数の空間で行う",
    "最良の点の両側へ幅の分だけ動かして評価する。改善があれば最良へ移り、なければ幅を半分にする",
    "評価回数を使い切るか、幅が範囲の1e-9倍より小さくなった時点で終わる",
    "評価したすべての候補から最小の損失の候補を選ぶ（同点は先の候補）"
  ],
  "引数": {
    "tmpl": "learning_rate の範囲と既定値を持つテンプレート",
    "config": "評価回数",
    "validation_loss": "学習率から検証損失を返す関数"
  },
  "戻り値": {
    "LearningRateTuneResult": "評価した全記録と最良の位置"
  },
  "副作用": {
    "validation_loss": "損失関数を評価回数だけ呼ぶ"
  },
  "エラー": {
    "TrainingTemplateRegistryError": "テンプレートが無効、損失関数が空、learning_rate が無い、評価回数が範囲外、最小値が正でない、損失が有限でないとき"
  },
  "補足": [
    "乱数を使わないため、同じテンプレートと損失関数なら同じ結果になる",
    "局所探索のため、損失が複数の谷を持つ時は局所的な最小を返すことがある"
  ]
}
*/
LearningRateTuneResult tune_learning_rate_by_validation_loss(const TrainingTemplate& tmpl,
                                                             const LearningRateTuneConfig& config,
                                                             const ValidationLossFunction& validation_loss) {
    require_valid_training_template(tmpl);
    if (!validation_loss)
        throw TrainingTemplateRegistryError(TemplateRegistryErrorCode::InvalidField, "validation_loss",
                                            "検証損失の関数が空です");
    if (config.trials < kMinTrials || config.trials > kMaxTrials)
        throw TrainingTemplateRegistryError(TemplateRegistryErrorCode::OutOfRange, "trials",
                                            "評価回数は1以上1000以下である必要があります");

    const auto found = std::find_if(tmpl.hyperparameters.begin(), tmpl.hyperparameters.end(),
                                    [](const HyperparameterRange& range) { return range.name == kLearningRateName; });
    if (found == tmpl.hyperparameters.end())
        throw TrainingTemplateRegistryError(TemplateRegistryErrorCode::InvalidField, "hyperparameters",
                                            "learning_rate の範囲がありません");
    const HyperparameterRange& range = *found;
    if (!(range.minimum > 0.0))
        throw TrainingTemplateRegistryError(TemplateRegistryErrorCode::OutOfRange, "hyperparameters.minimum",
                                            "学習率の最小値は正である必要があります");

    // 対数の空間で探す。範囲の外へ出た点は範囲の端へ丸める
    const double low = std::log(range.minimum);
    const double high = std::log(range.maximum);
    const double span = high - low;

    LearningRateTuneResult result;
    result.trials.reserve(config.trials);

    // 候補を評価して記録する。損失が有限でなければ失敗する
    const auto evaluate_rate = [&](double rate) {
        LearningRateTrial trial;
        trial.learning_rate = rate;
        trial.validation_loss = validation_loss(rate);
        if (!std::isfinite(trial.validation_loss))
            throw TrainingTemplateRegistryError(TemplateRegistryErrorCode::OutOfRange, "validation_loss",
                                                "検証損失は有限の数である必要があります");
        result.trials.push_back(trial);
        // 厳密な大小で比べるため、同点なら先に評価した候補が残る（既定値を優先する）
        if (result.trials.back().validation_loss < result.trials[result.best_index].validation_loss)
            result.best_index = result.trials.size() - 1;
        return trial.validation_loss;
    };

    // 1件目は既定値。以降は既定値の位置から局所探索する
    // 既定値は対数へ写さず、そのまま評価する（対数と指数の往復で値がずれないため）
    const double start_rate = std::clamp(range.default_value, range.minimum, range.maximum);
    double current = std::log(start_rate);
    double current_loss = evaluate_rate(start_rate);
    double step = span / 4.0;
    const double min_step = span * kMinLearningRateStepRatio;

    while (result.trials.size() < config.trials && step > min_step) {
        bool improved = false;
        double best_point = current;
        double best_point_loss = current_loss;
        for (const double direction : {1.0, -1.0}) {
            if (result.trials.size() >= config.trials)
                break;
            const double point = std::clamp(current + direction * step, low, high);
            if (point == current)
                continue; // 範囲の端で動かない点は評価しない
            const double loss = evaluate_rate(std::clamp(std::exp(point), range.minimum, range.maximum));
            if (loss < best_point_loss) {
                best_point = point;
                best_point_loss = loss;
                improved = true;
            }
        }
        if (improved) {
            current = best_point;
            current_loss = best_point_loss;
        } else {
            step /= 2.0;
        }
    }
    return result;
}

} // namespace kadoka::shogi::training
