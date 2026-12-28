#pragma once
#include "kadoka/tree/base_model.hpp"

#include <string>

namespace kadoka::shogi::tree {

/*
{
  "責務": {"ShogiTreeGame": "Core の将棋規則（合法手・詰み・千日手・連続王手）を TreeGame にする"},
  "フィールド": {"initial_sfen_": "開始局面（空なら平手）"}
}
*/
class ShogiTreeGame final : public TreeGame {
  public:
    /* {"責務": {"ShogiTreeGame": "開始局面を指定する"}, "引数": {"initial_sfen": "SFEN。空なら平手"}} */
    explicit ShogiTreeGame(std::string initial_sfen = {});
    /* {"責務": {"legal_moves": "USI表記の合法手を返す"}, "引数": {"line": "着手列"}, "戻り値": ["合法手"]} */
    [[nodiscard]] std::vector<std::string> legal_moves(const Line& line) const override;
    /* {"責務": {"outcome": "詰み・千日手を手番側の結果にする"}, "引数": {"line": "着手列"}, "戻り値": ["結果かnullopt"]} */
    [[nodiscard]] std::optional<int> outcome(const Line& line) const override;
    /* {"責務": {"position_key": "手数を除くSFENを返す"}, "引数": {"line": "着手列"}, "戻り値": ["識別子"]} */
    [[nodiscard]] std::string position_key(const Line& line) const override;

  private:
    std::string initial_sfen_;
};

} /* namespace kadoka::shogi::tree */
