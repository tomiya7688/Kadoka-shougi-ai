#include "kadoka/search_family/searcher.hpp"

#include <stdexcept>

namespace kadoka::search_family {

// {
//   責務: [validate_settings: 共通設定の値域を検査し、不正なら例外を投げる],
//   処理: [1: max_depth が1以上か確かめる] [2: node_limit が1以上か確かめる] [3: time_limit_ms が指定されていれば1以上か確かめる],
//   引数: [settings: 検査する設定],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [値域外なら invalid_argument]
// }
void validate_settings(const SearchSettings& settings) {
    if (settings.max_depth < 1)
        throw std::invalid_argument("max_depth must be 1 or more");
    if (settings.budget.node_limit < 1)
        throw std::invalid_argument("node_limit must be 1 or more");
    if (settings.budget.time_limit_ms.has_value() && *settings.budget.time_limit_ms < 1)
        throw std::invalid_argument("time_limit_ms must be 1 or more when set");
}

} // namespace kadoka::search_family
