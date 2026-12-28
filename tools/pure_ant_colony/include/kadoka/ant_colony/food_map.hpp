#pragma once

/*
{
  "責務": "合法手の識別子と餌IDを1対1に対応させる（Issue #324）。アリは餌IDしか見ず、盤面ルールには依存しない",
  "依存": ["標準ライブラリのみ"]
}
*/

#include <cstddef>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace kadoka::ant_colony {

/*
{
  "責務": { "FoodId": "餌の識別子。合法手一覧の添字と同じ値で、0からfood_count()-1までの連番" }
}
*/
using FoodId = std::size_t;

/*
{
  "責務": { "FoodMap": "合法手キーと餌IDの全単射を保持する。餌IDは入力順の添字で決まり、同じ入力なら同じ対応になる" },
  "フィールド": {
    "keys_": "餌IDの順に並んだ合法手キー。添字が餌IDになる",
    "index_": "合法手キーから餌IDを引く表。keys_ と常に一致する"
  },
  "補足": [
    "キーは呼び出し側が Core の合法手から作る（Core adapter は #383 の担当で、この層には含めない）",
    "同じ合法手が2回現れると全単射にならないため、コンストラクタで拒否する"
  ]
}
*/
class FoodMap {
  public:
    /*
    {
      "責務": { "FoodMap(move_keys)": "合法手キーの一覧から餌IDを割り当てる" },
      "引数": { "move_keys": "合法手キーの一覧。順序がそのまま餌IDの順序になる。空や重複は不可" },
      "処理": ["1: 空でないことを確かめる", "2: 添字を餌IDとして表を作る", "3: 重複があれば拒否する"],
      "エラー": "move_keys が空、または同じキーを含む場合は std::invalid_argument を送出する"
    }
    */
    explicit FoodMap(std::vector<std::string> move_keys);

    /*
    {
      "責務": { "food_count": "割り当てた餌の数を返す" },
      "戻り値": { "count": "餌の数。合法手の数と同じ（1以上）" }
    }
    */
    std::size_t food_count() const noexcept;

    /*
    {
      "責務": { "move_key_of": "餌IDに対応する合法手キーを返す" },
      "引数": { "food": "餌ID（0以上 food_count() 未満）" },
      "戻り値": { "move_key": "餌IDに対応する合法手キーへの参照" },
      "エラー": "範囲外の餌IDは std::out_of_range を送出する"
    }
    */
    const std::string& move_key_of(FoodId food) const;

    /*
    {
      "責務": { "food_id_of": "合法手キーに対応する餌IDを返す" },
      "引数": { "move_key": "調べる合法手キー" },
      "戻り値": { "food": "対応する餌ID。一覧に無ければ std::nullopt" }
    }
    */
    std::optional<FoodId> food_id_of(const std::string& move_key) const;

  private:
    std::vector<std::string> keys_;
    std::unordered_map<std::string, FoodId> index_;
};

} // namespace kadoka::ant_colony
