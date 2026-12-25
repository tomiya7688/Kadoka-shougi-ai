#include "kadoka/training/reference_trainer.hpp"
#include "kadoka/training/trainer_contract.hpp"
#include "kadoka/training/value_trainer.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::training::DatasetProvenance;
using kadoka::training::LearningFamily;
using kadoka::training::LinearSgdTrainer;
using kadoka::training::TrainerContractSpec;
using kadoka::training::TrainingRecord;

/*
{
  "責務": { "require": "条件が偽なら検査失敗として例外を投げる" },
  "引数": { "condition": "検査する条件", "message": "失敗時の説明" },
  "戻り値": {}
}
*/
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "expect_invalid": "関数が invalid_argument を投げることを確かめる" },
  "引数": { "action": "検査する処理", "message": "失敗時の説明" },
  "戻り値": {}
}
*/
template <typename Action> void expect_invalid(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": { "make_spec": "value 系統の契約を満たす共通設定を作る" },
  "引数": { "family": "学習の系統", "seed": "乱数の種" },
  "戻り値": { "spec": "検査を通る共通設定（特徴量2、学習率0.5）" }
}
*/
TrainerContractSpec make_spec(LearningFamily family, std::uint64_t seed) {
    TrainerContractSpec spec;
    spec.family = family;
    spec.feature_count = 2;
    spec.learning_rate = 0.5;
    spec.seed = seed;
    spec.config_hash = "value-test-config";
    spec.dataset_version = "synthetic-v1";
    return spec;
}

/*
{
  "責務": { "make_record": "契約を満たす学習1件を作る。指された手は呼び出し側が決める" },
  "引数": { "features": "入力特徴量", "observed": "指された手", "target": "教師値" },
  "戻り値": { "record": "検査を通る学習1件" }
}
*/
TrainingRecord make_record(std::vector<double> features, const std::string& observed, double target) {
    TrainingRecord record;
    record.features = std::move(features);
    record.observed_action = observed;
    record.teacher_target = target;
    record.source_strength = 0.5;
    record.confidence = 0.5;
    record.provenance = DatasetProvenance{"synthetic-v1", "record"};
    return record;
}

/*
{
  "責務": { "synthetic_records": "教師値が線形関数で決まる合成の学習1件群を作る" },
  "引数": { "observed": "全件に入れる指された手（教師値とは別の値）" },
  "戻り値": { "records": "学習1件群（4件）" }
}
*/
std::vector<TrainingRecord> synthetic_records(const std::string& observed) {
    return {
        make_record({1.0, 0.0}, observed, 1.0),
        make_record({0.0, 1.0}, observed, -0.5),
        make_record({1.0, 1.0}, observed, 0.5),
        make_record({0.5, 0.5}, observed, 0.25),
    };
}

/* 系統が value でない共通設定を、Value 学習器と学習データの両方で拒否することを確かめる。 */
void test_only_value_family_is_accepted() {
    expect_invalid([] { kadoka::training::make_value_trainer(make_spec(LearningFamily::td, 1)); },
                   "td family must be rejected by the value trainer");
    expect_invalid([] { kadoka::training::make_value_trainer(make_spec(LearningFamily::policy_value, 1)); },
                   "policy_value family must be rejected by the value trainer");
    expect_invalid(
        [] {
            kadoka::training::value_training_examples(make_spec(LearningFamily::policy, 1), synthetic_records("7g7f"));
        },
        "policy family must be rejected by value training examples");
    /* value の共通設定は受け付ける。 */
    LinearSgdTrainer trainer = kadoka::training::make_value_trainer(make_spec(LearningFamily::value, 1));
    require(trainer.weights().size() == 2, "value trainer must have the contract feature count");
}

/* 1件の学習を手計算と一致させる。予測 0、誤差 -1、重み更新 0.5 として、更新後の予測は教師値 1.0 と一致する。 */
void test_one_step_matches_hand_computation() {
    LinearSgdTrainer trainer = kadoka::training::make_value_trainer(make_spec(LearningFamily::value, 3));
    const auto examples = kadoka::training::value_training_examples(make_spec(LearningFamily::value, 3),
                                                                    {make_record({1.0, 0.0}, "7g7f", 1.0)});

    const double mean_loss = trainer.train_epoch(examples);
    require(mean_loss == 1.0, "first mean loss must be (0 - 1)^2 = 1");
    require(trainer.weights()[0] == 0.5, "weight 0 must become 0.5");
    require(trainer.weights()[1] == 0.0, "weight 1 must stay 0 (feature is 0)");
    require(trainer.bias() == 0.5, "bias must become 0.5");
    require(trainer.predict({1.0, 0.0}) == 1.0, "prediction after one step must equal the teacher target");

    require(kadoka::training::validation_mse(trainer, {make_record({1.0, 0.0}, "7g7f", 1.0)}) == 0.0,
            "validation mse must be 0 after the prediction matches");
}

/* 指された手だけを変えても、学習結果と検証結果が変わらないことを確かめる。 */
void test_observed_action_does_not_change_training() {
    const TrainerContractSpec spec = make_spec(LearningFamily::value, 11);
    LinearSgdTrainer first = kadoka::training::make_value_trainer(spec);
    LinearSgdTrainer second = kadoka::training::make_value_trainer(spec);
    const auto records_a = synthetic_records("7g7f");
    const auto records_b = synthetic_records("2g2f");
    for (int epoch = 0; epoch < 5; ++epoch) {
        first.train_epoch(kadoka::training::value_training_examples(spec, records_a));
        second.train_epoch(kadoka::training::value_training_examples(spec, records_b));
    }
    require(first.weights() == second.weights(), "observed_action must not change the weights");
    require(first.bias() == second.bias(), "observed_action must not change the bias");
    require(kadoka::training::validation_mse(first, records_a) == kadoka::training::validation_mse(second, records_b),
            "observed_action must not change the validation mse");
}

/* 同じ種・同じデータなら結果が一致し、学習の繰り返しで検証の誤差が下がることを確かめる。 */
void test_seed_is_deterministic_and_error_decreases() {
    const TrainerContractSpec spec = make_spec(LearningFamily::value, 42);
    const auto records = synthetic_records("7g7f");
    const auto examples = kadoka::training::value_training_examples(spec, records);

    LinearSgdTrainer first = kadoka::training::make_value_trainer(spec);
    LinearSgdTrainer second = kadoka::training::make_value_trainer(spec);
    const double before = kadoka::training::validation_mse(first, records);
    for (int epoch = 0; epoch < 50; ++epoch) {
        first.train_epoch(examples);
        second.train_epoch(examples);
    }
    require(first.weights() == second.weights(), "same seed and data must give the same weights");
    require(first.bias() == second.bias(), "same seed and data must give the same bias");
    const double after = kadoka::training::validation_mse(first, records);
    require(std::isfinite(after) && after < before, "validation mse must decrease with training");
}

/* 教師値が無い、または契約を満たさない学習1件を拒否することを確かめる。 */
void test_invalid_records_are_rejected() {
    const TrainerContractSpec spec = make_spec(LearningFamily::value, 5);
    expect_invalid([&] { kadoka::training::value_training_examples(spec, {}); }, "empty records must be rejected");
    expect_invalid([&] { kadoka::training::value_training_examples(spec, {make_record({1.0, 0.0}, "", 1.0)}); },
                   "empty observed_action must be rejected");
    expect_invalid([&] { kadoka::training::value_training_examples(spec, {make_record({1.0}, "7g7f", 1.0)}); },
                   "feature count mismatch must be rejected");
}

} /* namespace */

int main() {
    try {
        test_only_value_family_is_accepted();
        test_one_step_matches_hand_computation();
        test_observed_action_does_not_change_training();
        test_seed_is_deterministic_and_error_decreases();
        test_invalid_records_are_rejected();
        std::cout << "value trainer tests: OK\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "value trainer tests: FAILED: " << error.what() << '\n';
        return 1;
    }
}
