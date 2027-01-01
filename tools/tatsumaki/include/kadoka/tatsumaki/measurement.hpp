#pragma once

// たつまき（Issue #337）の A/B 計測で使う統計の純粋関数を定義する。
// 決着した対局の勝敗だけから、片側の符号検定（二項検定）の p 値を求める。千日手や未決着は数えない。

#include <cstdint>

namespace kadoka::shogi::tatsumaki {

/*
{
  "責務": { "sign_test_p_value": "決着した対局の勝ち数と負け数から、片側の符号検定の p 値（勝ちが偶然以上に多い確率）を返す" },
  "処理": [
    "n = wins + losses とし、P(X >= wins) を 2 項分布（n、確率 1/2）の裾として求める",
    "二項係数は対数の階乗（lgamma）で求め、桁あふれを避ける",
    "n が 0 なら検定できないため 1.0 を返す"
  ],
  "引数": {
    "wins": "たつまき（検定したい側）の勝ち数",
    "losses": "相手の勝ち数（引き分け・未決着は含めない）"
  },
  "戻り値": { "p_value": "0 以上 1 以下の片側 p 値。0.5 以下なら勝ちが多い傾向" },
  "補足": [
    "有意水準（例 0.05）は #337 の採用条件として実測後に定義する。この関数は判定の材料だけを返す",
    "件数が少ない時は p 値の差が小さいため、局数を増やして計測する前提"
  ]
}
*/
[[nodiscard]] double sign_test_p_value(std::uint64_t wins, std::uint64_t losses);

} // namespace kadoka::shogi::tatsumaki
