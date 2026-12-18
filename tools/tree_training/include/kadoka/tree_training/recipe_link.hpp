#pragma once

// {
//   責務: [Recipe（#14 の source_weights）と木のデータ源別統計（#197）を対応づけ、Recipe ごとのデータ源の見え方を作る],
//   依存: [kadoka_shogi_training_recipe の TrainingSourceWeights、kadoka_shogi_tree_training の SourceWeights]
// }

#include "kadoka/training/training_recipe.hpp"
#include "kadoka/tree_training/source_stats.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::tree_training {

// {
//   責務: [source_weights_from_recipe: Recipe の source_weights を、木のデータ源の重み（5種）へ写す],
//   処理: [1: 各重みが有限で0以上か検証する] [2: self・league・external・human（木では human_kifu）・imported_model を対応づける] [3: DataSource の添字に並べる],
//   引数: [weights: Recipe の source_weights],
//   戻り値: [weights: 木のデータ源の重み（DataSource の添字順）],
//   副作用: [なし],
//   エラー: [負・非有限の重みは invalid_argument]
//   補足: [Recipe の human は木の human_kifu と同じ区分（TRAINING_RECIPE_V1 の決定）]
// }
[[nodiscard]] SourceWeights source_weights_from_recipe(const kadoka::shogi::training::TrainingSourceWeights& weights);

// {
//   責務: [make_negai_recipe_json: 願いの大樹の Recipe 全体を、検証済みの JSON 文字列として作る（配布物の training_recipe.json に入れる）],
//   処理: [1: effective_config_json の SHA-256 を config_hash（sha256: 接頭辞）にする] [2: 固定の architecture_id（TunedTreeModel）と版を入れる] [3: serialize_training_recipe で JSON にし、読み戻して検証する],
//   引数: [datasets: 使用 dataset と重み] [sources: Recipe の source_weights（合計1）] [effective_config_json: 正準な有効設定 JSON] [champion_generation: 世代番号],
//   戻り値: [json: Recipe 全体の JSON 文字列],
//   副作用: [なし],
//   エラー: [Recipe として不正なら invalid_argument（重み・dataset・設定の不備）]
//   補足: [architecture_id は TunedTreeModel、版は 1 に固定する（#197）]
// }
[[nodiscard]] std::string
make_negai_recipe_json(const std::vector<kadoka::shogi::training::DatasetRecipeWeight>& datasets,
                       const kadoka::shogi::training::TrainingSourceWeights& sources,
                       std::string_view effective_config_json, std::uint64_t champion_generation);

} // namespace kadoka::tree_training
