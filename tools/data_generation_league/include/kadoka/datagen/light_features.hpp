#pragma once

#include "kadoka/datagen/league_config.hpp"
#include "kadoka/position.hpp"

#include <array>
#include <span>

namespace kadoka::datagen {

/* {
  "責務": "FeatureScales: 10特徴の生の差分を歩1相当の尺度へ換算する係数と校正状態を保持する",
  "フィールド": {
    "factors": "EvalFeature 順の係数。material は1固定",
    "calibrated": "固定参照局面で校正済みなら true。false の時は R1〜R3 の選択に使えない"
  }
} */
struct FeatureScales {
    FeatureVector factors{1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0};
    bool calibrated = false;
};

/* {
  "責務": "piece_points: 駒種の価値を歩1の単位で返す",
  "引数": "type: 駒種",
  "戻り値": "MaterialEvaluator の駒価値を100で割った値。玉と空は0",
  "処理": "固定表を引く"
} */
[[nodiscard]] double piece_points(shogi::PieceType type) noexcept;

/* {
  "責務": "material_balance: 指定した側から見た盤上と持駒の価値の差を返す",
  "引数": "position: 局面 / color: 視点",
  "戻り値": "歩1の単位の差",
  "処理": "既存の MaterialEvaluator を再利用し、視点に合わせて符号を変える"
} */
[[nodiscard]] double material_balance(const shogi::Position& position, shogi::Color color);

/* {
  "責務": "hanging_value: by 側が取れて、相手が守っていない相手の駒の価値の合計を返す",
  "引数": "position: 局面 / by: 取る側",
  "戻り値": "歩1の単位の合計（玉は含めない）",
  "処理": "相手の駒ごとに両側の利きを調べる"
} */
[[nodiscard]] double hanging_value(const shogi::Position& position, shogi::Color by);

/* {
  "責務": "position_features: 1局面の10特徴（M,K,U,C,T,A,P,D,H,E）を、指定した側と相手の差で返す",
  "引数": "position: 局面 / color: 視点",
  "戻り値": "EvalFeature 順の未校正の値",
  "処理": "各側の値を盤上の走査と利き判定で求めて引く。U は疑似合法手数、E は進行度を掛けた敵玉の拘束"
} */
[[nodiscard]] FeatureVector position_features(const shogi::Position& position, shogi::Color color);

/* {
  "責務": "calibrate_scales: 参照局面の全合法手の特徴差分のばらつきから尺度係数を作る",
  "引数": "references: 参照局面の列",
  "戻り値": "material を1、他は標準偏差を目標値にそろえた係数（calibrated=true）",
  "処理": "手番側の視点で着手前後の特徴差を集め、特徴ごとの標準偏差を求める",
  "補足": "参照局面が空か合法手が無い場合は std::invalid_argument。ばらつき0の特徴は係数1。目標値は仮値（#500）"
} */
[[nodiscard]] FeatureScales calibrate_scales(std::span<const shogi::Position> references);

/* {
  "責務": "default_scales: 固定参照局面 v1 で校正した尺度係数を返す",
  "引数": "なし",
  "戻り値": "calibrated=true の係数（初回だけ計算して保持する）",
  "処理": "固定の SFEN 列を calibrate_scales に渡す"
} */
[[nodiscard]] const FeatureScales& default_scales();

/* {
  "責務": "move_features: 1手の着手前後の特徴差を、尺度を掛けた値で返す",
  "引数": "before: 着手前の局面 / move: 合法手 / scales: 尺度係数",
  "戻り値": "手番側の視点の正規化済み特徴差",
  "処理": "着手後の特徴から着手前の特徴を引き、係数を掛ける"
} */
[[nodiscard]] FeatureVector move_features(const shogi::Position& before, const shogi::Move& move,
                                          const FeatureScales& scales);

} // namespace kadoka::datagen
