#pragma once

/* {
  "責務": "[震度レーダー（#390）の盤面 adapter: Core の局面（Position）から、盤面規則の入力（BoardCell）・構造グラフ・玉の probe の感度を作る]",
  "依存": "[kadoka_shogi_core（Position・is_square_attacked・generate_legal_moves）] [seismic_board_rules.hpp と seismic_radar.hpp]"
} */

#include "kadoka/position.hpp"
#include "kadoka/seismic/seismic_board_rules.hpp"
#include "kadoka/seismic/seismic_radar.hpp"

#include <vector>

namespace kadoka::seismic {

/* {
  "責務": "[KingProbeFeatures: 手番側の玉に対する probe の感度（KeySquareOccupation と MobilityReduction）をまとめる]",
  "フィールド": "[key_square_occupation: 玉の周辺8マスの駒の占有数 / 8（[0,1]）] [mobility_reduction: 玉の合法手の減少量 / 8（[0,1]）]"
} */
struct KingProbeFeatures {
    // 玉の周辺8マスの駒の占有数 / 8
    double key_square_occupation = 0.0;
    // 玉の合法手の減少量 / 8
    double mobility_reduction = 0.0;
};

/* {
  "責務": "[board_cells_from_position: Core の局面から81升の盤面規則の入力を作る]",
  "処理": "[1: 9x9 の升を順に読む] [2: 駒のある升について、駒の側・自陣の利き（守り）・相手の利き（攻め）を is_square_attacked で求める] [3: 駒の無い升は occupied を偽のままにする]",
  "引数": "[position: 局面（変更しない）]",
  "戻り値": "[cells: 81升の入力（添字が升の番号）]",
  "副作用": "[なし]",
  "エラー": "[なし]",
  "補足": "[升の番号は (段-1)*9 + (筋-1)。Core の局面は読むだけで変更しない]"
} */
[[nodiscard]] std::vector<BoardCell> board_cells_from_position(const shogi::Position& position);

/* {
  "責務": "[structural_graph_from_position: Core の局面から構造グラフ（節点と支えの辺）を作る]",
  "処理": "[1: board_cells_from_position で入力を作る] [2: build_structural_graph で節点と辺を作る]",
  "引数": "[position: 局面（変更しない）]",
  "戻り値": "[graph: 構造グラフ]",
  "副作用": "[なし]",
  "エラー": "[盤面規則の例外と同じ]",
  "補足": "[節点は駒のある升の数だけできる（最大81）]"
} */
[[nodiscard]] StructuralGraph structural_graph_from_position(const shogi::Position& position);

/* {
  "責務": "[king_probe_features: 手番側の玉に対する KeySquareOccupation と MobilityReduction の感度を求める]",
  "処理": "[1: 手番側の玉の升を探す。無ければ例外] [2: 玉の8近傍の駒の数と、自陣の駒が無い升の数（玉が行けうる数）を数える] [3: 合法手のうち玉の手の数を数える] [4: 占有数と合法手の減少量を、盤面規則の感度の式で求める]",
  "引数": "[position: 局面（変更しない）]",
  "戻り値": "[features: 玉の probe の感度]",
  "副作用": "[なし]",
  "エラー": "[手番側の玉が盤上に無い場合は invalid_argument]",
  "補足": "[合法手は generate_legal_moves で作る（手番側の手だけ）。架空の着手は行わない]"
} */
[[nodiscard]] KingProbeFeatures king_probe_features(const shogi::Position& position);

} // namespace kadoka::seismic
