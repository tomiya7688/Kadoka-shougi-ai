#include "kadoka/training/reference_trainer.hpp"
#include "kadoka/training/trainer_contract.hpp"

#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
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
  "責務": { "make_record": "契約を満たす学習1件を作る" },
  "引数": { "observed": "指された手", "target": "教師値" },
  "戻り値": { "record": "検査を通る学習1件" }
}
*/
TrainingRecord make_record(const std::string& observed, double target) {
    TrainingRecord record;
    record.features = {1.0, 0.5};
    record.observed_action = observed;
    record.teacher_target = target;
    record.source_strength = 0.8;
    record.confidence = 0.6;
    record.relabel_history = {"eval_drop"};
    record.provenance = DatasetProvenance{"league-v1", "game-0001"};
    return record;
}

/*
{
  "責務": { "make_spec": "契約を満たす共通設定を作る" },
  "戻り値": { "spec": "検査を通る共通設定" }
}
*/
TrainerContractSpec make_spec() {
    TrainerContractSpec spec;
    spec.family = LearningFamily::td;
    spec.feature_count = 2;
    spec.learning_rate = 0.05;
    spec.seed = 7;
    spec.config_hash = "contract-test-config";
    spec.dataset_version = "league-v1";
    return spec;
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

/* 観測された手と教師値が別々に保持され、学習には教師値だけが使われることを確かめる。 */
void test_observed_action_and_teacher_target_are_separate() {
    const TrainingRecord record = make_record("7g7f", 0.3);
    const auto example = kadoka::training::to_training_example(record, 2);
    require(example.target == 0.3, "training target must be the teacher_target");
    require(record.observed_action == "7g7f", "observed_action must be kept as is");
    /* 指された手と教師値が違う学習1件も、契約を満たす。 */
    kadoka::training::validate_training_record(record, 2);
    expect_invalid([] { kadoka::training::validate_training_record(make_record("", 0.3), 2); },
                   "empty observed_action must be rejected");
}

/* 出所・強さ・確からしさ・付け替え履歴の不正を拒否することを確かめる。 */
void test_provenance_and_relabel_are_checked() {
    TrainingRecord no_source = make_record("7g7f", 0.3);
    no_source.provenance.source_id = "";
    expect_invalid([&] { kadoka::training::validate_training_record(no_source, 2); },
                   "empty source_id must be rejected");

    TrainingRecord no_version = make_record("7g7f", 0.3);
    no_version.provenance.dataset_version = "";
    expect_invalid([&] { kadoka::training::validate_training_record(no_version, 2); },
                   "empty dataset_version must be rejected");

    TrainingRecord strong = make_record("7g7f", 0.3);
    strong.source_strength = 1.5;
    expect_invalid([&] { kadoka::training::validate_training_record(strong, 2); },
                   "source_strength above 1 must be rejected");

    TrainingRecord unsure = make_record("7g7f", 0.3);
    unsure.confidence = -0.1;
    expect_invalid([&] { kadoka::training::validate_training_record(unsure, 2); },
                   "negative confidence must be rejected");

    TrainingRecord blank_relabel = make_record("7g7f", 0.3);
    blank_relabel.relabel_history = {""};
    expect_invalid([&] { kadoka::training::validate_training_record(blank_relabel, 2); },
                   "empty relabel entry must be rejected");

    TrainingRecord bad_target = make_record("7g7f", std::nan(""));
    expect_invalid([&] { kadoka::training::validate_training_record(bad_target, 2); },
                   "non-finite teacher_target must be rejected");
}

/* 共通設定が種・識別子・dataset 版を学習器と checkpoint へ同じ値で渡すことを確かめる。 */
void test_spec_maps_seed_hash_and_dataset_version() {
    const TrainerContractSpec spec = make_spec();
    const auto config = kadoka::training::to_reference_config(spec);
    require(config.seed == 7, "seed must be kept");
    require(config.config_hash == "contract-test-config", "config_hash must be kept");
    require(config.dataset_version == "league-v1", "dataset_version must be kept");
    require(config.feature_count == 2, "feature_count must be kept");

    const auto compatibility = kadoka::training::to_checkpoint_compatibility(spec);
    require(compatibility.training_config_hash == "contract-test-config", "checkpoint config hash must match the spec");
    require(compatibility.dataset_version == "league-v1", "checkpoint dataset version must match the spec");

    TrainerContractSpec no_hash = make_spec();
    no_hash.config_hash = "";
    expect_invalid([&] { kadoka::training::to_reference_config(no_hash); }, "empty config_hash must be rejected");

    TrainerContractSpec zero_rate = make_spec();
    zero_rate.learning_rate = 0.0;
    expect_invalid([&] { kadoka::training::validate_contract_spec(zero_rate); }, "zero learning_rate must be rejected");
}

/* 同じ種と同じデータで学習した結果を、契約経由の checkpoint で復元して一致することを確かめる。 */
void test_contract_checkpoint_resume_matches() {
    const TrainerContractSpec spec = make_spec();
    std::vector<TrainingRecord> records;
    records.push_back(make_record("7g7f", 0.2));
    records.push_back(make_record("2g2f", 0.8));
    records.push_back(make_record("6i7h", -0.4));

    std::vector<kadoka::training::TrainingExample> examples;
    for (const TrainingRecord& record : records) {
        examples.push_back(kadoka::training::to_training_example(record, spec.feature_count));
    }

    LinearSgdTrainer first(kadoka::training::to_reference_config(spec));
    first.train_epoch(examples);
    const auto state = first.save_state({{"loss", 0.0}});

    LinearSgdTrainer resumed(kadoka::training::to_reference_config(spec));
    resumed.restore_state(state);
    const double first_mse = kadoka::training::validation_mse(first, records);
    const double resumed_mse = kadoka::training::validation_mse(resumed, records);
    require(std::isfinite(first_mse), "validation mse must be finite");
    require(first_mse == resumed_mse, "resumed trainer must give the same validation mse");

    /* 設定の識別子が違う spec では、復元を拒否する。 */
    TrainerContractSpec other = make_spec();
    other.config_hash = "other-config";
    LinearSgdTrainer mismatched(kadoka::training::to_reference_config(other));
    /* 識別子の不一致は、学習器の仕様どおり runtime_error で拒否される。 */
    bool rejected = false;
    try {
        mismatched.restore_state(state);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected, "checkpoint from another config must be rejected");
}

/* 検証の平均二乗誤差が、予測と教師値の差から手計算と一致することを確かめる。 */
void test_validation_mse_matches_manual_value() {
    LinearSgdTrainer trainer(kadoka::training::to_reference_config(make_spec()));
    const std::vector<TrainingRecord> records = {make_record("7g7f", 0.0)};
    const double prediction = trainer.predict(records[0].features);
    const double expected = prediction * prediction;
    require(std::abs(kadoka::training::validation_mse(trainer, records) - expected) < 1e-12,
            "validation mse must equal the squared error");

    expect_invalid([&] { kadoka::training::validation_mse(trainer, {}); }, "empty validation records must be rejected");
}

/* 学習の系統の識別名が重複せず空でないことを確かめる。 */
void test_learning_family_names_are_unique() {
    const std::vector<LearningFamily> families = {
        LearningFamily::td,           LearningFamily::n_step_td,  LearningFamily::td_lambda,
        LearningFamily::policy,       LearningFamily::value,      LearningFamily::q,
        LearningFamily::policy_value, LearningFamily::offline_rl, LearningFamily::self_play,
        LearningFamily::distillation, LearningFamily::multi_task, LearningFamily::ensemble,
    };
    std::set<std::string> names;
    for (LearningFamily family : families) {
        const std::string name = kadoka::training::learning_family_name(family);
        require(!name.empty(), "family name must not be empty");
        names.insert(name);
    }
    require(names.size() == families.size(), "family names must be unique");
}

} /* namespace */

int main() {
    try {
        test_observed_action_and_teacher_target_are_separate();
        test_provenance_and_relabel_are_checked();
        test_spec_maps_seed_hash_and_dataset_version();
        test_contract_checkpoint_resume_matches();
        test_validation_mse_matches_manual_value();
        test_learning_family_names_are_unique();
        std::cout << "trainer contract tests: OK\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "trainer contract tests: FAILED: " << error.what() << '\n';
        return 1;
    }
}
