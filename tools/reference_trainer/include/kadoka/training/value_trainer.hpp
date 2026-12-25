#pragma once

#include "kadoka/training/reference_trainer.hpp"
#include "kadoka/training/trainer_contract.hpp"

#include <cstddef>
#include <stdexcept>
#include <vector>

namespace kadoka::training {

/*
{
  "責務": { "make_value_trainer": "系統が value の共通設定から、教師値（teacher_target）を予測する Value 学習器を作る。reference 実装は線形回帰（LinearSgdTrainer）" },
  "処理": ["spec.family が value であることを検査する", "validate_contract_spec で共通設定を検査する",
           "to_reference_config で設定へ写し、LinearSgdTrainer を作る"],
  "引数": { "spec": "value 系統の共通設定" },
  "戻り値": { "trainer": "教師値の予測を学ぶ学習器（重みは 0 で初期化）" },
  "エラー": { "invalid_argument": "spec.family が value でない、または共通設定が契約を満たさない場合" },
  "副作用": {},
  "補足": ["observed_action は使わない。Value は状態から教師値への写像だけを学ぶ", "reference 実装であり、盤面評価の本格的なモデルではない"]
}
*/
inline LinearSgdTrainer make_value_trainer(const TrainerContractSpec& spec) {
    if (spec.family != LearningFamily::value) {
        throw std::invalid_argument("value trainer requires the value learning family");
    }
    validate_contract_spec(spec);
    return LinearSgdTrainer(to_reference_config(spec));
}

/*
{
  "責務": { "value_training_examples": "value 系統の学習1件群を、学習器へ渡す TrainingExample の列へ変換する" },
  "処理": ["spec.family が value であることを検査する", "各 record を to_training_example で検査し変換する（teacher_target だけを使う）"],
  "引数": { "spec": "value 系統の共通設定", "records": "学習1件群（空不可）" },
  "戻り値": { "examples": "学習器へ渡す学習データ（records と同じ順）" },
  "エラー": { "invalid_argument": "spec.family が value でない、records が空、または契約を満たさない場合" },
  "副作用": {}
}
*/
inline std::vector<TrainingExample> value_training_examples(const TrainerContractSpec& spec,
                                                            const std::vector<TrainingRecord>& records) {
    if (spec.family != LearningFamily::value) {
        throw std::invalid_argument("value training examples require the value learning family");
    }
    validate_contract_spec(spec);
    if (records.empty()) {
        throw std::invalid_argument("value training examples need at least one record");
    }
    std::vector<TrainingExample> examples;
    examples.reserve(records.size());
    for (const TrainingRecord& record : records) {
        examples.push_back(to_training_example(record, spec.feature_count));
    }
    return examples;
}

} // namespace kadoka::training
