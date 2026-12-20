#pragma once

#include "kadoka/decision_tree/decision_tree.hpp"
#include "kadoka/position.hpp"

#include <cstdint>
#include <vector>

namespace kadoka::shogi::decision_tree {

/*
{
  "責務": { "SelfPlayOptions": "自己生成データの作り方（乱数 seed・対局数・手数・検証に回す割合）を保持する" },
  "フィールド": {
    "seed": "対局ごとの乱数の元。同じ値なら同じデータになる",
    "games": "生成する対局数（1 以上）。既定 64 は暫定値（#476）",
    "max_plies": "1 局の手数の上限。超えたら打ち切る（引分扱い）。既定 160 は暫定値（#476）",
    "heldout_modulo": "対局番号が この値の倍数の対局を検証データにする（2 以上）"
  },
  "補足": ["外部棋譜は使わない。v1 は自己生成データだけを使う（外部棋譜の取り込みは #476 の後続）"]
}
*/
struct SelfPlayOptions {
    std::uint64_t seed{1};
    std::uint32_t games{64};      // 暫定値 #476
    std::uint32_t max_plies{160}; // 暫定値 #476
    std::uint32_t heldout_modulo{4};
};

/*
{
  "責務": { "SplitDataset": "学習データと検証データを対局単位で分けた組を保持する" },
  "フィールド": {
    "train": "学習に使う行",
    "heldout": "検証に使う行（train と対局が重ならない）"
  }
}
*/
struct SplitDataset {
    Dataset train;
    Dataset heldout;
};

/*
{
  "責務": { "search_value_of": "局面の手番側から見た探索の評価を [-1, 1] の目標値にする" },
  "処理": [
    "駒の価値の評価関数で、固定の深さ・ノード上限の αβ 探索を行う",
    "評価値 cp を tanh(cp / 尺度) で [-1, 1] に変える"
  ],
  "引数": { "position": "記録する局面（合法手が 1 つ以上ある）" },
  "戻り値": { "target": "手番側の視点の目標値 [-1, 1]" },
  "副作用": { "なし": "探索は局面の複製で行う" },
  "補足": ["終局していない局面（引分・手数上限・千日手・外部棋譜の未決着）の目標値に使う。深さ・ノード上限・尺度は暫定値（#476）"]
}
*/
[[nodiscard]] double search_value_of(const Position& position);

/*
{
  "責務": { "generate_selfplay_dataset": "固定 seed のランダム対局から、手番視点の勝敗期待値を付けた行を作る" },
  "処理": [
    "対局ごとに乱数を作り、開始局面から合法手をランダムに指す",
    "各局面を合法手が残る限り記録し、終局・千日手・手数上限で止める",
    "決着した対局は記録した局面の手番側の値（勝ち +1・負け -1）を付け、未決着の局面（引分・手数上限・千日手）は探索の評価 tanh(cp / 尺度) を付ける（#476。終局結果だけだと大半が 0 になるため）",
    "対局番号が heldout_modulo の倍数なら検証データへ、それ以外は学習データへ入れる"
  ],
  "引数": { "options": "自己生成の設定" },
  "戻り値": { "split": "対局単位で分けた学習・検証データ" },
  "副作用": { "なし": "局面と乱数は対局ごとに作り直す" },
  "エラー": { "std::invalid_argument": "games・max_plies が 0、heldout_modulo が 2 未満、または検証データが空" },
  "補足": ["合法手と終局・千日手は Core の判定だけを使う", "未決着の目標値の探索は駒の価値の評価・深さ 2・ノード上限 5000 の暫定値（#476）"]
}
*/
[[nodiscard]] SplitDataset generate_selfplay_dataset(const SelfPlayOptions& options);

/*
{
  "責務": { "default_tree_grid": "検証データで深さと葉の最小件数を選ぶ候補の並びを返す" },
  "処理": ["v1 の既定 (8, 32) を先頭にし、浅い木と小さい・大きい葉の候補を続ける"],
  "戻り値": { "grid": "候補の並び（先頭が既定値）" }
}
*/
[[nodiscard]] std::vector<TreeParams> default_tree_grid();

} // namespace kadoka::shogi::decision_tree
