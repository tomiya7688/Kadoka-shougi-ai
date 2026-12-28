"""山の上のプロペラスライム（Issue #399）の matched-param / matched-latency 大会。

相手の構成の目標値に幅を合わせ、先後を入れ替えた対局を実行して Elo 差を集計する。
対局の実行は呼び出し側の play_game（Core #217 の対局実行）に任せる。
ウィード（#398）・クリスタル（#397）のモデルは呼び出し側が名前で解決する。
"""

from __future__ import annotations

import math
from dataclasses import replace
from typing import Any, Callable, Dict, Sequence

from .models import ModelSpec, build_model
from .propeller_efficiency import closest_width, count_parameters
from .propeller_latency import latency_stats, measure_batch1_latency

MATCH_CONDITIONS = ("matched_params", "matched_latency")
# 幅の候補。仮の値、Issue #399
CANDIDATE_WIDTHS = tuple(range(32, 289, 16))


# {
#   "責務": {"match_spec": "相手の構成にパラメータ数か batch-1 時間が最も近い幅の構成を返す"},
#   "処理": ["条件ごとに相手の目標値と幅ごとの値を求める", "closest_width で幅を選ぶ。深さなど他の項目は変えない"],
#   "引数": {"condition": "matched_params / matched_latency", "spec": "プロペラの構成", "opponent": "相手の構成", "widths": "幅の候補", "latency_of": "構成から時間（ms）を返す関数。省くと CPU で実測"},
#   "戻り値": {"spec": "幅を合わせた ModelSpec"},
#   "エラー": {"ValueError": "未知の条件、または候補が空"}
# }
def match_spec(
    condition: str,
    spec: ModelSpec,
    opponent: ModelSpec,
    widths: Sequence[int] = CANDIDATE_WIDTHS,
    latency_of: Callable[[ModelSpec], float] = None,
) -> ModelSpec:
    if condition == "matched_params":
        measure = lambda s: count_parameters(build_model(s))  # noqa: E731
    elif condition == "matched_latency":
        measure = latency_of or _median_latency_ms
    else:
        raise ValueError(f"未知の条件です: {condition}（{MATCH_CONDITIONS}）")
    cache: Dict[int, Any] = {}

    # {"責務": {"_value": "幅ごとの値を一度だけ測る"}, "処理": ["未測定なら測って保存する"], "引数": {"width": "幅"}, "戻り値": {"value": "測定値"}}
    def _value(width: int) -> Any:
        if width not in cache:
            cache[width] = measure(replace(spec, width=width))
        return cache[width]

    width, _ = closest_width(measure(opponent), widths, _value)
    return replace(spec, width=width)


# {
#   "責務": {"_median_latency_ms": "CPU の batch-1 推論時間の中央値を測る"},
#   "処理": ["モデルを作って計測し中央値を返す（試行回数は仮の値、Issue #399）"],
#   "引数": {"spec": "ModelSpec"},
#   "戻り値": {"ms": "中央値（ms）"}
# }
def _median_latency_ms(spec: ModelSpec) -> float:
    features = spec.in_shape[0] * spec.in_shape[1] * spec.in_shape[2]
    return latency_stats(measure_batch1_latency(build_model(spec), features, 3, 20))["median_ms"]


# {
#   "責務": {"elo_from_score": "勝ち・引き分け・負けから Elo 差を求める"},
#   "処理": ["得点率を求める", "ロジスティックの逆関数にする", "全勝・全敗は有限にならないので None"],
#   "引数": {"wins": "勝ち数", "draws": "引き分け数", "losses": "負け数"},
#   "戻り値": {"elo": "Elo 差または None"},
#   "エラー": {"ValueError": "対局が 0 局、または負の数"}
# }
def elo_from_score(wins: int, draws: int, losses: int):
    games = wins + draws + losses
    if min(wins, draws, losses) < 0 or games == 0:
        raise ValueError("対局数は 1 以上で、各数は 0 以上です")
    score = (wins + 0.5 * draws) / games
    if score in (0.0, 1.0):
        return None
    return -400.0 * math.log10(1.0 / score - 1.0)


# {
#   "責務": {"run_tournament": "各相手と先後を入れ替えた対局を行い、成績と Elo 差を返す"},
#   "処理": ["対ごとに同じ seed で先手と後手を 1 局ずつ行う", "結果を数えて elo_from_score で集計する"],
#   "引数": {"condition": "matched_params / matched_latency", "player": "プロペラの名前", "opponents": "相手の名前", "pairs": "相手ごとの対の数", "play_game": "(player, opponent, condition, player_is_black, seed) から win / draw / loss（player 視点）を返す関数", "seed": "最初の seed"},
#   "戻り値": {"results": "相手ごとの wins / draws / losses / elo"},
#   "エラー": {"ValueError": "未知の条件、相手が空、pairs が 1 未満、未知の対局結果"}
# }
def run_tournament(
    condition: str,
    player: str,
    opponents: Sequence[str],
    pairs: int,
    play_game: Callable[[str, str, str, bool, int], str],
    seed: int = 0,
) -> Dict[str, Dict[str, Any]]:
    if condition not in MATCH_CONDITIONS or not opponents or pairs < 1:
        raise ValueError("条件・相手・対の数が不正です")
    results: Dict[str, Dict[str, Any]] = {}
    for opponent in opponents:
        counts = {"win": 0, "draw": 0, "loss": 0}
        for index in range(pairs):
            for player_is_black in (True, False):
                outcome = play_game(player, opponent, condition, player_is_black, seed + index)
                if outcome not in counts:
                    raise ValueError(f"未知の対局結果です: {outcome}")
                counts[outcome] += 1
        results[opponent] = {
            "wins": counts["win"],
            "draws": counts["draw"],
            "losses": counts["loss"],
            "elo": elo_from_score(counts["win"], counts["draw"], counts["loss"]),
        }
    return results
