#pragma once

/* {
  "責務": "RatingStore の確定結果履歴を、PSRO 解析層の入力（組ごとの PairTally）へ変換する接続の口を提供する（#220）。PSRO の解析計算は含まない",
  "依存": [
    "kadoka_shogi_rating_store（RatingHistoryEntry、GameResult）",
    "kadoka_shogi_psro_pool（PairTally）"
  ]
} */

#include "kadoka/league/rating_store.hpp"
#include "kadoka/psro/pool_analysis.hpp"

#include <vector>

namespace kadoka::league {

/* {
  "責務": {
    "tallies_from_history": "RatingStore の確定結果履歴を、Pool 上の組ごとの勝ち・引き分け・負け（PairTally）へ集計する"
  },
  "処理": [
    "Pool の ParticipantId から添字への対応を作り、重複を拒否する",
    "各履歴の先手・後手を添字へ変換し、同一参加者同士の対局を拒否する",
    "添字の小さい側を first として勝敗を振り分け、組ごとに集計する",
    "first、second の昇順に並べて返す"
  ],
  "引数": {
    "history": "対局順の確定結果履歴（RatingStore::history()）",
    "pool": "Pool の AI 一覧。添字が PSRO 上の AI 番号になる"
  },
  "戻り値": "対局のあった組だけを持つ PairTally 一覧。未対局の組は含めない",
  "副作用": [],
  "エラー": [
    "pool に同じ ParticipantId が2回以上あると std::invalid_argument",
    "履歴の参加者が pool に無いと std::invalid_argument",
    "履歴の先手と後手が同一参加者だと std::invalid_argument"
  ],
  "補足": "未対局の組は含めない。build_win_rate_matrix は未対局の組を拒否するため、呼び出し側が全組の対局を確保してから使う。引数は入力履歴を変更しない"
} */
[[nodiscard]] std::vector<kadoka::psro::PairTally> tallies_from_history(
    const std::vector<RatingHistoryEntry>& history, const std::vector<best::ParticipantId>& pool);

} /* namespace kadoka::league */
