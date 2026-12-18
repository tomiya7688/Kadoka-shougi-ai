#include "kadoka/tsumeru/tsumeru_dataset.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::tsumeru {

/* {
  "責務": { "default_tsumeru_recipe": "正例と負例の重みを持つ既定の Dataset Recipe を作る（重みは仮の値 #194）" },
  "処理": ["正例の重みを 1.0、負例の重みを 0.5 にした2要素を返す"],
  "引数": {},
  "戻り値": { "recipe": "Dataset Recipe の重み列" },
  "副作用": "なし",
  "エラー": "なし"
} */
std::vector<shogi::training::DatasetRecipeWeight> default_tsumeru_recipe() {
    // 重みの仮の値（#194）。負例は王手限定の不詰なので、正例より低くする
    return {
        shogi::training::DatasetRecipeWeight{kTsumeruPositiveDatasetId, "v1", 1.0},
        shogi::training::DatasetRecipeWeight{kTsumeruNegativeDatasetId, "v1", 0.5},
    };
}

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
void validate_tsumeru_recipe(const std::vector<shogi::training::DatasetRecipeWeight>& recipe) {
    double total = 0.0;
    for (const shogi::training::DatasetRecipeWeight& entry : recipe) {
        if (entry.dataset_id != kTsumeruPositiveDatasetId && entry.dataset_id != kTsumeruNegativeDatasetId) {
            throw std::invalid_argument("tsumeru recipe allows only positive or negative datasets");
        }
        if (!std::isfinite(entry.weight) || entry.weight < 0.0) {
            throw std::invalid_argument("tsumeru recipe weight must be finite and non-negative");
        }
        total += entry.weight;
    }
    if (total <= 0.0) {
        throw std::invalid_argument("tsumeru recipe weights must not all be zero");
    }
}

/* {
  "責務": { "make_tsumeru_dataset_metadata": "つめるやつの教師データを Dataset Registry に登録する metadata を作る" },
  "処理": [
    "dataset_id が正例・負例のどちらかを確かめる",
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
dataset::DatasetMetadata make_tsumeru_dataset_metadata(const std::string& dataset_id, const dataset::DatasetRole role,
                                                       const std::string& created_at) {
    if (dataset_id != kTsumeruPositiveDatasetId && dataset_id != kTsumeruNegativeDatasetId) {
        throw std::invalid_argument("tsumeru dataset id must be positive or negative");
    }
    dataset::DatasetMetadata metadata;
    metadata.dataset_id = dataset_id;
    metadata.source_type = "self_play";
    metadata.generator_model_id = "tsumeru";
    metadata.generator_model_version = "tsumeru-v1";
    metadata.created_at = created_at;
    metadata.license = "Apache-2.0";
    metadata.role = role;
    return metadata;
}

} // namespace kadoka::tsumeru
