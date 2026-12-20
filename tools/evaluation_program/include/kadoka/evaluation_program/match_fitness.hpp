#pragma once

/*
{
  "責務": {
    "match_fitness": "対局による適応度: 手続き的に作った固定の開始局面で、先後を入れ替えて対局し、勝率（引き分けは0.5）を返す"
  },
  "補足": [
    "依存: [program_evaluator.hpp（評価式）] [alpha_beta_search.hpp（探索）] [engine の終局判定]"
  ]
}
*/

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/evaluation_program/program_evaluator.hpp"
#include "kadoka/position.hpp"

#include <cstdint>
#include <vector>

namespace kadoka::evaluation_program {

/*
{
  "責務": {
    "MatchConfig": "対局の条件（開始局面の数・手数・探索の深さとノード数・手数上限・seed）を保持する"
  },
  "フィールド": {
    "opening_count": "開始局面の数（1以上）",
    "opening_plies": "開始局面を作る乱順の手数",
    "max_plies": "1局の手数の上限（超えたら引き分け）",
    "search_depth": "対局の探索の深さ",
    "node_limit": "1手の探索ノード数の上限",
    "seed": "開始局面を作る乱数の種"
  },
  "補足": [
    "既定値は #319 仮の値。公式の実測後に設計書の仮の値の表で版を上げて決める"
  ]
}
*/
struct MatchConfig {
    int opening_count = 4;
    int opening_plies = 6;
    int max_plies = 160;
    int search_depth = 2;
    std::int64_t node_limit = 2000;
    std::uint64_t seed = 1;
};

/*
{
  "責務": {
    "make_openings": "平手から乱順の合法手で進めた開始局面を、種から決定的に作る"
  },
  "処理": [
    "1: 平手から指定の手数だけ乱順の合法手を指す",
    "2: 終局した局面は捨てる",
    "3: 指定の数になるまで別の乱順を試す"
  ],
  "引数": {
    "count": "開始局面の数",
    "plies": "手数",
    "seed": "種"
  },
  "戻り値": {
    "openings": "開始局面の列"
  },
  "副作用": {},
  "エラー": [
    "試行の上限に達したら、その時点までの局面を返す（空もありうる）"
  ]
}
*/
[[nodiscard]] std::vector<shogi::Position> make_openings(int count, int plies, std::uint64_t seed);

/*
{
  "責務": {
    "play_game": "1局を指し、評価関数 candidate 側の得点（勝ち1・引き分け0.5・負け0）を返す"
  },
  "処理": [
    "1: 手番の評価関数を選ぶ",
    "2: 探索で最善手を選ぶ",
    "3: 終局を判定する",
    "4: 手数上限で引き分けにする"
  ],
  "引数": {
    "candidate": "評価対象",
    "opponent": "相手",
    "start": "開始局面",
    "candidate_is_black": "candidate が先手か",
    "config": "対局の条件"
  },
  "戻り値": {
    "score": "candidate の得点"
  },
  "副作用": {},
  "エラー": [
    "なし（探索に手が無い局面は手番側の負けとして扱う）"
  ]
}
*/
[[nodiscard]] double play_game(const alpha_beta::Evaluator& candidate, const alpha_beta::Evaluator& opponent,
                               const shogi::Position& start, bool candidate_is_black, const MatchConfig& config);

/*
{
  "責務": {
    "win_rate": "開始局面ごとに先後を入れ替えて対局し、candidate の平均得点を返す"
  },
  "処理": [
    "1: 開始局面ごとに2局（先後入替え）を指す",
    "2: 得点を合計する",
    "3: 局数で割る"
  ],
  "引数": {
    "candidate": "評価対象",
    "opponent": "相手",
    "openings": "開始局面",
    "config": "対局の条件"
  },
  "戻り値": {
    "rate": "平均得点（0以上1以下）。局が無ければ0.5"
  },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] double win_rate(const alpha_beta::Evaluator& candidate, const alpha_beta::Evaluator& opponent,
                              const std::vector<shogi::Position>& openings, const MatchConfig& config);

/*
{
  "責務": {
    "program_fitness": "評価式の適応度（複数の相手への平均勝率）を返す"
  },
  "処理": [
    "1: 式を評価関数にする",
    "2: 相手ごとに win_rate を求める",
    "3: 相手の数で平均する"
  ],
  "引数": {
    "program": "検査済みの式",
    "openings": "開始局面",
    "config": "対局の条件"
  },
  "戻り値": {
    "fitness": "0以上1以下の適応度"
  },
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "式が検査に通らない場合は"
  }
}
*/
[[nodiscard]] double program_fitness(const Node& program, const std::vector<shogi::Position>& openings,
                                     const MatchConfig& config);

/*
{
  "責務": {
    "held_out_rate": "学習に使っていない開始局面（別の種）で、式の平均勝率を返す（過適合の検査）"
  },
  "処理": [
    "1: 別の種で開始局面を作る",
    "2: program_fitness と同じ相手で対局する"
  ],
  "引数": {
    "program": "検査済みの式",
    "config": "対局の条件（seed は使わず、held_out_seed を使う）",
    "held_out_seed": "検査用の種"
  },
  "戻り値": {
    "rate": "検査用の開始局面での平均勝率"
  },
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "式が検査に通らない場合は"
  }
}
*/
[[nodiscard]] double held_out_rate(const Node& program, const MatchConfig& config, std::uint64_t held_out_seed);

} // namespace kadoka::evaluation_program
