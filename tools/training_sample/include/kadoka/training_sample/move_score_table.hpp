#pragma once

#include "kadoka/ai_package/path_evaluator.hpp"
#include "kadoka/training_sample/training_sample.hpp"

#include <iosfwd>
#include <vector>

namespace kadoka::training_sample {

/*
{
  "責務": "build_move_score_table: 学習sampleから着手ごとの評価表を作る",
  "処理": "1: 全sampleを検証する 2: 候補として現れた回数と選ばれた時の結果の合計を数える 3: 合計を出現回数で割った値を着手の評価値にする",
  "引数": "samples: 学習に使うsample（空不可）",
  "戻り値": "着手ごとの評価表",
  "エラー": "空、または不正なsampleなら std::invalid_argument",
  "補足": "出現0回の着手は表に入らない。結果は手番側から見た 1・0・-1 の平均"
}
*/
[[nodiscard]] kadoka::shogi::ai_package::MoveScoreTable
build_move_score_table(const std::vector<TrainingSample>& samples);

/*
{
  "責務": "write_move_score_table: 評価表を版付きのタブ区切りテキストとして書き出す",
  "処理": "1: 版行を書く 2: 着手名順に「着手・タブ・評価値」を書く",
  "引数": "out: 書き出し先, table: 評価表",
  "戻り値": "",
  "エラー": "着手名が空・タブや改行を含む、または評価値が有限でない場合は std::invalid_argument"
}
*/
void write_move_score_table(std::ostream& out, const kadoka::shogi::ai_package::MoveScoreTable& table);

/*
{
  "責務": "read_move_score_table: write_move_score_table の出力から評価表を復元する",
  "処理": "1: 版行を確かめる 2: 各行を着手と評価値に分け、重複・不正値を拒否する",
  "引数": "in: 読み込み元",
  "戻り値": "復元した評価表",
  "エラー": "版違い、行の形式違い、重複、非有限値なら std::invalid_argument"
}
*/
[[nodiscard]] kadoka::shogi::ai_package::MoveScoreTable read_move_score_table(std::istream& in);

} // namespace kadoka::training_sample
