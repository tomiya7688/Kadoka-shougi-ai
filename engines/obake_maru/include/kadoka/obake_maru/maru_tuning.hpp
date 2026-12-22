#pragma once

/* {"責務": "maru_tuning: まるの係数を、リーグ対局の集計から目的値で自動調整する（#203 の調整ループ）。目的値は『弱いが読める』を狙う勝率の帯と違法提案率の上限で決める（強さを最大化しない）", "依存": ["kadoka_shogi_core（Position・Engine）", "kadoka_shogi_runtime（run_headless_match・MatchResult）", "obake_maru.hpp（propose_next・select_better・MaruEngine）"], "補足": "目的値の数値（目標勝率・上限・最小対局数）は設計で決めた値であり、承認は doc/ai/OBAKE_MARU_V1.md の「調整の目的値」節に従う。係数そのものは固定の推測値にせず、対局の結果で動かす"} */

#include "kadoka/obake_maru/obake_maru.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace kadoka::obake_maru {

/* {"責務": "TuningObjectiveSpec: 目的値の設計値を保持する。どれも設計で決め、承認欄に従う", "フィールド": {"target_win_rate": "まるの目標勝率（引き分けは0.5）。既定 0.30（弱いが勝負になる帯の中心）", "max_illegal_rate": "違法提案率（違法提案 / 全提案）の上限。既定 0.20", "illegal_penalty": "上限を超えた違法提案率1あたりの減点。既定 1.0", "min_games": "採用判定に必要な最小の対局数。既定 200"}, "補足": "強さを最大化しない。勝率が目標から離れるほど悪い（強すぎても弱すぎても減点）"} */
struct TuningObjectiveSpec {
    double target_win_rate = 0.30;
    double max_illegal_rate = 0.20;
    double illegal_penalty = 1.0;
    std::uint64_t min_games = 200;
};

/* {"責務": "LeagueTally: 1つの係数で行ったリーグ対局の集計を保持する", "フィールド": {"games": "終局した対局数（勝敗・引き分けが付いたもの）", "maru_wins": "まるの勝ち数", "maru_losses": "まるの負け数", "draws": "引き分け数", "maru_proposals": "まるの提案数（受理された手と違法提案の合計）", "maru_illegal": "まるの違法提案数（Runtime が IllegalMove にした数）"}} */
struct LeagueTally {
    std::uint64_t games = 0;
    std::uint64_t maru_wins = 0;
    std::uint64_t maru_losses = 0;
    std::uint64_t draws = 0;
    std::uint64_t maru_proposals = 0;
    std::uint64_t maru_illegal = 0;

    /* {"責務": "add: 別の集計を足し合わせる", "処理": ["1: 各欄を足す"], "引数": {"other": "足す集計"}, "戻り値": {}, "副作用": "この集計を変更する", "エラー": "なし"} */
    void add(const LeagueTally& other) noexcept;
};

/* {"責務": "tally_match: 1局の結果から、まるの側の集計を作る", "処理": ["1: 勝敗・引き分けを、まるの色に対して数える（未終局は対局数に入れない）", "2: 受理された手を手番の交代で数え、まるの手だけを数える", "3: まるの色の違法出力数を加えて提案数と違法提案数にする"], "引数": {"result": "run_headless_match の結果", "maru_color": "まるの手番の色", "first_mover": "開始局面の手番"}, "戻り値": {"tally": "まるの集計"}, "副作用": "なし", "エラー": "なし"} */
LeagueTally tally_match(const shogi::runtime::MatchResult& result, Color maru_color, Color first_mover);

/* {"責務": "objective_score: 集計から目的値を作る。大きいほど良い", "処理": ["1: 対局数が min_games 未満なら採用判定できないため空を返す", "2: 勝率（引き分けは0.5）と目標勝率の差の絶対値を減点する", "3: 違法提案率が上限を超えた分に illegal_penalty を掛けて減点する"], "引数": {"tally": "集計", "spec": "目的値の設計値"}, "戻り値": {"score": "目的値。判定できなければ空"}, "副作用": "なし", "エラー": "なし"} */
std::optional<double> objective_score(const LeagueTally& tally, const TuningObjectiveSpec& spec);

/* {"責務": "LeagueRunner: 係数を1つ受け取り、その係数のリーグ対局の集計を返す（対局の実行は呼び出し側が持つ）", "引数": {"config": "評価する係数"}, "戻り値": {"tally": "集計"}} */
using LeagueRunner = std::function<LeagueTally(const MaruConfig& config)>;

/* {"責務": "TuningGeneration: 1世代の調整の記録を保持する", "フィールド": {"generation": "世代番号（0始まり）", "current_score": "現在の係数の目的値（判定できなければ空）", "candidate_score": "候補の目的値（判定できなければ空）", "candidate_adopted": "候補を採用したか", "adopted": "この世代の終わりの係数"}} */
struct TuningGeneration {
    std::uint64_t generation = 0;
    std::optional<double> current_score{};
    std::optional<double> candidate_score{};
    bool candidate_adopted = false;
    MaruConfig adopted{};
};

/* {"責務": "TuningReport: 調整ループの結果と世代ごとの記録を保持する", "フィールド": {"final_config": "最後の係数", "history": "世代ごとの記録（生成順）"}} */
struct TuningReport {
    MaruConfig final_config{};
    std::vector<TuningGeneration> history{};
};

/* {"責務": "tune_maru: リーグ対局を繰り返して係数を自動調整する（1+1 の探索）", "処理": ["1: 目的値の設計値を検査する", "2: 各世代で、現在の係数と propose_next の候補をリーグで測る", "3: 現在の目的値が判定できない世代は採用せず、判定できれば select_better で採用を決める", "4: 採用した係数を次の世代の現在とし、世代数だけ繰り返す"], "引数": {"start": "開始の係数", "generations": "世代数", "spec": "目的値の設計値", "run_league": "係数のリーグ集計を返す関数"}, "戻り値": {"report": "最後の係数と世代ごとの記録"}, "副作用": "run_league を世代ごとに2回呼ぶ", "エラー": "目的値の設計値が範囲外なら std::invalid_argument"} */
TuningReport tune_maru(const MaruConfig& start, std::uint64_t generations, const TuningObjectiveSpec& spec,
                       const LeagueRunner& run_league);

/* {"責務": "make_headless_league_runner: 固定の相手エンジンと、Runtime の headless 対局で係数のリーグ集計を作る関数を返す", "処理": ["1: 手番を交互にして games 局を行う", "2: 各局でまるを MaruLeagueEngine で包み、run_headless_match で対局する", "3: 局ごとの集計を足し合わせる"], "引数": {"opponent": "相手のエンジン（呼び出し側が寿命を保証する）", "initial_position": "開始局面", "games": "1係数あたりの対局数", "limits": "対局の制限"}, "戻り値": {"runner": "係数を受け取って集計を返す関数"}, "副作用": "返された関数を呼ぶたびに対局を行う", "エラー": "なし"} */
LeagueRunner make_headless_league_runner(shogi::Engine& opponent, const shogi::Position& initial_position,
                                         std::uint64_t games, const shogi::runtime::MatchLimits& limits);

} // namespace kadoka::obake_maru
