#pragma once

#include "kadoka/official/generation_runner.hpp"

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>

namespace kadoka::official {

/*
{
  "責務": {
    "kTrainerPeriodicKeep": "trainer_v1 の checkpoint 保存で保持する周期保存の世代数"
  },
  "補足": "学習の保存先は latest pointer を基準にするため、周期保存は最小限の3件とします。"
}
*/
inline constexpr std::size_t kTrainerPeriodicKeep = 3;

/*
{
  "責務": {
    "make_trainer_v1_train_hook": "既存の trainer_v1 を使い、データセット参照（JSON Lines のパス）から学習して checkpoint の識別子を返す train フックを作る"
  },
  "処理": [
    "dataset_ref を JSON Lines のパスとして読み、sample を trainer_v1 へ検査付きで取り込む",
    "取り込みが0件なら失敗として例外を送出する",
    "統計を checkpoint_dir の CheckpointManager で latest として保存し、その保存先を識別子とする"
  ],
  "引数": {
    "checkpoint_dir": "checkpoint の保存先directory"
  },
  "戻り値": {
    "hook": "RunnerHooks::train に渡せる関数"
  },
  "副作用": [
    "checkpoint_dir に checkpoint を作成し、latest pointer を更新する"
  ],
  "エラー": {
    "std::invalid_argument": "dataset_ref が空、または sample の内容が不正な場合",
    "std::runtime_error": "取り込み件数が0件の場合",
    "std::filesystem::filesystem_error": "データを開けない、または保存できない場合"
  }
}
*/
[[nodiscard]] std::function<std::string(const GenerationContext&, const std::string&)>
make_trainer_v1_train_hook(const std::filesystem::path& checkpoint_dir);

} // namespace kadoka::official
