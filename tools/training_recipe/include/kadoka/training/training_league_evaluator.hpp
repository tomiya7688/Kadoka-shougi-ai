#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/league/rating_store.hpp"
#include "kadoka/training/training_template_search.hpp"

#include <functional>
#include <map>
#include <string>

namespace kadoka::shogi::training {

/*
{
  "責務": {
    "LeagueEvaluationConfig": "リーグ評価で候補個体を選ぶ識別子と、対局カードの方式を表す"
  },
  "フィールド": {
    "candidate": "評価する候補個体のID。Registry に登録済みでなければならない（空の値は不可。Issue #66）",
    "scheduler": "対局カードの方式と乱数種。既定値は league::SchedulerOptions と同じ（round_robin、seed 0）。候補の得点率は対局の順序に依らないため、既定値のまま使う（理由: 同じ入力から同じ対局順になり再現しやすい。Issue #66）"
  },
  "補足": [
    "評価する対局は候補が参加するものだけに絞る。他の個体同士の対局は候補の得点率に影響しないため、対局の計算量を抑えるために除く（Issue #428 の対局実行の負荷を抑える）"
  ]
}
*/
struct LeagueEvaluationConfig {
    best::ParticipantId candidate{};
    league::SchedulerOptions scheduler{};
};

/*
{
  "責務": {
    "LeagueMatchPlayer": "1局を実際に指す処理の型。対局設定と候補のハイパーパラメータを受け取り、先手視点の結果を返す"
  },
  "処理": [
    "対局の実行そのものは利用者が与える。探索器は対局の仕組みを持たない（依存: 対局評価 Issue #428）"
  ],
  "引数": {
    "match": "1局の先後と参加者、対局固有の乱数種",
    "values": "候補のハイパーパラメータ（パラメータ名から値）。候補の学習に使う値"
  },
  "戻り値": {
    "league::GameResult": "先手視点の結果（black_win・draw・white_win）"
  },
  "副作用": {
    "処理": "対局の実行や学習の実行は、この処理の中で行われる（探索器自身は行わない）"
  },
  "エラー": {},
  "補足": [
    "学習の実行は学習基盤（Issue #66）が揃うまで行わないため、利用者は未実装の段階では与えない"
  ]
}
*/
using LeagueMatchPlayer =
    std::function<league::GameResult(const league::MatchConfig& match, const std::map<std::string, double>& values)>;

/*
{
  "責務": {
    "make_league_score_function": "候補個体の対局スコア（得点率）を返す評価関数を作る。探索器の TemplateScoreFunction として使う"
  },
  "処理": [
    "Registry に候補があり、個体が2名以上あり、対局の実行関数があるかを確認する",
    "create_schedule で対局カードを作り、候補が参加する対局だけを残す",
    "返す評価関数は、呼ばれるたびに残った対局を順に LeagueMatchPlayer で指し、候補側の勝ち・引き分け（0.5）・負けから得点率を求める"
  ],
  "引数": {
    "registry": "候補と対戦相手を登録した ParticipantRegistry",
    "config": "候補の識別子と対局カードの方式",
    "play": "1局を指す処理。対局の実行は利用者の責任"
  },
  "戻り値": {
    "TemplateScoreFunction": "候補の得点率（0以上1以下、大きいほど良い）を返す評価関数"
  },
  "副作用": {
    "play": "評価関数を呼ぶと候補の対局数だけ呼ばれる"
  },
  "エラー": {
    "std::invalid_argument": "候補が空または未登録、個体が2名未満、play が空の時。返す評価関数は候補の対局が0局の時も同じ例外を送出する（Issue #66）"
  },
  "補足": [
    "得点率は 勝ち + 引き分け × 0.5 を対局数で割った値。Glicko の rating は対局の順序に依るため、評価値には使わない（Issue #428）",
    "同じ種と同じ Registry なら対局カードは同じになり、play が同じ結果を返せば評価値も同じになる"
  ]
}
*/
[[nodiscard]] TemplateScoreFunction make_league_score_function(const best::ParticipantRegistry& registry,
                                                               const LeagueEvaluationConfig& config,
                                                               LeagueMatchPlayer play);

} // namespace kadoka::shogi::training
