#pragma once

#include "kadoka/evaluation_program/dsl.hpp"
#include "kadoka/evaluation_program/feature_library.hpp"
#include "kadoka/evaluation_program/match_fitness.hpp"

#include <cstddef>
#include <string_view>
#include <vector>

namespace kadoka::evaluation_program {

// 参照式（駒種別の数の重み付き差）の名前。v1 の駒数の差と区別するために版を上げる（#319）。
inline constexpr std::string_view kPieceCountReferenceName = "pure_symbolic_evaluation_v2";

// 参照式が使う駒種別の特徴量の名前（own と opp の組）。駒の価値は含めず、係数だけを学習する（#319）。
inline constexpr std::size_t kPieceCountTermCount = 9;

/* {
  "責務": {"make_piece_count_reference": "駒種別の数の重み付き差 sum_i c_i * (own_i - opp_i) の式を作る"},
  "処理": ["係数の数を検査する", "各駒種の差に係数を掛ける", "項を左から足し合わせる"],
  "引数": {"library": "特徴量表", "coefficients": "9 個の整数係数（pawn・lance・knight・silver・gold・bishop・rook・promoted・hand_total の順）"},
  "戻り値": {"reference": "式の根"},
  "副作用": {},
  "エラー": {"std::invalid_argument": "係数の数が9でない、または特徴量の名前が無い"},
  "補足": ["係数は fit_piece_count_coefficients で学習局面から決める（#319）"]
} */
[[nodiscard]] Node make_piece_count_reference(const FeatureLibrary& library, const std::vector<int>& coefficients);

/* {
  "責務": {"fit_piece_count_coefficients": "学習局面の対局得点を最大にする駒種別の係数を座標探索で求める"},
  "処理": ["係数を全て1で始める", "各係数を 0・2・3 に変えて対局得点を測る", "得点が上回った時だけ変える", "1 回だけ回す"],
  "引数": {"library": "特徴量表", "settings": "学習局面と対局の条件（相手は MaterialEvaluator）"},
  "戻り値": {"coefficients": "9 個の整数係数"},
  "副作用": {},
  "エラー": {"std::invalid_argument": "開始局面が空など対局の条件が不正"},
  "補足": ["同点は先に見つけた係数を残す（決定的）", "保留局面は使わない（#319）"]
} */
[[nodiscard]] std::vector<int> fit_piece_count_coefficients(const FeatureLibrary& library,
                                                            const MatchSettings& settings);

} // namespace kadoka::evaluation_program
