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


# 学習の対局 quota の種類（#304 v3: 自己対局・旧世代・異種対戦を別 quota にする）。
QUOTA_KEYS = ("self_play", "old_generation", "heterogeneous")


# {
#   "責務": {"split_quota": "総対局数を別 quota の種類ごとの対局数に分ける"},
#   "処理": ["quota の key が QUOTA_KEYS と一致するかを検査する", "割合の合計が1かを検査する", "切り捨て後の余りを小数部の大きい順に1局ずつ配る（合計が総数と一致）"],
#   "引数": {"total_games": "総対局数（0以上の整数）", "quotas": "種類名から割合（0以上1以下）への dict"},
#   "戻り値": {"counts": "種類名から対局数への dict（合計は total_games）"},
#   "エラー": {"ValueError": "key の不一致、割合の範囲外や合計が1でない、total_games が不正な場合"}
# }
def split_quota(total_games: int, quotas: dict) -> dict:
    if (
        isinstance(total_games, bool)
        or not isinstance(total_games, int)
        or total_games < 0
    ):
        raise ValueError("total_games は0以上の整数で指定してください")
    if set(quotas) != set(QUOTA_KEYS):
        raise ValueError(f"quota の種類は {QUOTA_KEYS} のすべてにしてください")
    for key in QUOTA_KEYS:
        value = quotas[key]
        if (
            isinstance(value, bool)
            or not isinstance(value, (int, float))
            or not 0 <= value <= 1
        ):
            raise ValueError(f"quota {key} は0以上1以下の数にしてください: {value!r}")
    if abs(sum(quotas.values()) - 1.0) > 1e-9:
        raise ValueError("quota の割合の合計は1にしてください")
    exact = {key: total_games * quotas[key] for key in QUOTA_KEYS}
    counts = {key: int(exact[key]) for key in QUOTA_KEYS}
    remainder = total_games - sum(counts.values())
    # 小数部が大きい種類から1局ずつ配る（同点は QUOTA_KEYS の順）。
    order = sorted(
        QUOTA_KEYS, key=lambda k: (-(exact[k] - counts[k]), QUOTA_KEYS.index(k))
    )
    for key in order[:remainder]:
        counts[key] += 1
    return counts


# {
#   "責務": {"worst_population_gate": "採用候補が既存版より最悪の相手層で退行していないかを判定する"},
#   "処理": ["両 report の matchup_matrix の相手が一致するかを検査する", "相手ごとの勝率の低下量を求める", "低下量の最大が max_drop を超えたら不合格にする（厳密な exploitability とは呼ばない）"],
#   "引数": {"before": "既存版の run_benchmark の戻り値", "after": "候補版の run_benchmark の戻り値", "max_drop": "許容する勝率の低下量（0以上1以下）"},
#   "戻り値": {"gate": "pass（bool）・worst_opponent（最も下がった相手）・worst_drop（その低下量）を持つ dict"},
#   "エラー": {"ValueError": "相手の集合が一致しない、max_drop が不正な場合"}
# }
def worst_population_gate(before: dict, after: dict, max_drop: float) -> dict:
    if (
        isinstance(max_drop, bool)
        or not isinstance(max_drop, (int, float))
        or not 0 <= max_drop <= 1
    ):
        raise ValueError("max_drop は0以上1以下の数で指定してください")
    before_matrix = before["matchup_matrix"]
    after_matrix = after["matchup_matrix"]
    if set(before_matrix) != set(after_matrix):
        raise ValueError("比較する両 report の相手の集合が一致しません")
    worst_opponent = None
    worst_drop = 0.0
    for opponent in OPPONENT_CLASSES:
        drop = before_matrix[opponent]["win_rate"] - after_matrix[opponent]["win_rate"]
        if worst_opponent is None or drop > worst_drop:
            worst_opponent = opponent
            worst_drop = drop
    return {
        "gate": {
            "pass": worst_drop <= max_drop,
            "worst_opponent": worst_opponent,
            "worst_drop": worst_drop,
        }
    }
