#include "kadoka/training/trainer_contract.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::training {

namespace {

/*
{
  "責務": { "require_non_empty": "文字列が空でないことを検査する" },
  "引数": { "value": "検査する文字列", "message": "失敗時の説明" },
  "戻り値": {},
  "エラー": { "invalid_argument": "value が空の場合" }
}
*/
void require_non_empty(const std::string& value, const std::string& message) {
    if (value.empty()) {
        throw std::invalid_argument(message);
    }
}

/*
{
  "責務": { "require_unit_interval": "値が 0 以上 1 以下の有限値であることを検査する" },
  "引数": { "value": "検査する値", "message": "失敗時の説明" },
  "戻り値": {},
  "エラー": { "invalid_argument": "値が範囲外、または有限でない場合" }
}
*/
void require_unit_interval(double value, const std::string& message) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
        throw std::invalid_argument(message);
    }
}

} /* namespace */

/*
{
  "責務": { "learning_family_name": "学習の系統を識別名へ変換する" },
  "処理": ["switch で系統ごとの名前を返す", "未定義の値は例外にする"],
  "引数": { "family": "学習の系統" },
  "戻り値": { "name": "系統の識別名" },
  "エラー": { "invalid_argument": "定義されていない値の場合" }
}
*/
std::string learning_family_name(LearningFamily family) {
    switch (family) {
    case LearningFamily::td:
        return "td";
    case LearningFamily::n_step_td:
        return "n_step_td";
    case LearningFamily::td_lambda:
        return "td_lambda";
    case LearningFamily::policy:
        return "policy";
    case LearningFamily::value:
        return "value";
    case LearningFamily::q:
        return "q";
    case LearningFamily::policy_value:
        return "policy_value";
    case LearningFamily::offline_rl:
        return "offline_rl";
    case LearningFamily::self_play:
        return "self_play";
    case LearningFamily::distillation:
        return "distillation";
    case LearningFamily::multi_task:
        return "multi_task";
    case LearningFamily::ensemble:
        return "ensemble";
    }
    throw std::invalid_argument("learning family is not defined");
}

/*
{
  "責務": { "validate_training_record": "学習1件が契約を満たすかを検査する" },
  "処理": ["特徴量の数と有限性を検査する", "observed_action を検査する", "teacher_target を検査する",
           "強さと確からしさを検査する", "付け替え履歴を検査する", "出所を検査する"],
  "引数": { "record": "検査する学習1件", "feature_count": "学習器の特徴量の数" },
  "戻り値": {},
  "エラー": { "invalid_argument": "契約を満たさない場合" }
}
*/
void validate_training_record(const TrainingRecord& record, std::size_t feature_count) {
    if (record.features.size() != feature_count) {
        throw std::invalid_argument("feature count does not match the trainer");
    }
    for (double value : record.features) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument("feature must be finite");
        }
    }
    /* 指された手は空文字では意味を持たないため拒否する。 */
    require_non_empty(record.observed_action, "observed_action must not be empty");
    if (!std::isfinite(record.teacher_target)) {
        throw std::invalid_argument("teacher_target must be finite");
    }
    require_unit_interval(record.source_strength, "source_strength must be in [0, 1]");
    require_unit_interval(record.confidence, "confidence must be in [0, 1]");
    for (const std::string& entry : record.relabel_history) {
        require_non_empty(entry, "relabel_history entries must not be empty");
    }
    /* 出所が無い教師は、後から由来を辿れないため拒否する。 */
    require_non_empty(record.provenance.dataset_version, "provenance dataset_version must not be empty");
    require_non_empty(record.provenance.source_id, "provenance source_id must not be empty");
}

/*
{
  "責務": { "to_training_example": "契約を満たす学習1件を TrainingExample へ変換する" },
  "処理": ["validate_training_record で検査する", "teacher_target を教師値として詰める"],
  "引数": { "record": "変換する学習1件", "feature_count": "学習器の特徴量の数" },
  "戻り値": { "example": "学習器へ渡す学習データ" },
  "エラー": { "invalid_argument": "validate_training_record と同じ条件" }
}
*/
TrainingExample to_training_example(const TrainingRecord& record, std::size_t feature_count) {
    validate_training_record(record, feature_count);
    TrainingExample example;
    example.features = record.features;
    /* observed_action は教師にしない。教師は teacher_target だけを使う。 */
    example.target = record.teacher_target;
    return example;
}

/*
{
  "責務": { "validate_contract_spec": "共通設定が契約を満たすかを検査する" },
  "処理": ["識別子と dataset 版が空でないことを検査する", "特徴量の数を検査する", "学習率を検査する"],
  "引数": { "spec": "検査する共通設定" },
  "戻り値": {},
  "エラー": { "invalid_argument": "契約を満たさない場合" }
}
*/
void validate_contract_spec(const TrainerContractSpec& spec) {
    require_non_empty(spec.config_hash, "config_hash must not be empty");
    require_non_empty(spec.dataset_version, "dataset_version must not be empty");
    if (spec.feature_count == 0) {
        throw std::invalid_argument("feature_count must be at least 1");
    }
    if (!std::isfinite(spec.learning_rate) || spec.learning_rate <= 0.0) {
        throw std::invalid_argument("learning_rate must be a positive finite value");
    }
    /* 系統は列挙値なので、未定義の値を名前へ変換して検査する。 */
    static_cast<void>(learning_family_name(spec.family));
}

/*
{
  "責務": { "to_reference_config": "共通設定を LinearSgdTrainer の設定へ写す" },
  "処理": ["validate_contract_spec で検査する", "種・識別子・dataset 版を変えずに写す"],
  "引数": { "spec": "変換する共通設定" },
  "戻り値": { "config": "reference trainer の設定" },
  "エラー": { "invalid_argument": "validate_contract_spec と同じ条件" }
}
*/
ReferenceTrainerConfig to_reference_config(const TrainerContractSpec& spec) {
    validate_contract_spec(spec);
    ReferenceTrainerConfig config;
    config.feature_count = spec.feature_count;
    config.learning_rate = spec.learning_rate;
    config.seed = spec.seed;
    config.config_hash = spec.config_hash;
    config.dataset_version = spec.dataset_version;
    return config;
}

/*
{
  "責務": { "to_checkpoint_compatibility": "共通設定から checkpoint 照合の値を作る" },
  "処理": ["validate_contract_spec で検査する", "識別子と dataset 版を写す"],
  "引数": { "spec": "変換する共通設定" },
  "戻り値": { "compatibility": "checkpoint 照合の値" },
  "エラー": { "invalid_argument": "validate_contract_spec と同じ条件" }
}
*/
CheckpointCompatibility to_checkpoint_compatibility(const TrainerContractSpec& spec) {
    validate_contract_spec(spec);
    CheckpointCompatibility compatibility;
    compatibility.training_config_hash = spec.config_hash;
    compatibility.dataset_version = spec.dataset_version;
    return compatibility;
}

/*
{
  "責務": { "validation_mse": "学習器の予測を検証用の教師値に対して平均二乗誤差で評価する" },
  "処理": ["records が空でないことを検査する", "各 record を検査する", "予測と teacher_target の差の二乗を平均する"],
  "引数": { "trainer": "評価する学習器", "records": "検証用の学習1件群" },
  "戻り値": { "mse": "平均二乗誤差" },
  "エラー": { "invalid_argument": "records が空、または契約を満たさない場合" },
  "副作用": {}
}
*/
double validation_mse(const Trainer& trainer, const std::vector<TrainingRecord>& records) {
    if (records.empty()) {
        throw std::invalid_argument("validation records must not be empty");
    }
    double sum = 0.0;
    for (const TrainingRecord& record : records) {
        /* 検証側の契約も学習と同じ基準で検査する。 */
        validate_training_record(record, record.features.size());
        const double error = trainer.predict(record.features) - record.teacher_target;
        sum += error * error;
    }
    const double mse = sum / static_cast<double>(records.size());
    if (!std::isfinite(mse)) {
        throw std::runtime_error("validation mse is not finite");
    }
    return mse;
}

} /* namespace kadoka::training */
