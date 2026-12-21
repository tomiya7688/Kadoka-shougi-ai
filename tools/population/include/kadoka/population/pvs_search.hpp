#pragma once

// {
//   責務: [主変化探索（PVS）を提供する。αβと同じ評価境界を使い、ゼロ窓の再探索で枝を絞る（#325 段5）],
//   依存: [kadoka_shogi_alpha_beta（Evaluator・SearchOptions・SearchResult）, kadoka_shogi_core]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/position.hpp"

namespace kadoka::population {

/* {
  "責務": "pvs_search: 評価関数を葉に使う反復深化の主変化探索で、局面の最善手と評価値を求める",
  "処理": ["1: 設定を検証する", "2: 深さを1から順に、最初の手は全窓、以降の手はゼロ窓で探索する", "3: 上限に達した深さの結果は捨て、最後に完了した深さを返す。完了した深さが無ければ、読めた最善手か合法手の先頭を返す"],
  "引数": {"evaluator": "葉の評価関数（呼び出し中に寿命が尽きないこと）", "position": "探索する局面（変更しない）", "options": "深さ・ノード数・時間の上限（alpha_beta と同じ意味）"},
  "戻り値": "最善手・評価値・完了した深さ・ノード数（alpha_beta::SearchResult）",
  "副作用": "なし",
  "エラー": "max_depth・node_limit・time_limit_ms が1未満なら std::invalid_argument"
} */
alpha_beta::SearchResult pvs_search(const alpha_beta::Evaluator& evaluator, const shogi::Position& position,
                                    const alpha_beta::SearchOptions& options);

} // namespace kadoka::population
