#pragma once

/* {"責務": "maru_tuning: まるのリーグ対局の集計と、係数を与えて評価する入口を提供する。係数は自動では変えない（学習による自動更新はしない）", "依存": ["kadoka_shogi_core（Position・Engine）", "kadoka_shogi_runtime（run_headless_match・MatchResult）", "obake_maru.hpp（MaruEngine・MaruConfig）"], "補足": "係数は人が設定を与えて評価する。目的値（勝率の目標など）は定めない。集計の値は人が読む"} */

#include "kadoka/obake_maru/obake_maru.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstdint>
#include <functional>

namespace kadoka::obake_maru {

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

/* {"責務": "LeagueRunner: 係数を1つ受け取り、その係数のリーグ対局の集計を返す（評価のみで係数は変えない。対局の実行は呼び出し側が持つ）", "引数": {"config": "評価する係数"}, "戻り値": {"tally": "集計"}} */
using LeagueRunner = std::function<LeagueTally(const MaruConfig& config)>;

/* {"責務": "make_headless_league_runner: 固定の相手エンジンと、Runtime の headless 対局で係数のリーグ集計を作る関数を返す。係数を変える処理は含まない", "処理": ["1: 手番を交互にして games 局を行う", "2: 各局でまるを MaruLeagueEngine で包み、run_headless_match で対局する", "3: 局ごとの集計を足し合わせる"], "引数": {"opponent": "相手のエンジン（呼び出し側が寿命を保証する）", "initial_position": "開始局面", "games": "1係数あたりの対局数", "limits": "対局の制限"}, "戻り値": {"runner": "係数を受け取って集計を返す関数"}, "副作用": "返された関数を呼ぶたびに対局を行う", "エラー": "なし"} */
LeagueRunner make_headless_league_runner(shogi::Engine& opponent, const shogi::Position& initial_position,
                                         std::uint64_t games, const shogi::runtime::MatchLimits& limits);

} // namespace kadoka::obake_maru
