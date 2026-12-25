#pragma once

#include "kadoka/training/checkpoint_store.hpp"
#include "kadoka/training/reference_trainer.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::training {

/*
{
  "責務": { "LearningFamily": "学習の系統（TD・Policy・Value など）を表し、Trainer テンプレートの分類に使う" },
  "補足": ["値は Issue #211 の対象一覧に対応する。系統ごとの損失や更新式は後続の Trainer が持つ"]
}
*/
enum class LearningFamily {
    td,
    n_step_td,
    td_lambda,
    policy,
    value,
    q,
    policy_value,
    offline_rl,
    self_play,
    distillation,
    multi_task,
    ensemble,
};

/*
{
  "責務": { "learning_family_name": "学習の系統を、checkpoint や記録に残す識別名へ変換する" },
  "引数": { "family": "学習の系統" },
  "戻り値": { "name": "系統の識別名（英小文字と下線。系統ごとに異なる）" },
  "エラー": { "invalid_argument": "定義されていない値が渡された場合" }
}
*/
std::string learning_family_name(LearningFamily family);

/*
{
  "責務": { "DatasetProvenance": "教師の元になったデータの出所（版と元データ内の識別子）を保持する" },
  "フィールド": {
    "dataset_version": "元データの版（空不可）",
    "source_id": "元データ内の識別子（空不可）。例: 局面の出所の対局番号など"
  }
}
*/
struct DatasetProvenance {
    std::string dataset_version;
    std::string source_id;
};

/*
{
  "責務": { "TrainingRecord": "学習1件の入力、観測された着手、教師値、教師の強さと確からしさ、付け替え履歴、出所を分けて保持する" },
  "フィールド": {
    "features": "入力特徴量（有限値のみ）",
    "observed_action": "実際に指された手（USI 形式。空不可）。教師の正解とは限らない",
    "teacher_target": "学習に使う教師値（有限値）。observed_action とは別に決める",
    "source_strength": "教師の出所の強さ（0 以上 1 以下）",
    "confidence": "教師の確からしさ（0 以上 1 以下）",
    "relabel_history": "教師の付け替え履歴（古い順。各要素は空不可）",
    "provenance": "元データの出所"
  },
  "補足": ["observed_action と teacher_target を分けるのは、指された手を正解として学ばせないため"]
}
*/
struct TrainingRecord {
    std::vector<double> features;
    std::string observed_action;
    double teacher_target = 0.0;
    double source_strength = 0.0;
    double confidence = 0.0;
    std::vector<std::string> relabel_history;
    DatasetProvenance provenance;
};

/*
{
  "責務": { "TrainerContractSpec": "学習器の共通設定（系統・特徴量の数・学習率・種・設定の識別子・dataset 版）をまとめて保持する" },
  "フィールド": {
    "family": "学習の系統",
    "feature_count": "入力特徴量の数（1 以上）",
    "learning_rate": "学習率（0 より大きい有限値）",
    "seed": "入力順の並べ替えに使う乱数の種。同じ種・同じデータなら結果が一致する",
    "config_hash": "学習設定の識別子（checkpoint 照合に使う。空不可）",
    "dataset_version": "学習に使う dataset の版（空不可）"
  }
}
*/
struct TrainerContractSpec {
    LearningFamily family = LearningFamily::td;
    std::size_t feature_count = 0;
    double learning_rate = 0.0;
    std::uint64_t seed = 0;
    std::string config_hash;
    std::string dataset_version;
};

/*
{
  "責務": { "validate_training_record": "学習1件が契約を満たすかを検査し、満たさなければ例外を投げる" },
  "処理": ["特徴量の数と有限性を検査する", "observed_action が空でないことを検査する", "teacher_target が有限値であることを検査する",
           "source_strength と confidence が 0 以上 1 以下であることを検査する", "relabel_history の各要素が空でないことを検査する",
           "provenance の dataset_version と source_id が空でないことを検査する"],
  "引数": { "record": "検査する学習1件", "feature_count": "学習器の特徴量の数" },
  "戻り値": {},
  "エラー": { "invalid_argument": "上記のいずれかを満たさない場合" },
  "副作用": {}
}
*/
void validate_training_record(const TrainingRecord& record, std::size_t feature_count);

/*
{
  "責務": { "to_training_example": "契約を満たす学習1件を、学習器が受け取る TrainingExample へ変換する" },
  "処理": ["validate_training_record で検査する", "teacher_target を教師値として使う（observed_action は使わない）"],
  "引数": { "record": "変換する学習1件", "feature_count": "学習器の特徴量の数" },
  "戻り値": { "example": "学習器へ渡す学習データ" },
  "エラー": { "invalid_argument": "validate_training_record と同じ条件" },
  "補足": ["source_strength と confidence は、重み付き学習の Trainer が使う。LinearSgdTrainer は重みを使わないため、ここでは変換しない（未実装（依存: 重み付き学習の Trainer））"]
}
*/
TrainingExample to_training_example(const TrainingRecord& record, std::size_t feature_count);

/*
{
  "責務": { "validate_contract_spec": "共通設定が契約を満たすかを検査し、満たさなければ例外を投げる" },
  "処理": ["config_hash と dataset_version が空でないことを検査する", "feature_count が 1 以上であることを検査する",
           "learning_rate が 0 より大きい有限値であることを検査する"],
  "引数": { "spec": "検査する共通設定" },
  "戻り値": {},
  "エラー": { "invalid_argument": "上記のいずれかを満たさない場合" },
  "副作用": {}
}
*/
void validate_contract_spec(const TrainerContractSpec& spec);

/*
{
  "責務": { "to_reference_config": "共通設定を LinearSgdTrainer の設定へ変換する。種・設定の識別子・dataset 版を変えない" },
  "処理": ["validate_contract_spec で検査する", "各フィールドを ReferenceTrainerConfig へ写す"],
  "引数": { "spec": "変換する共通設定" },
  "戻り値": { "config": "reference trainer の設定" },
  "エラー": { "invalid_argument": "validate_contract_spec と同じ条件" },
  "副作用": {}
}
*/
ReferenceTrainerConfig to_reference_config(const TrainerContractSpec& spec);

/*
{
  "責務": { "to_checkpoint_compatibility": "共通設定から、checkpoint の照合に使う識別子と dataset 版を作る" },
  "処理": ["validate_contract_spec で検査する", "config_hash と dataset_version を写す"],
  "引数": { "spec": "変換する共通設定" },
  "戻り値": { "compatibility": "checkpoint 照合の値" },
  "エラー": { "invalid_argument": "validate_contract_spec と同じ条件" },
  "副作用": {}
}
*/
CheckpointCompatibility to_checkpoint_compatibility(const TrainerContractSpec& spec);

/*
{
  "責務": { "validation_mse": "学習器の予測を、検証用の学習1件群の教師値に対して平均二乗誤差で評価する" },
  "処理": ["空でないことを検査する", "各 record を validate_training_record で検査する",
           "predict の予測と teacher_target の差の二乗を平均する"],
  "引数": { "trainer": "評価する学習器", "records": "検証用の学習1件群（空不可）" },
  "戻り値": { "mse": "平均二乗誤差（有限値）" },
  "エラー": { "invalid_argument": "records が空、または契約を満たさない場合" },
  "副作用": {},
  "補足": ["学習データと検証データを分けるのは呼び出し側の責務。学習には使わないこと"]
}
*/
double validation_mse(const Trainer& trainer, const std::vector<TrainingRecord>& records);

} /* namespace kadoka::training */
