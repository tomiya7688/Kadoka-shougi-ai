#pragma once

#include "kadoka/ai_package/preset_manifest.hpp"
#include "kadoka/preset_checkpoint/preset_checkpoint_store.hpp"
#include "kadoka/trainer_v1/trainer_v1.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

namespace kadoka::shogi::preset_training {

/*
{
  "責務": {
    "PresetTrainingResult": "Preset の学習テンプレートを1回実行した結果を保持する"
  },
  "フィールド": {
    "checkpoint": "保存した checkpoint のパス",
    "added": "今回取り込んだ sample の件数",
    "total": "学習器が取り込んだ sample の総数（前回までの分を含む）"
  }
}
*/
struct PresetTrainingResult {
    std::filesystem::path checkpoint{};
    std::size_t added{0};
    std::uint64_t total{0};
};

/*
{
  "責務": {
    "run_preset_training": "trainable な Preset の学習テンプレートを、既存の Trainer v1 の入口で1回実行し、Preset checkpoint として保存する"
  },
  "処理": [
    "manifest の learning が trainable であることを確認する（none と fixed は拒否する）",
    "dataset_version が空でないことを確認する",
    "store.load() で前回の checkpoint があれば load_trainer_checkpoint で復元し、無ければ空の学習器を作る",
    "add_json_lines で sample ファイルを取り込む（不正行なら何も取り込まれない）",
    "今回の取り込みが0件なら拒否する（同じ内容の checkpoint を重ねて保存しない）",
    "build_trainer_checkpoint_state で学習状態を作り、store.save で Preset 記録と共に保存する"
  ],
  "引数": {
    "manifest": "学習する Preset の manifest（store の manifest と同じもの）",
    "store": "保存先の Preset checkpoint store（config_hash は training_config_hash(mode) と一致させる）",
    "samples": "学習に使う JSON Lines の sample ファイル",
    "mode": "統計の key の作り方（Trainer v1 の KeyMode）",
    "dataset_version": "学習に使う dataset の版（空不可。前回の checkpoint と一致が必要）"
  },
  "戻り値": {
    "result": "保存した checkpoint、今回の件数、総数"
  },
  "副作用": {
    "checkpoint": "store の系統へ checkpoint と Preset 記録を書く",
    "ファイル": "samples を読むのみ"
  },
  "エラー": {
    "std::invalid_argument": "learning が trainable でない、dataset_version が空、取り込み件数が0、sample の不正",
    "std::runtime_error": "前回 checkpoint の破損・設定や dataset の不一致（Trainer v1 の load と同じ）",
    "PresetCheckpointError": "store の拒否（Preset 記録の不一致など）"
  },
  "補足": [
    "学習器は Trainer v1 の統計集計であり、Preset ごとの専用学習器（例: MCTS の学習）は含まない。対応は手法ごとの Issue で追加する（#302）"
  ]
}
*/
[[nodiscard]] PresetTrainingResult run_preset_training(const kadoka::shogi::ai_package::PresetManifest& manifest,
                                                       kadoka::shogi::preset_checkpoint::PresetCheckpointStore& store,
                                                       const std::filesystem::path& samples,
                                                       kadoka::trainer_v1::KeyMode mode,
                                                       const std::string& dataset_version);

} // namespace kadoka::shogi::preset_training
