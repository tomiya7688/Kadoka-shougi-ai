#include "kadoka/training/batch_gbt.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::training::BatchGbtConfig;
using kadoka::training::BatchGbtLearner;
using kadoka::training::TrainingExample;

/* {
  "責務": { "require": "条件が偽なら検査失敗として例外を投げる" },
  "引数": { "condition": "検査する条件", "message": "失敗時の説明" },
  "戻り値": { "ok": "条件が真なら何もしない" }
} */
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": { "require_throws": "関数が指定した例外型を投げることを確かめる" },
  "引数": { "function": "検査する処理", "message": "失敗時の説明" },
  "戻り値": { "ok": "指定した例外型を投げれば何もしない" }
} */
template <class Exception, class Function> void require_throws(Function&& function, const std::string& message) {
    try {
        function();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": { "make_config": "検査用の標準的な学習設定を作る" },
  "戻り値": { "config": "特徴量2、木10本、深さ3、学習率0.3の設定" }
} */
BatchGbtConfig make_config() {
    BatchGbtConfig config;
    config.feature_count = 2;
    config.num_trees = 60;
    config.max_depth = 3;
    config.learning_rate = 0.3;
    config.min_leaf_size = 5;
    config.early_stopping_rounds = 0;
    config.config_hash = "batch-gbt-test";
    config.dataset_version = "unit";
    return config;
}

/* {
  "責務": { "make_data": "決定的な乱数で、非線形な目的値を持つ学習データを作る" },
  "引数": { "count": "件数", "seed": "乱数の種" },
  "戻り値": { "data": "特徴量2つと目的値の組" },
  "補足": ["目的値は x0 の一次式に、x1 が0.5を超えたときの段差を加えたもの"]
} */
std::vector<TrainingExample> make_data(std::size_t count, std::uint64_t seed) {
    std::vector<TrainingExample> data;
    std::uint64_t state = seed;
    for (std::size_t i = 0; i < count; ++i) {
        /* 線形合同法で [0, 1) の値を作る。標準ライブラリの分布に依存しない */
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        const double x0 = static_cast<double>(state >> 11) / static_cast<double>(1ULL << 53);
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        const double x1 = static_cast<double>(state >> 11) / static_cast<double>(1ULL << 53);
        TrainingExample example;
        example.features = {x0, x1};
        example.target = 2.0 * x0 + (x1 > 0.5 ? 1.0 : 0.0);
        data.push_back(example);
    }
    return data;
}

/* {
  "責務": { "test_fit_reduces_error": "木を当てはめると学習データの誤差が分散より十分小さくなることを確かめる" },
  "戻り値": { "ok": "検査に通ったことを示す（失敗時は例外）" }
} */
void test_fit_reduces_error() {
    const auto data = make_data(300, 7);
    BatchGbtLearner learner(make_config());
    const auto report = learner.fit(data, {});

    /* 目的値の分散を基準にする */
    double mean = 0.0;
    for (const auto& example : data) {
        mean += example.target;
    }
    mean /= static_cast<double>(data.size());
    double variance = 0.0;
    for (const auto& example : data) {
        variance += (example.target - mean) * (example.target - mean);
    }
    variance /= static_cast<double>(data.size());

    require(report.trees_used == 60, "木を全て残すはずです");
    require(!report.has_validation, "検証データが無いのに has_validation が真です");
    require(report.train_mse < variance * 0.05, "学習データの誤差が十分に下がっていません");
}

/* {
  "責務": { "test_deterministic_and_refit_reset": "同じ設定とデータなら予測が一致し、再fitで以前の木を引き継がないことを確かめる" },
  "戻り値": { "ok": "検査に通ったことを示す（失敗時は例外）" }
} */
void test_deterministic_and_refit_reset() {
    const auto first = make_data(200, 11);
    const auto second = make_data(150, 23);

    BatchGbtLearner a(make_config());
    a.fit(first, {});
    BatchGbtLearner b(make_config());
    b.fit(first, {});
    const std::vector<double> probe = {0.3, 0.8};
    require(a.predict(probe) == b.predict(probe), "同じ設定・同じデータで予測が一致しません");

    /* 別のデータで作り直した結果は、新しく作った学習器と一致するはず */
    a.fit(second, {});
    BatchGbtLearner fresh(make_config());
    fresh.fit(second, {});
    require(a.tree_count() == fresh.tree_count(), "再fitで木の数が新規学習と一致しません");
    require(a.predict(probe) == fresh.predict(probe), "再fitの予測が新規学習と一致しません");
}

/* {
  "責務": { "test_early_stopping_on_noise": "検証データに信号が無い場合、早期停止で木の数が減ることを確かめる" },
  "戻り値": { "ok": "検査に通ったことを示す（失敗時は例外）" }
} */
void test_early_stopping_on_noise() {
    const auto train = make_data(200, 31);
    /* 特徴量と無関係な目的値の検証データ */
    std::vector<TrainingExample> validation = make_data(80, 37);
    for (std::size_t i = 0; i < validation.size(); ++i) {
        validation[i].target = (i % 2 == 0) ? 5.0 : -5.0;
    }

    BatchGbtConfig config = make_config();
    config.num_trees = 200;
    config.early_stopping_rounds = 3;
    BatchGbtLearner learner(config);
    const auto report = learner.fit(train, validation);

    require(report.has_validation, "検証データを使ったのに has_validation が偽です");
    require(report.trees_used < 200, "早期停止で木の数が減っていません");
    require(report.trees_used == learner.tree_count(), "報告の木の数と学習器の木の数が一致しません");

    /* 早期停止を無効にすると全ての木が残る */
    config.early_stopping_rounds = 0;
    BatchGbtLearner all(config);
    require(all.fit(train, validation).trees_used == 200, "早期停止を無効にしたのに木が減りました");
}

/* {
  "責務": { "test_constant_target": "目的値が一定なら分岐を作らず、平均をそのまま返すことを確かめる" },
  "戻り値": { "ok": "検査に通ったことを示す（失敗時は例外）" }
} */
void test_constant_target() {
    std::vector<TrainingExample> data = make_data(50, 41);
    for (auto& example : data) {
        example.target = 4.0;
    }
    BatchGbtLearner learner(make_config());
    const auto report = learner.fit(data, {});
    require(report.train_mse < 1e-18, "定数の目的値の誤差が0になっていません");
    require(learner.predict({0.1, 0.9}) == 4.0, "定数の目的値の予測が平均と一致しません");
}

/* {
  "責務": { "test_invalid_inputs_rejected": "不正な設定・データ・予測の要求を拒否することを確かめる" },
  "戻り値": { "ok": "検査に通ったことを示す（失敗時は例外）" }
} */
void test_invalid_inputs_rejected() {
    BatchGbtConfig config = make_config();
    config.feature_count = 0;
    require_throws<std::invalid_argument>([&] { BatchGbtLearner l(config); }, "特徴量の数0を拒否しません");

    config = make_config();
    config.num_trees = 0;
    require_throws<std::invalid_argument>([&] { BatchGbtLearner l(config); }, "木の数0を拒否しません");

    config = make_config();
    config.learning_rate = 1.5;
    require_throws<std::invalid_argument>([&] { BatchGbtLearner l(config); }, "学習率1超を拒否しません");

    config = make_config();
    config.config_hash.clear();
    require_throws<std::invalid_argument>([&] { BatchGbtLearner l(config); }, "空の識別子を拒否しません");

    BatchGbtLearner learner(make_config());
    require_throws<std::runtime_error>([&] { learner.predict({0.0, 0.0}); }, "fit前の予測を拒否しません");
    require_throws<std::invalid_argument>([&] { learner.fit({}, {}); }, "空の学習データを拒否しません");

    auto data = make_data(10, 43);
    data[3].features = {0.1};
    require_throws<std::invalid_argument>([&] { learner.fit(data, {}); }, "特徴量の数の不一致を拒否しません");

    data = make_data(10, 47);
    data[2].target = std::nan("");
    require_throws<std::invalid_argument>([&] { learner.fit(data, {}); }, "有限でない教師値を拒否しません");

    data = make_data(10, 53);
    learner.fit(data, {});
    require_throws<std::invalid_argument>([&] { learner.predict({0.1}); }, "予測時の特徴量の数の不一致を拒否しません");
}

} /* namespace */

int main() {
    try {
        test_fit_reduces_error();
        test_deterministic_and_refit_reset();
        test_early_stopping_on_noise();
        test_constant_target();
        test_invalid_inputs_rejected();
    } catch (const std::exception& error) {
        std::cerr << "batch_gbt_test failed: " << error.what() << "\n";
        return 1;
    }
    std::cout << "batch_gbt_test passed\n";
    return 0;
}
