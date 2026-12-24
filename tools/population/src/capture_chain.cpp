#include "kadoka/population/capture_chain.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::population {

/* {
  "責務": "capture_chain_length: 手番側から始まる捕獲の最長の連鎖の長さを返す",
  "処理": ["1: max_plies が1以上か確かめる", "2: 取る手を全て試し、取った後の局面の連鎖と合わせて最長を求める", "3: max_plies に達したら打ち切る"],
  "引数": {"position": "数える局面（変更しない）", "max_plies": "数える上限（手数）"},
  "戻り値": "連鎖の長さ（取る手が無ければ0）",
  "副作用": "なし",
  "エラー": "max_plies が1未満なら std::invalid_argument"
} */
int capture_chain_length(const shogi::Position& position, int max_plies) {
    if (max_plies < 1)
        throw std::invalid_argument("max_plies must be 1 or more");
    int best = 0;
    for (const auto& move : shogi::generate_legal_moves(position)) {
        if (position.at(move.to).empty())
            continue;
        int rest = 0;
        if (max_plies > 1)
            rest = capture_chain_length(position.after_move(move), max_plies - 1);
        best = std::max(best, 1 + rest);
    }
    return best;
}

} // namespace kadoka::population
