#pragma once

/*
{
  "責務": "星屑の標本箱の対局計画の純粋な部分（先後交換の対局割当・未見相手の切り分け）を提供する。対局の実行や結果の保存には依存しない",
  "依存": ["標準ライブラリのみ"],
  "補足": ["設計は doc/ai/STARDUST_SPECIMEN_QD_V1.md の未実装一覧（#556）に従う", "対局ツールは別の部品（#556）で、本ヘッダは計画の作成だけを行う"]
}
*/

#include "kadoka/stardust/specimen_archive.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::stardust {

/*
{
  "責務": { "GameResult": "1局の結果を、先手・後手の視点で表す（対局ツールの結果を標本側の結果へ変換する入力）" },
  "値": { "BlackWin": "先手の勝ち", "WhiteWin": "後手の勝ち", "Draw": "引き分け" }
}
*/
enum class GameResult : std::uint8_t {
    BlackWin,
    WhiteWin,
    Draw,
};

/*
{
  "責務": { "MatchGame": "1局の対局計画（標本・相手・標本の手番）を保持する" },
  "フィールド": {
    "specimen_id": "標本の識別子",
    "opponent_id": "相手の識別子",
    "specimen_is_black": "標本が先手（黒）なら true。後手なら false"
  }
}
*/
struct MatchGame {
    std::string specimen_id;
    std::string opponent_id;
    bool specimen_is_black = true;
};

/*
{
  "責務": { "OpponentSplit": "相手を、学習で見た相手と未見の相手に分けた結果を保持する" },
  "フィールド": {
    "seen": "学習で見た相手の識別子（入力の順序を保つ）",
    "unseen": "未見の相手の識別子（入力の順序を保つ。重複は1つにまとめる）"
  }
}
*/
struct OpponentSplit {
    std::vector<std::string> seen;
    std::vector<std::string> unseen;
};

/*
{
  "責務": "標本と相手の組ごとに、同じ回数だけ先後を入れ替えた対局計画を作る（先後交換）",
  "処理": [
    "標本と相手の順に、組ごとに rounds_per_pair 回ずつ、標本が先手の対局と後手の対局を並べる",
    "同じ入力からは常に同じ順序の計画を返す（決定的）"
  ],
  "引数": {
    "specimens": "標本の識別子の一覧（空は不可）",
    "opponents": "相手の識別子の一覧（空は不可）",
    "rounds_per_pair": "組ごとの先後の組の回数（1以上。1回なら先手と後手の対局が各1局ずつ）"
  },
  "戻り値": "対局計画の一覧。件数は標本数 × 相手数 × rounds_per_pair × 2",
  "エラー": "標本・相手が空、または rounds_per_pair が 1 未満なら std::invalid_argument を投げる",
  "補足": ["回数 rounds_per_pair は呼び出し側が決める（本関数では既定値を持たない）"]
}
*/
[[nodiscard]] std::vector<MatchGame> make_color_swapped_plan(const std::vector<std::string>& specimens,
                                                             const std::vector<std::string>& opponents,
                                                             int rounds_per_pair);

/*
{
  "責務": "全相手の一覧から、学習で見た相手を除いた未見の相手を切り分ける",
  "処理": [
    "all_opponents の順に、seen_opponents に含まれる識別子は seen へ、含まれない識別子は unseen へ入れる",
    "同じ識別子は all_opponents に何回あっても、結果には1回だけ入れる"
  ],
  "引数": {
    "all_opponents": "評価に使う全相手の識別子の一覧",
    "seen_opponents": "学習で見た相手の識別子の一覧"
  },
  "戻り値": "seen と unseen に分けた結果。両方が空でも例外にしない",
  "補足": ["seen_opponents にあって all_opponents に無い識別子は、結果に含めない"]
}
*/
[[nodiscard]] OpponentSplit split_unseen_opponents(const std::vector<std::string>& all_opponents,
                                                   const std::vector<std::string>& seen_opponents);

/*
{
  "責務": "1局の結果を、標本側の結果（Outcome）へ変換する。対局ツールの結果を SpecimenArchive::record_result へつなぐ前段の純粋関数",
  "処理": [
    "1: 先手勝ちなら、標本が先手のとき Win、後手のとき Loss にする",
    "2: 後手勝ちなら、標本が先手のとき Loss、後手のとき Win にする",
    "3: 引き分けなら、どちらの手番でも Draw にする"
  ],
  "引数": {
    "result": "1局の結果（先手・後手の視点）",
    "specimen_is_black": "標本が先手なら true。後手なら false"
  },
  "戻り値": { "outcome": "標本側の結果" },
  "副作用": "なし",
  "エラー": "なし（未知の結果値は std::invalid_argument を投げる）"
}
*/
[[nodiscard]] Outcome specimen_outcome(GameResult result, bool specimen_is_black);

} // namespace kadoka::stardust
