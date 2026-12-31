#pragma once

// たつまき（Issue #337）の学習済み分岐方策。領域から外れた後の局面ごとに、指し手の勝敗の数を保持する。
// 学習は learning.hpp の fit_branch_policy が行う。Engine は安全下限の内の加点としてだけ使う。

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <map>
#include <string>
#include <string_view>

namespace kadoka::shogi::tatsumaki {

/*
{
  "責務": { "position_key": "局面の識別子（盤面・持ち駒・手番）を返す。手数は含めない" },
  "処理": ["to_sfen の先頭 3 項目（盤面・手番・持ち駒）を使う"],
  "引数": { "position": "識別する局面" },
  "戻り値": { "key": "局面の識別子" }
}
*/
[[nodiscard]] std::string position_key(const Position& position);

/*
{
  "責務": { "MoveRecord": "1つの局面で1つの指し手を選んだ対局の勝敗の数を保持する" },
  "フィールド": { "wins": "指した側が勝った数", "losses": "指した側が負けた数" }
}
*/
struct MoveRecord {
    std::size_t wins{0};
    std::size_t losses{0};
};

/*
{
  "責務": { "BranchPolicy": "局面と指し手ごとの勝敗の数から、学習済みの分岐方策の値を返す" },
  "処理": ["add で勝敗を足し、value で平滑化した勝率の超過分を返す", "serialize と parse で世代ごとの保存と読み込みを行う"],
  "フィールド": { "table_": "局面の識別子 → 指し手の USI → 勝敗の数", "min_visits_": "値を返すのに必要な対局数（#337 暫定）" },
  "補足": ["生成棋譜を絶対正解としないため、対局数が少ない手と勝率が半分以下の手は 0 にする"]
}
*/
class BranchPolicy {
  public:
    /*
    {
      "責務": { "BranchPolicy": "値を返すのに必要な対局数を受けて空の方策を作る" },
      "引数": { "min_visits": "必要な対局数（1 以上、既定 2 は #337 の暫定値）" },
      "エラー": { "std::invalid_argument": "0" }
    }
    */
    explicit BranchPolicy(std::size_t min_visits = 2); // #337 暫定

    /*
    {
      "責務": { "add": "1 局の結果を局面と指し手へ足す" },
      "引数": { "key": "局面の識別子", "usi": "指し手", "won": "指した側が勝ったか" },
      "エラー": { "std::invalid_argument": "key か usi が空、またはタブか改行を含む" }
    }
    */
    void add(const std::string& key, const std::string& usi, bool won);

    /*
    {
      "責務": { "value": "局面の指し手の学習値を返す" },
      "処理": ["平滑化勝率 (勝ち+1)/(対局数+2) の 0.5 からの超過を 2 倍して 0〜1 にする"],
      "引数": { "key": "局面の識別子", "usi": "指し手" },
      "戻り値": { "value": "0 以上 1 未満。未登録・対局数不足・勝率が半分以下は 0" }
    }
    */
    [[nodiscard]] double value(const std::string& key, const std::string& usi) const;

    /*
    {
      "責務": { "size": "登録した（局面・指し手）の組の数を返す" },
      "戻り値": { "size": "組の数" }
    }
    */
    [[nodiscard]] std::size_t size() const;

    /*
    {
      "責務": { "serialize": "方策を TSV（局面・指し手・勝ち・負け）にする" },
      "戻り値": { "text": "鍵の順に並べた TSV。同じ内容なら同じ文字列" }
    }
    */
    [[nodiscard]] std::string serialize() const;

    /*
    {
      "責務": { "parse": "serialize の TSV から方策を読む" },
      "引数": { "text": "TSV", "min_visits": "値を返すのに必要な対局数" },
      "戻り値": { "policy": "読んだ方策" },
      "エラー": { "std::invalid_argument": "項目数・数値・重複・空の項目の違反" }
    }
    */
    [[nodiscard]] static BranchPolicy parse(std::string_view text, std::size_t min_visits = 2); // #337 暫定

  private:
    std::map<std::string, std::map<std::string, MoveRecord>> table_;
    std::size_t min_visits_;
};

} // namespace kadoka::shogi::tatsumaki
