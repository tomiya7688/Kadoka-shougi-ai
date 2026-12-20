#pragma once

/*
{
  "責務": {
    "feature_library": "Feature Library v2: 局面から計算できる観測量（駒の枚数・利き・玉周り・合法手数など）を固定順の整数ベクトルとして提供する"
  },
  "補足": [
    "依存: [kadoka_shogi_core（局面・合法手・利き判定）]"
  ]
}
*/

#include "kadoka/position.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace kadoka::evaluation_program {

// 特徴量の版。式の正準形と hash に含めて、版の違いを区別する。
inline constexpr std::string_view kFeatureLibraryVersion = "feature_library_v2";

// 特徴量の個数（手番側・相手側に各15項目、局面全体に3項目）。
inline constexpr std::size_t kFeatureCount = 33;

// 終盤と判定する盤上の玉以外の駒数の上限。#319 仮の値（根拠は設計書の仮の値の表）。
inline constexpr int kEndgameNonKingPieceLimit = 12;

// 特徴量ベクトル。添字は kFeatureNames の順。
using FeatureVector = std::array<std::int64_t, kFeatureCount>;

// 特徴量の名前（添字順）。式のテキストでは $名前 で参照する。
inline constexpr std::array<std::string_view, kFeatureCount> kFeatureNames{
    "own_pawn",    "own_lance",       "own_knight",     "own_silver",       "own_gold",
    "own_bishop",  "own_rook",        "own_promoted",   "own_board_pieces", "own_king_neighbors",
    "own_control", "own_hanging",     "own_hand_total", "own_legal_moves",  "own_in_check",
    "opp_pawn",    "opp_lance",       "opp_knight",     "opp_silver",       "opp_gold",
    "opp_bishop",  "opp_rook",        "opp_promoted",   "opp_board_pieces", "opp_king_neighbors",
    "opp_control", "opp_hanging",     "opp_hand_total", "opp_legal_moves",  "opp_in_check",
    "ply",         "non_king_pieces", "phase_endgame",
};

/*
{
  "責務": {
    "feature_index": "特徴量の名前から添字を返す"
  },
  "処理": [
    "1: kFeatureNames を先頭から探す",
    "2: 見つかった添字を返す"
  ],
  "引数": {
    "name": "特徴量の名前"
  },
  "戻り値": {
    "index": "添字。名前が無ければ空"
  },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::optional<std::size_t> feature_index(std::string_view name);

/*
{
  "責務": {
    "compute_features": "局面から33個の特徴量を計算する（手番側が own、相手側が opp）"
  },
  "処理": [
    "1: 盤上の駒を基本の駒種ごとに数える",
    "2: 利きと浮き駒を数える",
    "3: 玉周り・王手を数える",
    "4: 持ち駒と合法手数を数える",
    "5: 手数と終盤判定を足す"
  ],
  "引数": {
    "position": "手番が決まった局面（変更しない）"
  },
  "戻り値": {
    "features": "kFeatureNames の順の特徴量"
  },
  "副作用": {},
  "エラー": [
    "なし（合法手の生成で例外が起きる局面は疑似合法手で近似する）"
  ],
  "補足": [
    "相手側の合法手数は手番を反転した局面の疑似合法手で数える。玉取りの局面の例外を避けるための近似で、MobilityTerm と同じ。#319"
  ]
}
*/
[[nodiscard]] FeatureVector compute_features(const shogi::Position& position);

} // namespace kadoka::evaluation_program
