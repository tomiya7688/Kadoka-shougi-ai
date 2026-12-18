#include "kadoka/tree_training/recipe_link.hpp"

#include "kadoka/dataset/dataset_transformer.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>

namespace kadoka::tree_training {

namespace {

// {
//   責務: [checked_weight: Recipe の1つの重みを検証して返す],
//   処理: [1: 有限かつ0以上か確かめる] [2: 満たさなければ例外にする],
//   引数: [value: 重み] [name: 表示用のキー名],
//   戻り値: [value: 検証済みの重み],
//   副作用: [なし],
//   エラー: [負・非有限は invalid_argument]
// }
double checked_weight(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(std::string("recipe source weight must be finite and non-negative: ") + name);
    return value;
}

} // namespace

SourceWeights source_weights_from_recipe(const kadoka::shogi::training::TrainingSourceWeights& weights) {
    SourceWeights result{};
    result[static_cast<std::size_t>(DataSource::Self)] = checked_weight(weights.self, "self");
    result[static_cast<std::size_t>(DataSource::League)] = checked_weight(weights.league, "league");
    result[static_cast<std::size_t>(DataSource::External)] = checked_weight(weights.external, "external");
    // Recipe の human は木の人間棋譜（human_kifu）に対応する（TRAINING_RECIPE_V1）。
    result[static_cast<std::size_t>(DataSource::HumanKifu)] = checked_weight(weights.human, "human");
    result[static_cast<std::size_t>(DataSource::ImportedModel)] =
        checked_weight(weights.imported_model, "imported_model");
    return result;
}

std::string make_negai_recipe_json(const std::vector<kadoka::shogi::training::DatasetRecipeWeight>& datasets,
                                   const kadoka::shogi::training::TrainingSourceWeights& sources,
                                   std::string_view effective_config_json, std::uint64_t champion_generation) {
    kadoka::shogi::training::OfficialTrainingRecipe recipe{};
    recipe.datasets = datasets;
    recipe.source_weights = sources;
    recipe.architecture_id = "TunedTreeModel";
    recipe.architecture_version = "1";
    recipe.effective_config_json = std::string(effective_config_json);
    recipe.config_hash = "sha256:" + kadoka::dataset::sha256_hex(effective_config_json);
    recipe.champion_generation = champion_generation;
    const std::string json = kadoka::shogi::training::serialize_training_recipe(recipe);
    // 書き出す前に読み戻して検証する（不正な Recipe を配布物に入れない）。
    (void)kadoka::shogi::training::deserialize_training_recipe(json);
    return json;
}

} // namespace kadoka::tree_training
