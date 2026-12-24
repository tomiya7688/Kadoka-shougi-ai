#include "kadoka/training/checkpoint_store.hpp"
#include "kadoka/training/reference_trainer.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::training::CheckpointCompatibility;
using kadoka::training::LinearSgdTrainer;
using kadoka::training::ReferenceTrainerConfig;
using kadoka::training::TrainingExample;

// {
//   責務: [require: 条件が偽なら検査失敗として例外を投げる],
//   引数: [condition: 検査する条件], [message: 失敗時の説明]
//   戻り値: []
// }
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [require_throws: 関数が指定した例外型を投げることを確かめる],
//   引数: [function: 検査する処理], [message: 失敗時の説明]
//   戻り値: []
// }
template <class Exception, class Function> void require_throws(Function&& function, const std::string& message) {
    try {
        function();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [make_config: 検査で使う学習設定を作る],
//   引数: [seed: 乱数の種]
//   戻り値: [config: 学習設定]
// }
ReferenceTrainerConfig make_config(std::uint64_t seed) {
    ReferenceTrainerConfig config;
    config.feature_count = 2;
    config.learning_rate = 0.05;
    config.seed = seed;
    config.config_hash = "reference-linear-v1";
    config.dataset_version = "toy-linear-v1";
    return config;
}

// {
//   責務: [make_dataset: y = 2x1 - 3x2 + 1 の固定データを作る],
//   戻り値: [data: 学習データ]
// }
std::vector<TrainingExample> make_dataset() {
    std::vector<TrainingExample> data;
    for (int a = -2; a <= 2; ++a) {
        for (int b = -2; b <= 2; ++b) {
            TrainingExample example;
            example.features = {static_cast<double>(a) / 2.0, static_cast<double>(b) / 2.0};
            example.target = 2.0 * example.features[0] - 3.0 * example.features[1] + 1.0;
            data.push_back(example);
        }
    }
    return data;
}

// {
//   責務: [temporary_path: 検査用の一時ファイルの場所を作る],
//   戻り値: [path: 同じ実行で重ならない一時ファイルのパス]
// }
std::filesystem::path temporary_path() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    return std::filesystem::temp_directory_path() / ("kadoka_reference_trainer_" + std::to_string(stamp) + ".ckpt");
}

// {
//   責務: [test_loss_decreases: 学習を重ねると損失が減り、有限のままであることを確かめる],
//   戻り値: []
// }
void test_loss_decreases() {
    LinearSgdTrainer trainer(make_config(7));
    const std::vector<TrainingExample> data = make_dataset();
    const double first = trainer.train_epoch(data);
    double last = first;
    for (int epoch = 0; epoch < 40; ++epoch) {
        last = trainer.train_epoch(data);
        require(std::isfinite(last), "loss must stay finite");
    }
    require(last < first, "loss did not decrease");
    require(last < 1e-3, "loss did not converge on a linear target");
    require(trainer.epoch() == 41, "epoch count is wrong");
    require(trainer.step() == 41 * data.size(), "step count is wrong");
}

// {
//   責務: [test_same_seed_is_deterministic: 同じ設定と同じデータなら結果が完全に一致することを確かめる],
//   戻り値: []
// }
void test_same_seed_is_deterministic() {
    const std::vector<TrainingExample> data = make_dataset();
    LinearSgdTrainer first(make_config(11));
    LinearSgdTrainer second(make_config(11));
    for (int epoch = 0; epoch < 5; ++epoch) {
        require(first.train_epoch(data) == second.train_epoch(data), "same seed produced different losses");
    }
    require(first.weights() == second.weights(), "same seed produced different weights");
    require(first.bias() == second.bias(), "same seed produced different bias");

    // 種が違えば入力順が変わるため、途中の重みも変わる。
    LinearSgdTrainer other(make_config(12));
    other.train_epoch(data);
    LinearSgdTrainer same(make_config(11));
    same.train_epoch(data);
    require(other.weights() != same.weights(), "different seeds should give different update orders");
}

// {
//   責務: [test_checkpoint_resume_matches_uninterrupted: 途中で保存して復元しても、続きの結果が中断しなかった場合と一致することを確かめる],
//   戻り値: []
// }
void test_checkpoint_resume_matches_uninterrupted() {
    const std::vector<TrainingExample> data = make_dataset();

    LinearSgdTrainer uninterrupted(make_config(21));
    for (int epoch = 0; epoch < 6; ++epoch) {
        uninterrupted.train_epoch(data);
    }

    LinearSgdTrainer interrupted(make_config(21));
    for (int epoch = 0; epoch < 3; ++epoch) {
        interrupted.train_epoch(data);
    }

    const std::filesystem::path path = temporary_path();
    kadoka::training::save_checkpoint(path, interrupted.save_state({{"loss", 0.0}}));
    const auto loaded =
        kadoka::training::load_checkpoint(path, CheckpointCompatibility{"reference-linear-v1", "toy-linear-v1"});
    std::filesystem::remove(path);

    LinearSgdTrainer resumed(make_config(21));
    resumed.restore_state(loaded);
    require(resumed.epoch() == 3, "restored epoch is wrong");
    for (int epoch = 0; epoch < 3; ++epoch) {
        resumed.train_epoch(data);
    }
    require(resumed.weights() == uninterrupted.weights(), "resumed weights differ from uninterrupted weights");
    require(resumed.bias() == uninterrupted.bias(), "resumed bias differs from uninterrupted bias");
    require(resumed.step() == uninterrupted.step(), "resumed step differs from uninterrupted step");
    require(std::abs(resumed.predict({0.5, -0.5}) - uninterrupted.predict({0.5, -0.5})) == 0.0,
            "resumed prediction differs");
}

// {
//   責務: [test_checkpoint_rejects_other_config: 別の学習設定のcheckpointは復元されないことを確かめる],
//   戻り値: []
// }
void test_checkpoint_rejects_other_config() {
    LinearSgdTrainer trainer(make_config(31));
    trainer.train_epoch(make_dataset());
    const auto state = trainer.save_state({});

    ReferenceTrainerConfig other = make_config(31);
    other.config_hash = "reference-linear-v2";
    LinearSgdTrainer target(other);
    require_throws<std::runtime_error>([&] { target.restore_state(state); },
                                       "restore accepted a checkpoint from another config");
    require(target.epoch() == 0 && target.weights() == std::vector<double>(2, 0.0),
            "failed restore changed the trainer");
}

// {
//   責務: [test_invalid_inputs_are_rejected: 不正な設定・データ・特徴量を拒否することを確かめる],
//   戻り値: []
// }
void test_invalid_inputs_are_rejected() {
    ReferenceTrainerConfig no_feature = make_config(1);
    no_feature.feature_count = 0;
    require_throws<std::invalid_argument>([&] { LinearSgdTrainer invalid(no_feature); },
                                          "zero feature_count was accepted");

    ReferenceTrainerConfig bad_rate = make_config(1);
    bad_rate.learning_rate = 0.0;
    require_throws<std::invalid_argument>([&] { LinearSgdTrainer invalid(bad_rate); },
                                          "zero learning_rate was accepted");

    ReferenceTrainerConfig no_hash = make_config(1);
    no_hash.config_hash.clear();
    require_throws<std::invalid_argument>([&] { LinearSgdTrainer invalid(no_hash); }, "empty config_hash was accepted");

    LinearSgdTrainer trainer(make_config(1));
    require_throws<std::invalid_argument>([&] { trainer.train_epoch({}); }, "empty dataset was accepted");

    TrainingExample wrong_width{{1.0}, 0.0};
    require_throws<std::invalid_argument>([&] { trainer.train_epoch({wrong_width}); },
                                          "wrong feature count was accepted");

    TrainingExample nan_target{{1.0, 2.0}, std::nan("")};
    require_throws<std::invalid_argument>([&] { trainer.train_epoch({nan_target}); }, "NaN target was accepted");

    require_throws<std::invalid_argument>([&] { (void)trainer.predict({1.0}); },
                                          "prediction with wrong feature count was accepted");
}

} // namespace

int main() {
    try {
        test_loss_decreases();
        test_same_seed_is_deterministic();
        test_checkpoint_resume_matches_uninterrupted();
        test_checkpoint_rejects_other_config();
        test_invalid_inputs_are_rejected();
        std::cout << "reference trainer tests: OK\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "reference trainer tests: FAILED: " << error.what() << '\n';
        return 1;
    }
}
