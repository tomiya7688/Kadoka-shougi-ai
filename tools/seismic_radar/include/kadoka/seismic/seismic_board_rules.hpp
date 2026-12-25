#pragma once

/* {
  "責務": "[震度レーダー（#390）の盤面規則: 盤面の1升ごとの入力（BoardCell）から構造グラフ（節点と支えの辺）を作る規則と、玉の probe（KeySquareOccupation・MobilityReduction）の感度を求める純粋関数を提供する。Core には依存しない]",
  "依存": "[標準ライブラリと seismic_radar.hpp のみ]"
} */

#include "kadoka/seismic/seismic_radar.hpp"

#include <cstddef>
#include <span>

namespace kadoka::seismic {

/* {
  "責務": "[BoardCell: 盤面の1升の構造の入力（Core 非依存）。Core の局面から adapter が作る]",
  "フィールド": "[occupied: 駒があるか] [side: 駒の側（0 は先手、1 は後手）] [defended: 駒の側の利きがあるか] [attacked: 相手側の利きがあるか]",
  "補足": "[升の番号は配列の添字（0以上80以下）。空の升は occupied を偽にし、他のフィールドは見ない]"
} */
struct BoardCell {
    // 駒があるか
    bool occupied = false;
    // 駒の側（0 は先手、1 は後手）
    int side = 0;
    // 駒の側の利きがあるか（守り）
    bool defended = false;
    // 相手側の利きがあるか（攻め）
    bool attacked = false;
};

/* {
  "責務": "[build_structural_graph: 盤面の升の入力から、駒ごとの節点と同じ側の隣接の辺を作る（#390 の v0 の盤面規則）]",
  "処理": "[1: 升の数が81で、駒の側が0か1かを確かめる] [2: 駒のある升ごとに MaterialSupport の節点を作る（id と升は添字、安定度は stability_of_cell の規則）] [3: 駒のある升の組で、8近傍にあり同じ側のものを両向きの辺にする（伝わりやすさは 0.5）]",
  "引数": "[cells: 81升の入力（添字が升の番号）]",
  "戻り値": "[graph: 構造グラフ（節点は升の昇順、辺は支えの升の昇順）]",
  "副作用": "[なし]",
  "エラー": "[升の数が81でない、または駒の側が0と1以外の場合は invalid_argument]",
  "補足": "[安定度は自陣の利きと相手の利きの有無で決める。両方あれば 0.5、相手の利きだけなら 0、それ以外は 1。伝わりやすさ 0.5 は仕様が未確定の仮の値（#390）]"
} */
[[nodiscard]] StructuralGraph build_structural_graph(std::span<const BoardCell> cells);

/* {
  "責務": "[key_square_occupation_sensitivity: 玉の周辺8マスのうち駒がある数を、probe KeySquareOccupation の感度（[0,1]）として返す]",
  "処理": "[1: 占有数が0以上8以下か確かめる] [2: 占有数を8で割って返す]",
  "引数": "[occupied_neighbours: 玉の周辺8マスのうち駒がある数]",
  "戻り値": "[sensitivity: 感度（[0,1]）]",
  "副作用": "[なし]",
  "エラー": "[範囲外は invalid_argument]",
  "補足": "[既定の定義（#390）。玉の周辺の盤面の込み具合を見る。割る数の8は周辺の升の数]"
} */
[[nodiscard]] double key_square_occupation_sensitivity(int occupied_neighbours);

/* {
  "責務": "[mobility_reduction_sensitivity: 玉の合法手数の減少量を、probe MobilityReduction の感度（[0,1]）として返す]",
  "処理": "[1: 自陣が居ない周辺の升の数 free が0以上8以下、合法手数 legal が0以上 free 以下かを確かめる] [2: (free - legal) を8で割って返す]",
  "引数": "[free_moves: 玉の周辺8マスのうち自陣の駒が無い升の数（玉が行けうる升）] [legal_moves: 玉の合法手の数]",
  "戻り値": "[sensitivity: 感度（[0,1]）]",
  "副作用": "[なし]",
  "エラー": "[範囲外、または legal が free を超える場合は invalid_argument]",
  "補足": "[既定の定義（#390）。玉が行けるはずの升のうち、利きや駒で塞がれた数を見る。架空の着手の探索は行わない]"
} */
[[nodiscard]] double mobility_reduction_sensitivity(int free_moves, int legal_moves);

} // namespace kadoka::seismic
