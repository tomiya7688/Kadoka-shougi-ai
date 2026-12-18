#pragma once

/* {
  "責務": { "つめるやつの Dataset Recipe と Registry 登録（#194）": "正・負の教師データだけを使う recipe を作り、Dataset Registry に登録する metadata を作る" },
  "依存": ["kadoka_shogi_training_recipe（DatasetRecipeWeight）", "kadoka_shogi_dataset_registry（DatasetMetadata）"],
  "補足": [
    "未確定（Unknown）の局面は recipe に入れない。未確定を負例にしないため、recipe の検査で拒否する",
    "dataset_id は tsumeru_positive（証明済みの詰み）と tsumeru_negative（王手限定で不詰）だけ",
    "重みは比較実験の前の仮の値（#194）。学習の効果は未測定"
  ]
} */

#include "kadoka/dataset/dataset_registry.hpp"
#include "kadoka/training/training_recipe.hpp"

#include <string>
#include <vector>

namespace kadoka::tsumeru {

/* {
  "責務": { "kTsumeruPositiveDatasetId": "証明済みの詰み（Positive）の Dataset ID" },
  "補足": ["dataset_registry の ID 規則（小文字英数字・_・-）に従う"]
} */
inline const std::string kTsumeruPositiveDatasetId = "tsumeru_positive";

/* {
  "責務": { "kTsumeruNegativeDatasetId": "王手限定で不詰（Negative）の Dataset ID" },
  "補足": ["負例は王手限定の探索での不詰であり、一般の不詰ではない"]
} */
inline const std::string kTsumeruNegativeDatasetId = "tsumeru_negative";

/* {
  "責務": { "default_tsumeru_recipe": "正例と負例の重みを持つ既定の Dataset Recipe を作る（重みは仮の値 #194）" },
  "処理": ["正例の重みを 1.0、負例の重みを 0.5 にした2要素を返す"],
  "引数": {},
  "戻り値": { "recipe": "Dataset Recipe の重み列" },
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::vector<shogi::training::DatasetRecipeWeight> default_tsumeru_recipe();

/* {
  "責務": { "validate_tsumeru_recipe": "つめるやつの Dataset Recipe を検査する" },
  "処理": [
    "dataset_id が正例・負例の ID だけかを確かめる（未確定の ID は拒否）",
    "重みが有限で 0 以上か、全部 0 でないかを確かめる"
  ],
  "引数": { "recipe": "検査する Dataset Recipe の重み列" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "未知の ID、負・非有限の重み、全て0のいずれか" }
} */
void validate_tsumeru_recipe(const std::vector<shogi::training::DatasetRecipeWeight>& recipe);

/* {
  "責務": { "make_tsumeru_dataset_metadata": "つめるやつの教師データを Dataset Registry に登録する metadata を作る" },
  "処理": [
    "source_type を self_play、生成モデルを tsumeru と版 tsumeru-v1 にする",
    "license は Apache-2.0 とし、役割と作成日時を引数どおりに入れる"
  ],
  "引数": {
    "dataset_id": "登録する ID（tsumeru_positive または tsumeru_negative）",
    "role": "用途",
    "created_at": "秒精度の UTC 日時 YYYY-MM-DDTHH:MM:SSZ"
  },
  "戻り値": { "metadata": "登録する metadata" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "dataset_id が正例・負例のどちらでもない" }
} */
[[nodiscard]] dataset::DatasetMetadata
make_tsumeru_dataset_metadata(const std::string& dataset_id, dataset::DatasetRole role, const std::string& created_at);

} // namespace kadoka::tsumeru
