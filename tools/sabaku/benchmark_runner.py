"""砂漠のおてんば姫の benchmark 実行と集計（#304）。

相手の種類ごとに対局を実行し、matchup matrix・robustness・近似 best response の値を集計します。
実対局（USI 対局の起動）は #428 の対局基盤に任せ、呼び出し側の play_game callable で渡します。
"""

from __future__ import annotations

from typing import Callable

# C++ 側の build_sabaku_benchmark と同じ相手の種類（tools/sabaku/include/kadoka/sabaku/sabaku_ai.hpp の計画と一致させる）。
OPPONENT_CLASSES = (
    "old_generation",
    "classical",
    "random",
    "specialist",
    "other_official_ai",
)

# 1局の結果: 勝ち 1.0、引き分け 0.5、負け 0.0。
ALLOWED_RESULTS = (1.0, 0.5, 0.0)


# {
#   "責務": {"check_compute": "比較の compute 条件が同一であることを確認する"},
#   "処理": ["same_compute が true であることを確かめる"],
#   "引数": {"compute": "同一 compute 条件の設定 dict"},
#   "戻り値": {"ok": "なし（条件を満たさない場合は例外）"},
#   "エラー": {"ValueError": "same_compute が true でない場合"}
# }
def check_compute(compute: dict) -> None:
    if compute.get("same_compute") != "true":
        raise ValueError(
            "benchmark は同一 compute 条件で比較する必要があります（same_compute=true）"
        )


# {
#   "責務": {"run_benchmark": "相手ごとに対局を実行し、matchup matrix と robustness を集計する"},
#   "処理": ["compute 条件を検査する", "相手ごとに games_per_opponent 局を play_game で実行する", "勝率を相手ごとに求める", "robustness を最も弱い相手との勝率にする", "近似 best response の値を 1 - robustness にする（厳密な exploitability とは呼ばない）"],
#   "引数": {"games_per_opponent": "相手ごとの対局数（1以上）", "play_game": "(相手名, 対局番号) から 1.0・0.5・0.0 のいずれかを返す callable（#428 の対局基盤）", "compute": "同一 compute 条件の設定"},
#   "戻り値": {"report": "matchup_matrix・robustness・approx_best_response_score・elo を含む dict（elo は #428 の rating_store に渡すまで None）"},
#   "エラー": {"ValueError": "対局数が不正、compute 条件が不一致、結果が許可外の場合"}
# }
def run_benchmark(
    games_per_opponent: int, play_game: Callable[[str, int], float], compute: dict
) -> dict:
    check_compute(compute)
    if (
        isinstance(games_per_opponent, bool)
        or not isinstance(games_per_opponent, int)
        or games_per_opponent < 1
    ):
        raise ValueError("games_per_opponent は1以上の整数で指定してください")
    matrix: dict[str, dict] = {}
    for opponent in OPPONENT_CLASSES:
        wins = 0.0
        for game_index in range(games_per_opponent):
            outcome = play_game(opponent, game_index)
            if outcome not in ALLOWED_RESULTS:
                raise ValueError(
                    f"対局結果が不正です: {outcome!r}（相手 {opponent}、対局 {game_index}）"
                )
            wins += outcome
        matrix[opponent] = {
            "games": games_per_opponent,
            "win_rate": wins / games_per_opponent,
        }
    robustness = min(entry["win_rate"] for entry in matrix.values())
    return {
        "matchup_matrix": matrix,
        "robustness": robustness,
        "approx_best_response_score": 1.0 - robustness,
        "elo": None,  # #428 仮の値: Elo は rating_store（tools/ai_league）に結果を渡して求めるまで未算出
    }
