#include "kadoka/training/training_template_search.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi::training;

namespace {

// 実行したcheckの件数と失敗件数。最後に表示して終了コードへ反映する。
int g_checks = 0;
int g_failures = 0;

/*
{
  "責務": {
    "check": "1件の条件を検証し、失敗時は項目名を標準エラーへ出す"
  },
  "処理": [
    "検証件数を増やす",
    "条件が偽なら失敗件数を増やして名前を出す"
  ],
  "引数": {
    "condition": "成功条件",
    "label": "検証の名前"
  },
  "戻り値": {
    "void": "なし"
  },
  "副作用": {
    "g_checks": "件数を増やす",
    "g_failures": "条件が偽の時に増やす"
  },
  "エラー": {}
}
*/
void check(bool condition, const char* label) {
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::cerr << "FAILED: " << label << "\n";
    }
}

/*
{
  "責務": {
    "reference": "参照テンプレートを識別子で1件取り出す"
  },
  "処理": [
    "reference_training_templatesから識別子が一致するものを返す"
  ],
  "引数": {
    "id": "テンプレート識別子"
  },
  "戻り値": {
    "TrainingTemplate": "参照テンプレートのコピー"
  },
  "副作用": {},
  "エラー": {
    "std::runtime_error": "識別子が無い時"
  }
}
*/
TrainingTemplate reference(const std::string& id) {
    for (TrainingTemplate& tmpl : reference_training_templates()) {
        if (tmpl.template_id == id)
            return tmpl;
    }
    throw std::runtime_error("参照テンプレートが無い: " + id);
}

/*
{
  "責務": {
    "error_code_of": "関数が送出した構造化例外の種別を返す"
  },
  "処理": [
    "関数を実行し、TrainingTemplateRegistryErrorを捕まえて種別を返す",
    "例外が無ければ空を返す"
  ],
  "引数": {
    "function": "実行する処理"
  },
  "戻り値": {
    "optional<TemplateRegistryErrorCode>": "送出された種別。無ければ空"
  },
  "副作用": {},
  "エラー": {}
}
*/
template <class Function> std::optional<TemplateRegistryErrorCode> error_code_of(Function&& function) {
    try {
        function();
    } catch (const TrainingTemplateRegistryError& error) {
        return error.code();
    }
    return std::nullopt;
}

/*
{
  "責務": {
    "same_trials": "2つの探索結果が候補の値・評価値・最良の位置まで一致するかを判定する"
  },
  "処理": [
    "候補数と最良の位置を比べる",
    "各候補の値と評価値を比べる"
  ],
  "引数": {
    "a": "比べる結果",
    "b": "比べる結果"
  },
  "戻り値": {
    "bool": "すべて一致したらtrue"
  },
  "副作用": {},
  "エラー": {}
}
*/
bool same_trials(const TemplateSearchResult& a, const TemplateSearchResult& b) {
    if (a.best_index != b.best_index || a.trials.size() != b.trials.size())
        return false;
    for (std::size_t i = 0; i < a.trials.size(); ++i) {
        if (a.trials[i].score != b.trials[i].score || a.trials[i].values != b.trials[i].values)
            return false;
    }
    return true;
}

/*
{
  "責務": {
    "lr_score": "学習率が3e-3の時に最大となる、対数空間の二次関数の評価値を返す"
  },
  "処理": [
    "学習率の対数と log10(3e-3) の差を二乗し、負号を付ける"
  ],
  "引数": {
    "values": "パラメータ名から値への対応。learning_rate を含むこと"
  },
  "戻り値": {
    "double": "評価値（0が最大）"
  },
  "副作用": {},
  "エラー": {}
}
*/
double lr_score(const std::map<std::string, double>& values) {
    const double d = std::log10(values.at("learning_rate")) - std::log10(3e-3);
    return -d * d;
}

/*
{
  "責務": {
    "run_search": "探索を行い、結果を使わずに捨てる（例外の確認だけに使う）"
  },
  "処理": [
    "search_template_hyperparameters を呼び、戻り値を捨てる"
  ],
  "引数": {
    "tmpl": "探索するテンプレート",
    "config": "乱数種と評価回数",
    "evaluate": "評価関数"
  },
  "戻り値": {
    "void": "なし"
  },
  "副作用": {
    "evaluate": "評価関数を候補の数だけ呼ぶ"
  },
  "エラー": {
    "TrainingTemplateRegistryError": "探索が失敗した時"
  }
}
*/
void run_search(const TrainingTemplate& tmpl, const TemplateSearchConfig& config,
                const TemplateScoreFunction& evaluate) {
    static_cast<void>(search_template_hyperparameters(tmpl, config, evaluate));
}

/*
{
  "責務": {
    "test_bounds_and_default_first": "候補が範囲内に収まり、1件目が既定値であり、評価回数が一致することを確認する"
  },
  "処理": [
    "教師あり参照テンプレートで200件探索する",
    "1件目が既定値であることを確認する",
    "全候補が範囲内で、整数の項目が整数であることを確認する",
    "評価関数の呼び出し回数が評価回数と一致することを確認する"
  ],
  "副作用": {
    "g_checks": "検査件数を増やす"
  }
}
*/
void test_bounds_and_default_first() {
    const TrainingTemplate tmpl = reference("supervised_policy");
    std::size_t calls = 0;
    const TemplateSearchResult result = search_template_hyperparameters(
        tmpl, TemplateSearchConfig{7, 200}, [&calls](const std::map<std::string, double>& values) {
            ++calls;
            return lr_score(values);
        });

    check(result.trials.size() == 200U, "探索は指定の評価回数だけ候補を記録する");
    check(calls == 200U, "評価関数は候補の数だけ呼ばれる");

    bool default_first = true;
    for (const HyperparameterRange& range : tmpl.hyperparameters) {
        default_first = default_first && result.trials[0].values.at(range.name) == range.default_value;
    }
    check(default_first, "1件目の候補は既定値である");

    bool all_inside = true;
    bool integers_whole = true;
    bool names_match = true;
    for (const TemplateSearchTrial& trial : result.trials) {
        names_match = names_match && trial.values.size() == tmpl.hyperparameters.size();
        for (const HyperparameterRange& range : tmpl.hyperparameters) {
            const double value = trial.values.at(range.name);
            all_inside = all_inside && value >= range.minimum && value <= range.maximum;
            if (range.integer)
                integers_whole = integers_whole && value == std::round(value);
        }
    }
    check(names_match, "候補の項目名は範囲の名前と一致する");
    check(all_inside, "全候補の値は範囲の中にある");
    check(integers_whole, "整数の項目は整数である");
}

/*
{
  "責務": {
    "test_log_scale_covers_decades": "学習率は桁ごとに候補が出ることを確認する"
  },
  "処理": [
    "対数の一様分布の判定を確認する",
    "1000件の探索で学習率の最小と最大を集め、1e-4未満と1e-2超の両方が出ることを確認する"
  ],
  "副作用": {
    "g_checks": "検査件数を増やす"
  }
}
*/
void test_log_scale_covers_decades() {
    const TrainingTemplate tmpl = reference("supervised_policy");
    check(uses_log_scale(tmpl.hyperparameters[0]), "学習率（1e-5〜1e-1）は対数の一様分布を使う");
    check(uses_log_scale(tmpl.hyperparameters[1]), "バッチ（16〜4096）は対数の一様分布を使う");
    check(!uses_log_scale(tmpl.hyperparameters[3]), "重み減衰（0〜1e-2）は最小が0のため通常の一様分布を使う");

    const TemplateSearchResult result =
        search_template_hyperparameters(tmpl, TemplateSearchConfig{11, 1000}, [](const std::map<std::string, double>&) {
            // 候補の分布だけを見るため、評価値は一定にする
            return 0.0;
        });
    double low = std::numeric_limits<double>::infinity();
    double high = 0.0;
    for (std::size_t i = 1; i < result.trials.size(); ++i) {
        const double rate = result.trials[i].values.at("learning_rate");
        low = std::min(low, rate);
        high = std::max(high, rate);
    }
    check(low < 1e-4, "対数の一様分布なら1e-4未満の学習率も出る");
    check(high > 1e-2, "対数の一様分布なら1e-2を超える学習率も出る");
}

/*
{
  "責務": {
    "test_reproducible": "同じ種なら同じ結果になり、違う種なら候補が変わることを確認する"
  },
  "処理": [
    "Policy-Value参照テンプレートを種42で2回探索し、結果が一致することを確認する",
    "種1と種2で探索し、候補が変わることを確認する"
  ],
  "副作用": {
    "g_checks": "検査件数を増やす"
  }
}
*/
void test_reproducible() {
    const TrainingTemplate tmpl = reference("policy_value_baseline");
    const TemplateSearchResult first =
        search_template_hyperparameters(tmpl, TemplateSearchConfig{42, 100},
                                        [](const std::map<std::string, double>& values) { return lr_score(values); });
    const TemplateSearchResult second =
        search_template_hyperparameters(tmpl, TemplateSearchConfig{42, 100},
                                        [](const std::map<std::string, double>& values) { return lr_score(values); });
    check(same_trials(first, second), "同じ種と同じ範囲なら全候補と最良の位置が一致する");

    const TemplateSearchResult seed_one =
        search_template_hyperparameters(tmpl, TemplateSearchConfig{1, 50},
                                        [](const std::map<std::string, double>& values) { return lr_score(values); });
    const TemplateSearchResult seed_two =
        search_template_hyperparameters(tmpl, TemplateSearchConfig{2, 50},
                                        [](const std::map<std::string, double>& values) { return lr_score(values); });
    check(!same_trials(seed_one, seed_two), "違う種なら候補の並びが変わる");
    check(seed_one.trials[1].values != seed_two.trials[1].values, "違う種なら2件目の候補が変わる");
}

/*
{
  "責務": {
    "test_best_is_maximum": "最良の候補が評価値の最大であり、既定値より悪くならないことを確認する"
  },
  "処理": [
    "Policy-Value参照テンプレートを種5で100件探索する",
    "最良の位置の評価値が全候補の最大と一致することを確認する",
    "最良の評価値が既定値の評価値以上であることを確認する"
  ],
  "副作用": {
    "g_checks": "検査件数を増やす"
  }
}
*/
void test_best_is_maximum() {
    const TrainingTemplate tmpl = reference("policy_value_baseline");
    const TemplateSearchResult result =
        search_template_hyperparameters(tmpl, TemplateSearchConfig{5, 100},
                                        [](const std::map<std::string, double>& values) { return lr_score(values); });

    double maximum = -std::numeric_limits<double>::infinity();
    for (const TemplateSearchTrial& trial : result.trials)
        maximum = std::max(maximum, trial.score);
    const TemplateSearchTrial& best = result.trials.at(result.best_index);
    check(best.score == maximum, "最良の位置の評価値は全候補の最大と一致する");
    check(best.score >= result.trials[0].score, "最良の評価値は既定値の評価値以上である");
    check(result.best_index < result.trials.size(), "最良の位置は候補の範囲内である");
}

/*
{
  "責務": {
    "test_finds_near_optimum": "探索が評価値の最大付近の学習率を見つけることを確認する"
  },
  "処理": [
    "教師あり参照テンプレートを種3で300件探索する",
    "最良の学習率が3e-3から0.1桁以内にあることを確認する"
  ],
  "副作用": {
    "g_checks": "検査件数を増やす"
  }
}
*/
void test_finds_near_optimum() {
    const TrainingTemplate tmpl = reference("supervised_policy");
    const TemplateSearchResult result =
        search_template_hyperparameters(tmpl, TemplateSearchConfig{3, 300},
                                        [](const std::map<std::string, double>& values) { return lr_score(values); });
    const double best_rate = result.trials.at(result.best_index).values.at("learning_rate");
    std::cout << "最良の学習率（種3、300件）: " << best_rate << "\n";
    check(std::abs(std::log10(best_rate) - std::log10(3e-3)) < 0.1, "最良の学習率は3e-3から0.1桁以内にある");
}

/*
{
  "責務": {
    "test_rejects_invalid_inputs": "評価回数・評価関数・評価値・テンプレートの不正を拒否することを確認する"
  },
  "処理": [
    "評価回数の0と1001を拒否し、1000は受け付けることを確認する",
    "評価関数が空の時を拒否することを確認する",
    "評価値がNaNと無限大の時を拒否することを確認する",
    "範囲外の既定値を持つテンプレートを拒否することを確認する"
  ],
  "副作用": {
    "g_checks": "検査件数を増やす"
  }
}
*/
void test_rejects_invalid_inputs() {
    const TrainingTemplate tmpl = reference("supervised_policy");
    const auto score = [](const std::map<std::string, double>& values) { return lr_score(values); };

    check(error_code_of([&] { run_search(tmpl, TemplateSearchConfig{1, 0}, score); }) ==
              TemplateRegistryErrorCode::OutOfRange,
          "評価回数0は範囲外として拒否する");
    check(error_code_of([&] { run_search(tmpl, TemplateSearchConfig{1, 1001}, score); }) ==
              TemplateRegistryErrorCode::OutOfRange,
          "評価回数1001は範囲外として拒否する");
    check(!error_code_of([&] { run_search(tmpl, TemplateSearchConfig{1, 1000}, score); }), "評価回数1000は受け付ける");
    check(error_code_of([&] { run_search(tmpl, TemplateSearchConfig{1, 5}, TemplateScoreFunction{}); }) ==
              TemplateRegistryErrorCode::InvalidField,
          "評価関数が空なら拒否する");

    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    check(error_code_of([&] {
              run_search(tmpl, TemplateSearchConfig{1, 5}, [nan](const std::map<std::string, double>&) { return nan; });
          }) == TemplateRegistryErrorCode::OutOfRange,
          "評価値がNaNなら拒否する");
    check(error_code_of([&] {
              run_search(tmpl, TemplateSearchConfig{1, 5}, [inf](const std::map<std::string, double>&) { return inf; });
          }) == TemplateRegistryErrorCode::OutOfRange,
          "評価値が無限大なら拒否する");

    TrainingTemplate broken = tmpl;
    broken.hyperparameters[0].default_value = 1e9;
    check(error_code_of([&] { run_search(broken, TemplateSearchConfig{1, 5}, score); }) ==
              TemplateRegistryErrorCode::OutOfRange,
          "既定値が範囲外のテンプレートは拒否する");
}

/*
{
  "責務": {
    "test_degenerate_range": "最小と最大が同じ範囲は、全候補が同じ値になることを確認する"
  },
  "処理": [
    "学習率の範囲を1e-3だけにしたテンプレートで探索し、全候補が1e-3になることを確認する"
  ],
  "副作用": {
    "g_checks": "検査件数を増やす"
  }
}
*/
void test_degenerate_range() {
    TrainingTemplate tmpl = reference("td_value_baseline");
    tmpl.hyperparameters[0] = {"learning_rate", 1e-3, 1e-3, 1e-3, false};
    const TemplateSearchResult result = search_template_hyperparameters(
        tmpl, TemplateSearchConfig{9, 30},
        [](const std::map<std::string, double>& values) { return values.at("learning_rate"); });
    bool all_equal = true;
    for (const TemplateSearchTrial& trial : result.trials)
        all_equal = all_equal && trial.values.at("learning_rate") == 1e-3;
    check(all_equal, "最小と最大が同じなら全候補がその値になる");
}

/*
{
  "責務": {
    "validation_loss_of": "学習率の対数の、目標値からのずれの2乗を検証損失とみなす（最小が3e-3）"
  },
  "処理": [
    "学習率の常用対数と3e-3の常用対数の差の2乗を返す"
  ],
  "引数": {
    "learning_rate": "評価する学習率"
  },
  "戻り値": {
    "double": "0以上の損失。3e-3で0"
  },
  "副作用": {},
  "エラー": {}
}
*/
double validation_loss_of(double learning_rate) {
    const double d = std::log10(learning_rate) - std::log10(3e-3);
    return d * d;
}

/*
{
  "責務": {
    "test_learning_rate_finds_minimum": "検証損失の最小点へ既定値から近づき、既定値より悪くならないことを確認する"
  },
  "処理": [
    "教師あり参照テンプレート（既定値1e-3）で、評価回数200の調整を行う",
    "最良の学習率が3e-3の1e-3倍以内に入ることを確認する",
    "最良の損失が既定値の損失以下であることを確認する",
    "1件目が既定値であることと、評価回数を超えないことを確認する"
  ],
  "副作用": {
    "g_checks": "検査件数を増やす"
  }
}
*/
void test_learning_rate_finds_minimum() {
    const TrainingTemplate tmpl = reference("supervised_policy");
    const LearningRateTuneResult result =
        tune_learning_rate_by_validation_loss(tmpl, LearningRateTuneConfig{200}, validation_loss_of);

    const LearningRateTrial& best = result.trials.at(result.best_index);
    check(std::abs(best.learning_rate - 3e-3) / 3e-3 < 1e-3, "最良の学習率は損失の最小点（3e-3）に近い");
    check(result.trials.front().learning_rate == 1e-3, "1件目は既定値の学習率");
    check(best.validation_loss <= result.trials.front().validation_loss, "最良の損失は既定値の損失以下");
    check(result.trials.size() <= 200U, "評価回数を超えて評価しない");
}

/*
{
  "責務": {
    "test_learning_rate_is_deterministic_and_in_range": "同じ入力で同じ結果になり、評価した学習率が範囲内に収まることを確認する"
  },
  "処理": [
    "方策・価値の参照テンプレートで2回調整し、記録が一致することを確認する",
    "評価したすべての学習率が範囲内であることを確認する"
  ],
  "副作用": {
    "g_checks": "検査件数を増やす"
  }
}
*/
void test_learning_rate_is_deterministic_and_in_range() {
    const TrainingTemplate tmpl = reference("policy_value_baseline");
    const LearningRateTuneResult first =
        tune_learning_rate_by_validation_loss(tmpl, LearningRateTuneConfig{40}, validation_loss_of);
    const LearningRateTuneResult second =
        tune_learning_rate_by_validation_loss(tmpl, LearningRateTuneConfig{40}, validation_loss_of);

    bool same = first.trials.size() == second.trials.size() && first.best_index == second.best_index;
    for (std::size_t i = 0; same && i < first.trials.size(); ++i)
        same = first.trials[i].learning_rate == second.trials[i].learning_rate &&
               first.trials[i].validation_loss == second.trials[i].validation_loss;
    check(same, "同じ入力なら評価した順と最良の位置が一致する");

    bool in_range = true;
    for (const LearningRateTrial& trial : first.trials)
        in_range = in_range && trial.learning_rate >= 1e-5 && trial.learning_rate <= 1e-1;
    check(in_range, "評価した学習率はすべて範囲内（1e-5から1e-1）");
}

/*
{
  "責務": {
    "test_learning_rate_rejects_invalid_inputs": "調整の不正な入力を、種別つきの例外で拒否することを確認する"
  },
  "処理": [
    "評価回数0と1001を範囲外として拒否する",
    "損失関数が空なら拒否する",
    "損失がNaNなら拒否する",
    "learning_rate の項目が無いテンプレートは拒否する",
    "最小値が0の範囲は拒否する"
  ],
  "副作用": {
    "g_checks": "検査件数を増やす"
  }
}
*/
void test_learning_rate_rejects_invalid_inputs() {
    const TrainingTemplate tmpl = reference("supervised_policy");
    const auto tune = [&tmpl](std::size_t trials, const ValidationLossFunction& loss) {
        static_cast<void>(tune_learning_rate_by_validation_loss(tmpl, LearningRateTuneConfig{trials}, loss));
    };

    check(error_code_of([&] { tune(0, validation_loss_of); }) == TemplateRegistryErrorCode::OutOfRange,
          "評価回数0は範囲外として拒否する");
    check(error_code_of([&] { tune(1001, validation_loss_of); }) == TemplateRegistryErrorCode::OutOfRange,
          "評価回数1001は範囲外として拒否する");
    check(error_code_of([&] { tune(5, ValidationLossFunction{}); }) == TemplateRegistryErrorCode::InvalidField,
          "損失関数が空なら拒否する");

    const double nan = std::numeric_limits<double>::quiet_NaN();
    check(error_code_of([&] { tune(5, [nan](double) { return nan; }); }) == TemplateRegistryErrorCode::OutOfRange,
          "損失がNaNなら拒否する");

    TrainingTemplate no_rate = tmpl;
    no_rate.hyperparameters[0].name = "lr_renamed";
    check(error_code_of([&] {
              static_cast<void>(
                  tune_learning_rate_by_validation_loss(no_rate, LearningRateTuneConfig{5}, validation_loss_of));
          }) == TemplateRegistryErrorCode::InvalidField,
          "learning_rate の項目が無いテンプレートは拒否する");

    TrainingTemplate zero_min = tmpl;
    zero_min.hyperparameters[0].minimum = 0.0;
    check(error_code_of([&] {
              static_cast<void>(
                  tune_learning_rate_by_validation_loss(zero_min, LearningRateTuneConfig{5}, validation_loss_of));
          }) == TemplateRegistryErrorCode::OutOfRange,
          "学習率の最小値が0の範囲は拒否する");
}

/*
{
  "責務": {
    "test_learning_rate_degenerate_range": "最小と最大が同じ範囲では既定値の1件だけを評価することを確認する"
  },
  "処理": [
    "学習率の範囲を1e-3だけにしたテンプレートで調整し、評価が1件だけで最良がその値であることを確認する"
  ],
  "副作用": {
    "g_checks": "検査件数を増やす"
  }
}
*/
void test_learning_rate_degenerate_range() {
    TrainingTemplate tmpl = reference("td_value_baseline");
    tmpl.hyperparameters[0] = {"learning_rate", 1e-3, 1e-3, 1e-3, false};
    const LearningRateTuneResult result =
        tune_learning_rate_by_validation_loss(tmpl, LearningRateTuneConfig{30}, validation_loss_of);
    check(result.trials.size() == 1U, "範囲が1点なら評価は既定値の1件だけ");
    check(result.trials.at(result.best_index).learning_rate == 1e-3, "最良は範囲の唯一の値");
}

} // namespace

int main() {
    test_bounds_and_default_first();
    test_log_scale_covers_decades();
    test_reproducible();
    test_best_is_maximum();
    test_finds_near_optimum();
    test_rejects_invalid_inputs();
    test_degenerate_range();
    test_learning_rate_finds_minimum();
    test_learning_rate_is_deterministic_and_in_range();
    test_learning_rate_rejects_invalid_inputs();
    test_learning_rate_degenerate_range();

    std::cout << "training_template_search_test: " << (g_checks - g_failures) << "/" << g_checks << " checks passed\n";
    if (g_failures != 0) {
        std::cout << "FAILED\n";
        return 1;
    }
    std::cout << "PASS\n";
    return 0;
}
