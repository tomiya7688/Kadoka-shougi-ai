#pragma once

#include "kadoka/exp3/exp3_selector.hpp"
#include "kadoka/position.hpp"
#include "kadoka/terminal.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace kadoka::shogi::exp3 {

/*
{
  "責務": { "root_reward": "終端の判定を、根の手番から見た報酬 [0,1] に変換する" },
  "処理": [
    "勝者があれば、勝者が根の手番なら 1、そうでなければ 0",
    "敗者があれば、敗者が根の手番なら 0、そうでなければ 1",
    "どちらも無ければ 0.5"
  ],
  "引数": {
    "terminal": "Core の終端判定結果（絶対の先後で表す）",
    "root": "根局面の手番（探索を始める側）"
  },
  "戻り値": { "reward": "根の手番から見た報酬。[0,1]" },
  "補足": [
    "勝者と敗者の符号を反転すると報酬は 1 - r になる（単体試験で確かめる）",
    "#488 の Thompson と同じ規約のため、同一評価器の比較になる（#489）"
  ]
}
*/
[[nodiscard]] double root_reward(const TerminalPositionResult& terminal, Color root);

/*
{
  "責務": { "RolloutStop": "rollout の各手の前に、探索を打ち切るべきかを返す関数の型" },
  "戻り値": { "stop": "打ち切るなら true" }
}
*/
using RolloutStop = std::function<bool()>;

/*
{
  "責務": { "run_uniform_rollout": "根の手を指した後の局面から、seed 付きの一様な応手で終局まで進め、根視点の報酬を返す" },
  "処理": [
    "各手の前に打ち切り判定を確かめ、打ち切りなら空を返す",
    "終端なら Core の終端判定から根視点の報酬を作る",
    "履歴に今の局面を足して Core の千日手判定を行い、千日手なら根視点の報酬にする",
    "未終端なら合法手を Core で列挙し、乱数で 1 手を選んで進める",
    "max_plies に達したら引分として 0.5 を返す"
  ],
  "引数": {
    "history": "根の手を指した直後までの局面履歴。rollout 中の局面を末尾へ足す作業用の列",
    "root": "根局面の手番",
    "rng": "応手の選択に使う乱数列",
    "max_plies": "打ち切りまでの最大手数",
    "stop": "各手の前に呼ばれる打ち切り判定"
  },
  "戻り値": { "reward": "根の手番から見た報酬。[0,1]。打ち切られたら空" },
  "副作用": { "状態": "rng の乱数列を進め、history を伸ばす" },
  "補足": [
    "応手は固定の一様方策（各局面の Core 合法手から一様に選ぶ）。#488 と同じ評価器（#489）",
    "合法手が 0 の未終端は Core の判定と矛盾するため、安全側の引分として扱う",
    "千日手は同一局面が 4 回必要なため、履歴が 13 局面未満なら判定を省く"
  ]
}
*/
[[nodiscard]] std::optional<double> run_uniform_rollout(std::vector<Position>& history, Color root, Exp3Rng& rng,
                                                        std::uint32_t max_plies, const RolloutStop& stop);

} // namespace kadoka::shogi::exp3
