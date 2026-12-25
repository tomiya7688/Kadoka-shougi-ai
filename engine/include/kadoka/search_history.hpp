#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi {

/*
{
  "責務": { "SearchHistory": "対局の正本の局面列（canonical history）を所有し、探索へ読み取り専用で渡す" },
  "処理": [
    "初期局面を先頭に持ち、append で accepted legal move 後の局面を末尾へ足す",
    "view で SearchHistoryView を作り、request で SearchRequest を作る",
    "局面列の変更は append だけで行い、探索側には const な参照しか渡さない"
  ],
  "フィールド": {
    "positions_": "初期局面から末尾（現在局面）までの時系列の局面列"
  },
  "副作用": { "positions_": "append の呼び出しで末尾が増える。view と request が指す要素は、append の後に無効になりうる" },
  "エラー": { "なし": "append は検査しない。合法手の結果だけを渡すのは呼び出し側の責務" },
  "補足": [
    "Runtime の型名と配置の判断（#217）: 履歴の所有者は engine 層に置く。USI など tools 側から使えるよう、runtime には依存しない",
    "探索は履歴を書き換えられない。request の寿命は、この SearchHistory の寿命と append を行わない期間に限る"
  ]
}
*/
class SearchHistory {
  public:
    /*
    {
      "責務": { "SearchHistory": "初期局面だけを持つ履歴を作る" },
      "引数": { "initial": "対局の初期局面（履歴の先頭）" },
      "副作用": { "positions_": "初期局面を1つ入れる" }
    }
    */
    explicit SearchHistory(Position initial);

    /*
    {
      "責務": { "append": "accepted legal move の後の局面を履歴の末尾へ足す" },
      "処理": ["局面を末尾へ複製して追加する"],
      "引数": { "position": "直前の末尾から合法手を1手指した後の局面" },
      "副作用": { "positions_": "末尾が1つ増える。以前に取った view と request は無効になりうる" },
      "補足": ["合法性は検査しない（呼び出し側が accepted legal move だけを渡す）"]
    }
    */
    void append(const Position& position);

    /*
    {
      "責務": { "size": "履歴に含まれる局面の数を返す" },
      "戻り値": { "size": "初期局面から現在局面までの局面数（1以上）" }
    }
    */
    [[nodiscard]] std::size_t size() const noexcept;

    /*
    {
      "責務": { "current": "現在局面（履歴の末尾）を返す" },
      "戻り値": { "position": "末尾の局面への const 参照" }
    }
    */
    [[nodiscard]] const Position& current() const noexcept;

    /*
    {
      "責務": { "view": "探索へ渡す読み取り専用の履歴ビューを作る" },
      "処理": ["局面列全体の span を SearchHistoryView に入れる"],
      "戻り値": { "history": "時系列の局面列の読み取りビュー。寿命はこの履歴に従う" }
    }
    */
    [[nodiscard]] SearchHistoryView view() const noexcept;

    /*
    {
      "責務": { "request": "現在局面と制限と履歴を束ねた探索要求を作る" },
      "処理": ["現在局面の参照、制限、view の結果を SearchRequest にまとめる"],
      "引数": { "limits": "探索の時間・ノード・深さの制限" },
      "戻り値": { "request": "Engine::search(const SearchRequest&) へ渡せる要求" },
      "副作用": { "なし": "履歴は変えない。戻り値は append まで有効" }
    }
    */
    [[nodiscard]] SearchRequest request(const SearchLimits& limits) const noexcept;

  private:
    std::vector<Position> positions_{};
};

/*
{
  "責務": { "build_search_history": "初期局面と USI の指し手列から、各手の後の局面を並べた履歴を作る" },
  "処理": [
    "初期局面を履歴の先頭に入れる",
    "各手を move_from_usi で現在局面の合法手に変換する",
    "変換できた手を after_move で適用し、その結果を append する",
    "途中で合法でない手があれば、履歴を作らずに nullopt を返す"
  ],
  "引数": {
    "initial": "moves の前の局面（startpos または sfen の局面）",
    "usi_moves": "position コマンドの moves の後ろの語の列（各要素は USI の指し手）"
  },
  "戻り値": { "history": "作れた履歴。末尾が指し手列を適用した後の局面。不正な手があれば nullopt" },
  "補足": [
    "USI の position ... moves ... から canonical history を復元する（#217 の第3段階）",
    "千日手の判定は行わない。履歴の供給だけを担う"
  ]
}
*/
[[nodiscard]] std::optional<SearchHistory> build_search_history(const Position& initial,
                                                                std::span<const std::string> usi_moves);

} // namespace kadoka::shogi
