#include "kadoka/ant_colony/food_map.hpp"

#include <stdexcept>
#include <utility>

namespace kadoka::ant_colony {

/*
{
  "責務": "合法手キーの一覧から餌IDへの全単射を作る",
  "引数": { "move_keys": "合法手キーの一覧。順序が餌IDの順序になる" },
  "処理": ["1: 空を拒否する", "2: 添字を餌IDとして索引を作る", "3: 同じキーが既にあれば拒否する"],
  "エラー": "空または重複で std::invalid_argument"
}
*/
FoodMap::FoodMap(std::vector<std::string> move_keys) : keys_(std::move(move_keys)) {
    if (keys_.empty()) {
        throw std::invalid_argument("FoodMap: 合法手が空です");
    }
    index_.reserve(keys_.size());
    for (FoodId food = 0; food < keys_.size(); ++food) {
        const auto [it, inserted] = index_.emplace(keys_[food], food);
        if (!inserted) {
            throw std::invalid_argument("FoodMap: 同じ合法手キーが重複しています");
        }
    }
}

/*
{
  "責務": "割り当てた餌の数を返す",
  "戻り値": { "count": "餌の数" }
}
*/
std::size_t FoodMap::food_count() const noexcept {
    return keys_.size();
}

/*
{
  "責務": "餌IDから合法手キーを引く",
  "引数": { "food": "餌ID" },
  "戻り値": { "move_key": "合法手キーへの参照" },
  "エラー": "範囲外で std::out_of_range"
}
*/
const std::string& FoodMap::move_key_of(FoodId food) const {
    if (food >= keys_.size()) {
        throw std::out_of_range("FoodMap: 餌IDが範囲外です");
    }
    return keys_[food];
}

/*
{
  "責務": "合法手キーから餌IDを引く",
  "引数": { "move_key": "合法手キー" },
  "戻り値": { "food": "餌ID。無ければ std::nullopt" }
}
*/
std::optional<FoodId> FoodMap::food_id_of(const std::string& move_key) const {
    const auto it = index_.find(move_key);
    if (it == index_.end()) {
        return std::nullopt;
    }
    return it->second;
}

} // namespace kadoka::ant_colony
