#include "kadoka/training/linear_sgd_adapter.hpp"
#include "kadoka/training/trainer.hpp"

#include <cassert>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi::training;

int main() {
    const std::vector<TrainingExample> training{
        {"sfen-a", "7g7f"},
        {"sfen-a", "7g7f"},
        {"sfen-a", "2g2f"},
        {"sfen-b", "2g2f"},
    };
    const std::vector<TrainingExample> validation{
        {"sfen-a", "7g7f"},
        {"sfen-b", "2g2f"},
        {"unseen", "3g3f"},
    };

    TrainingConfig config{987654321, 3, 2};
    const std::string config_json = serialize_training_config(config);
    assert(config_json.find("\"seed\":987654321") != std::string::npos);
    assert(config_json.find("\"epochs\":3") != std::string::npos);

    ReferenceTrainer trainer;
    assert(trainer.id() == "kadoka.reference_memorizer.v1");
    std::vector<TrainingProgress> progress_events;
    std::vector<TrainerCheckpoint> checkpoints;
    const TrainerCallbacks callbacks{
        [&progress_events](const TrainingProgress& progress) { progress_events.push_back(progress); },
        [&checkpoints](const TrainerCheckpoint& checkpoint) { checkpoints.push_back(checkpoint); },
    };

    const TrainingResult result = trainer.train(training, validation, config, callbacks);
    assert(result.history.size() == 3);
    assert(progress_events.size() == 3);
    assert(progress_events[0].epoch == 1);
    assert(progress_events[2].validation.samples == 3);
    assert(progress_events[2].validation.correct == 2);
    assert(progress_events[2].validation.accuracy > 0.66);
    assert(progress_events[2].validation.accuracy < 0.67);
    assert(checkpoints.size() == 2);
    assert(checkpoints[0].epoch == 2);
    assert(checkpoints[1].epoch == 3);
    assert(checkpoints[0].trainer_id == trainer.id());
    assert(checkpoints[0].payload.find("kadoka.reference_trainer_checkpoint") != std::string::npos);
    assert(trainer.evaluate(validation).correct == 2);

    bool invalid_config_rejected = false;
    try {
        (void)trainer.train(training, validation, TrainingConfig{0, 0, 1});
    } catch (const std::invalid_argument&) {
        invalid_config_rejected = true;
    }
    assert(invalid_config_rejected);

    bool empty_dataset_rejected = false;
    try {
        (void)trainer.train({}, validation, config);
    } catch (const std::invalid_argument&) {
        empty_dataset_rejected = true;
    }
    assert(empty_dataset_rejected);

    bool invalid_example_rejected = false;
    try {
        const std::vector<TrainingExample> bad{{"", "7g7f"}};
        (void)trainer.train(bad, {}, config);
    } catch (const std::invalid_argument&) {
        invalid_example_rejected = true;
    }
    assert(invalid_example_rejected);

    bool zero_interval_rejected = false;
    try {
        (void)trainer.train(training, validation, TrainingConfig{1, 1, 0});
    } catch (const std::invalid_argument&) {
        zero_interval_rejected = true;
    }
    assert(zero_interval_rejected);

    // hook の例外は握りつぶされず、呼び出し元へ伝わる。
    bool hook_exception_propagated = false;
    try {
        ReferenceTrainer failing_trainer;
        const TrainerCallbacks failing{
            {},
            [](const TrainerCheckpoint&) { throw std::runtime_error("checkpoint hook failure"); },
        };
        (void)failing_trainer.train(training, validation, config, failing);
    } catch (const std::runtime_error&) {
        hook_exception_propagated = true;
    }
    assert(hook_exception_propagated);

    // 同数の正解は辞書順で小さい方を選ぶ（sfen-a では 2g2f と 7g7f が同数）。
    ReferenceTrainer tie_trainer;
    const std::vector<TrainingExample> tied{
        {"sfen-tie", "7g7f"},
        {"sfen-tie", "2g2f"},
    };
    (void)tie_trainer.train(tied, {}, TrainingConfig{1, 1, 1});
    assert(tie_trainer.evaluate(std::vector<TrainingExample>{{"sfen-tie", "2g2f"}}).correct == 1);
    assert(tie_trainer.evaluate(std::vector<TrainingExample>{{"sfen-tie", "7g7f"}}).correct == 0);
    // LinearSgdAdapter: 共通 I/F の入力を既存の LinearSgdTrainer へ接続する（Issue #43）。
    LinearSgdAdapter adapter;
    assert(adapter.id() == "kadoka.linear_sgd.v1");

    bool evaluate_before_train_rejected = false;
    try {
        (void)adapter.evaluate(std::vector<TrainingExample>{{"1.0", "3.0"}});
    } catch (const std::runtime_error&) {
        evaluate_before_train_rejected = true;
    }
    assert(evaluate_before_train_rejected);

    // 目標値 2x+1 の線形データ（特徴量1つ）。
    const std::vector<TrainingExample> linear_training{
        {"0.0", "1.0"},
        {"0.5", "2.0"},
        {"1.0", "3.0"},
        {"1.5", "4.0"},
    };
    const std::vector<TrainingExample> linear_validation{
        {"0.25", "1.5"},
        {"1.25", "3.5"},
    };
    std::vector<TrainerCheckpoint> adapter_checkpoints;
    std::vector<TrainingProgress> adapter_progress;
    const TrainerCallbacks adapter_callbacks{
        [&adapter_progress](const TrainingProgress& progress) { adapter_progress.push_back(progress); },
        [&adapter_checkpoints](const TrainerCheckpoint& checkpoint) { adapter_checkpoints.push_back(checkpoint); },
    };
    const TrainingResult adapter_result =
        adapter.train(linear_training, linear_validation, TrainingConfig{7, 4, 2}, adapter_callbacks);
    assert(adapter_result.history.size() == 4);
    assert(adapter_progress.size() == 4);
    assert(adapter_progress[3].epoch == 4);
    assert(adapter_progress[3].training.samples == 4);
    assert(adapter_progress[3].validation.samples == 2);
    // チェックポイントは間隔 2 の倍数の epoch（2・4）で渡す。
    assert(adapter_checkpoints.size() == 2);
    assert(adapter_checkpoints[0].epoch == 2);
    assert(adapter_checkpoints[1].epoch == 4);
    assert(adapter_checkpoints[0].trainer_id == adapter.id());
    assert(adapter_checkpoints[1].payload.find("\"weights_hex\"") != std::string::npos);
    assert(adapter_checkpoints[1].payload.find("\"epoch\":4") != std::string::npos);
    assert(adapter.evaluate(linear_validation).samples == 2);

    // 同じ設定・同じデータなら、チェックポイントは一致する（決定性）。
    LinearSgdAdapter repeat_adapter(LinearSgdAdapter::kDefaultLearningRate, LinearSgdAdapter::kDefaultTolerance);
    std::vector<TrainerCheckpoint> repeat_checkpoints;
    const TrainerCallbacks repeat_callbacks{
        {},
        [&repeat_checkpoints](const TrainerCheckpoint& checkpoint) { repeat_checkpoints.push_back(checkpoint); },
    };
    (void)repeat_adapter.train(linear_training, linear_validation, TrainingConfig{7, 4, 2}, repeat_callbacks);
    assert(repeat_checkpoints.size() == 2);
    assert(repeat_checkpoints[1].payload == adapter_checkpoints[1].payload);

    // 不正入力は invalid_argument で拒否する。
    bool adapter_bad_number_rejected = false;
    try {
        (void)adapter.train(std::vector<TrainingExample>{{"1.0,abc", "2.0"}}, {}, TrainingConfig{1, 1, 1});
    } catch (const std::invalid_argument&) {
        adapter_bad_number_rejected = true;
    }
    assert(adapter_bad_number_rejected);

    bool adapter_feature_count_rejected = false;
    try {
        (void)adapter.train(std::vector<TrainingExample>{{"1.0", "2.0"}, {"1.0,2.0", "3.0"}}, {},
                            TrainingConfig{1, 1, 1});
    } catch (const std::invalid_argument&) {
        adapter_feature_count_rejected = true;
    }
    assert(adapter_feature_count_rejected);

    bool adapter_zero_epoch_rejected = false;
    try {
        (void)adapter.train(linear_training, linear_validation, TrainingConfig{1, 0, 1});
    } catch (const std::invalid_argument&) {
        adapter_zero_epoch_rejected = true;
    }
    assert(adapter_zero_epoch_rejected);

    bool adapter_learning_rate_rejected = false;
    try {
        LinearSgdAdapter invalid_rate(0.0, 0.5);
    } catch (const std::invalid_argument&) {
        adapter_learning_rate_rejected = true;
    }
    assert(adapter_learning_rate_rejected);
}
