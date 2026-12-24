#pragma once

/* {
  "責務": "[手作り評価関数の補助部品: 盤上と持ち駒の非玉駒数から局面の段階（序盤から終盤へ連続値）を決め、駒割と玉安全点の内訳（EvaluationBreakdown）を返す（Issue #206）]",
  "依存": "[kadoka_shogi_core（局面）] [kadoka_shogi_alpha_beta（MaterialEvaluator と KingSafetyEvaluator）]",
  "補足": "[評価関数の本体は変更しない。段階と内訳は観測・重み補間の入力であり、探索の hot path では使わない]"
} */

#include "kadoka/position.hpp"

namespace kadoka::handcrafted_evaluator {

/* {
  "責務": "[GamePhaseConfig: 段階を決める非玉駒数の基準を保持する]",
  "フィールド": "[opening_piece_count: 序盤（段階 1）とみなす非玉駒数。平手の開始局面は両対局者の非玉駒 38 枚] [endgame_piece_count: 終盤（段階 0）とみなす非玉駒数（0以上、opening_piece_count より小さいこと）]",
  "補足": "[endgame_piece_count は仮の値。Issue #206 で実測により決める]"
} */
struct GamePhaseConfig {
    int opening_piece_count = 38;
    int endgame_piece_count = 10; // 仮の値（#206）
};

/* {
  "責務": "[EvaluationBreakdown: 手番側の視点の評価値を、駒割と玉安全点の内訳に分けて保持する]",
  "フィールド": "[material: 駒割（MaterialEvaluator の値）] [king_safety: 玉安全点の差（total から material を引いた値）] [total: 評価値の合計（KingSafetyEvaluator の値）]",
  "補足": "[total は material と king_safety の和に一致する]"
} */
struct EvaluationBreakdown {
    int material = 0;
    int king_safety = 0;
    int total = 0;
};

/* {
  "責務": "[count_non_king_pieces: 盤上と両者の持ち駒の玉以外の駒の総数を数える]",
  "処理": "[1: 9x9 の盤を走査し玉以外の駒を数える] [2: 両者の持ち駒の枚数を全駒種ぶん足す]",
  "引数": "[position: 数える局面（変更しない）]",
  "戻り値": "[count: 玉以外の駒の総数（盤上と持ち駒の合計）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
[[nodiscard]] int count_non_king_pieces(const shogi::Position& position);

/* {
  "責務": "[game_phase: 非玉駒数から序盤を1、終盤を0とする連続値の段階を求める]",
  "処理": "[1: 設定の範囲を検証する] [2: 非玉駒数を endgame から opening の間で 0 から 1 に正規化する] [3: 範囲外は 0 か 1 に収める]",
  "引数": "[non_king_piece_count: 非玉駒の総数（0以上）] [config: 段階の基準]",
  "戻り値": "[phase: 0以上1以下の段階。1 が序盤、0 が終盤。中盤は線形に補間する]",
  "副作用": "[なし]",
  "エラー": "[非玉駒数が負、opening_piece_count が endgame_piece_count 以下、endgame_piece_count が負の時は std::invalid_argument]"
} */
[[nodiscard]] double game_phase(int non_king_piece_count, const GamePhaseConfig& config);

/* {
  "責務": "[evaluate_breakdown: 局面の評価値を駒割と玉安全点の内訳に分けて返す]",
  "処理": "[1: MaterialEvaluator で駒割を求める] [2: KingSafetyEvaluator で合計を求める] [3: 合計から駒割を引いた値を玉安全点の差とする]",
  "引数": "[position: 評価する局面（変更しない）]",
  "戻り値": "[breakdown: 駒割・玉安全点の差・合計（手番側の視点）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
[[nodiscard]] EvaluationBreakdown evaluate_breakdown(const shogi::Position& position);

} /* namespace kadoka::handcrafted_evaluator */
