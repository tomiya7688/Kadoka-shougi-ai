#pragma once

#include "kadoka/training/training_recipe.hpp"

#include <map>
#include <string>
#include <vector>

namespace kadoka::shogi::training {

// {
//   責務: [katai_categories: かたいやつ用dataset区分名（blunder/punished/king_safety/collapse）を返す]
//   戻り値: [区分名の一覧]
// }
[[nodiscard]] const std::vector<std::string>& katai_categories();

// {
//   責務: [default_katai_recipe: かたいやつ用の既定Dataset Recipe重みを返す]
//   処理: [4区分それぞれに既定重みを割り当てたDatasetRecipeWeight列を作る]
//   戻り値: [区分順のDatasetRecipeWeight一覧。dataset_idは区分名]
// }
[[nodiscard]] std::vector<DatasetRecipeWeight> default_katai_recipe();

// {
//   責務: [validate_katai_recipe: かたいやつ用recipeの区分名と重みを検証する]
//   引数: [recipe: 検証対象]
//   戻り値: [void]
//   エラー: [未知の区分名・重みが負または非有限・全て0ならinvalid_argument]
// }
void validate_katai_recipe(const std::vector<DatasetRecipeWeight>& recipe);

// {
//   責務: [configure_katai_recipe: 既定recipeに区分ごとの重み上書きを適用した新recipeを返す]
//   処理: [既定recipeを複製し、上書きを検証した上で反映する。元の既定は変えない]
//   引数: [overrides: 区分名から新しい重みへの対応]
//   戻り値: [上書き後のrecipe]
//   エラー: [未知の区分名・負の重み・全て0ならinvalid_argument]
// }
[[nodiscard]] std::vector<DatasetRecipeWeight> configure_katai_recipe(const std::map<std::string, double>& overrides);

} // namespace kadoka::shogi::training
