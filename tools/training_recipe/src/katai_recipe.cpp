#include "kadoka/training/katai_recipe.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::shogi::training {

// {
//   責務: [katai_categories: かたいやつ用dataset区分名を返す]
//   戻り値: [区分名の一覧]
// }
const std::vector<std::string>& katai_categories() {
    static const std::vector<std::string> categories{"blunder", "punished", "king_safety", "collapse"};
    return categories;
}

// {
//   責務: [default_katai_recipe: かたいやつ用の既定Dataset Recipe重みを返す]
//   処理: [4区分に既定重みを割り当てる]
//   戻り値: [区分順のDatasetRecipeWeight一覧]
// }
std::vector<DatasetRecipeWeight> default_katai_recipe() {
    std::vector<DatasetRecipeWeight> recipe;
    // 仮の値: #70（blunder/punishedを重めにした設計上の仮重み。実測で調整する）
    const double default_weights[] = {2.0, 2.0, 1.0, 1.0}; // 仮の値: #70
    const auto& categories = katai_categories();
    for (std::size_t i = 0; i < categories.size(); ++i)
        recipe.push_back(DatasetRecipeWeight{categories[i], "draft-1", default_weights[i]});
    return recipe;
}

// {
//   責務: [validate_katai_recipe: かたいやつ用recipeの区分名と重みを検証する]
//   引数: [recipe: 検証対象]
//   戻り値: [void]
//   エラー: [未知の区分名・負または非有限の重み・全て0でinvalid_argument]
// }
void validate_katai_recipe(const std::vector<DatasetRecipeWeight>& recipe) {
    const auto& categories = katai_categories();
    double total = 0.0;
    for (const auto& item : recipe) {
        if (std::find(categories.begin(), categories.end(), item.dataset_id) == categories.end())
            throw std::invalid_argument("unknown katai category: " + item.dataset_id);
        if (!std::isfinite(item.weight) || item.weight < 0.0)
            throw std::invalid_argument("katai weight must be finite and non-negative: " + item.dataset_id);
        total += item.weight;
    }
    if (!(total > 0.0))
        throw std::invalid_argument("katai weights must not be all zero");
}

// {
//   責務: [configure_katai_recipe: 既定recipeに重み上書きを適用した新recipeを返す]
//   処理: [既定を複製し、未知区分を拒否して上書きし、全体を検証する]
//   引数: [overrides: 区分名から新しい重みへの対応]
//   戻り値: [上書き後のrecipe]
//   エラー: [不正入力でinvalid_argument]
// }
std::vector<DatasetRecipeWeight> configure_katai_recipe(const std::map<std::string, double>& overrides) {
    auto recipe = default_katai_recipe();
    for (const auto& [category, weight] : overrides) {
        auto found = std::find_if(recipe.begin(), recipe.end(),
                                  [&](const DatasetRecipeWeight& item) { return item.dataset_id == category; });
        if (found == recipe.end())
            throw std::invalid_argument("unknown katai category: " + category);
        found->weight = weight;
    }
    validate_katai_recipe(recipe);
    return recipe;
}

} // namespace kadoka::shogi::training
