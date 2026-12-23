#pragma once

/* {
  "責務": "候補手のスコアによる並べ替えと、上位k件に最善手が入る割合の指標を提供する純粋部分",
  "依存": "kadoka_shogi_move_selector（ScoredMove）、kadoka_shogi_core（Move）",
  "補足": "スコアを出すNNの学習本体と探索への接続は未実装（依存: 学習基盤 / Core、#254）"
} */

#include "kadoka/move_selector/move_selector.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace kadoka::move_ordering {

using move_selector::ScoredMove;
using shogi::Move;

/* {
  "責務": "OrderingSample: 1局面分の並べ替え評価の入力（候補手とスコア、教師となる最善手）を組にする",
  "フィールド": "candidates: スコア付きの候補手（生成順に並んだ列）、best: 教師となる最善手",
  "補足": "bestが候補に含まれない場合は、上位k件に入らなかったものとして数える"
} */
struct OrderingSample {
    std::vector<ScoredMove> candidates;
    Move best{};
};

/* {
  "責務": "order_by_score: 候補手をスコア降順に並べ替える（同点は元の順を保つ）",
  "処理": "1: 非有限のスコア（NaNと無限大）を除外する 2: 安定ソートでスコア降順にする",
  "引数": "candidates: スコア付きの候補手（生成順）",
  "戻り値": "並べ替えた有効な候補の新しい列",
  "副作用": "なし（入力は変更しない）",
  "エラー": "なし（有効な候補が無ければ空の列を返す）"
} */
std::vector<ScoredMove> order_by_score(std::span<const ScoredMove> candidates);

/* {
  "責務": "top_k_hit: 並べ替え後の先頭k件に最善手が入るかを判定する",
  "処理": "1: kが0なら例外を送出する 2: order_by_scoreで並べ替える 3: 先頭min(k, 件数)件に最善手があるかを調べる",
  "引数": "sample: 並べ替え評価の入力 k: 上位の件数（1以上）",
  "戻り値": "最善手が上位k件に入ればtrue",
  "副作用": "なし",
  "エラー": "k が 0 のとき std::invalid_argument"
} */
bool top_k_hit(const OrderingSample& sample, std::size_t k);

/* {
  "責務": "top_k_hit_rate: 上位k件に最善手が入った局面の割合（並べ替えの効果の指標）を返す",
  "処理": "1: kが0なら例外を送出する 2: 局面が無ければnulloptを返す 3: 各局面でtop_k_hitを判定し、入った数を局面数で割る",
  "引数": "samples: 並べ替え評価の入力の列 k: 上位の件数（1以上）",
  "戻り値": "0以上1以下の割合。局面が無ければ nullopt",
  "副作用": "なし",
  "エラー": "k が 0 のとき std::invalid_argument"
} */
std::optional<double> top_k_hit_rate(std::span<const OrderingSample> samples, std::size_t k);

} // namespace kadoka::move_ordering
