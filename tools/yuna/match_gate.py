"""対局 harness（tools/usi_match）の結果からユナの強さゲートを判定する（Issue #316）。

harness の games.jsonl を読み、ユナ側の勝ち・引き分け・負けを数えて same_deploy_compute_gate に渡します。
対局の組合せは自分のリーグの個体同士に限り、他個体が含まれる設定は拒否します（他個体の棋譜を与えない）。
"""

from __future__ import annotations

import json
from pathlib import Path
from typing import Dict, Iterable, List, Sequence

from privileged_distill.leakage import LeakageResult

from .gate import GateResult, same_deploy_compute_gate


# {
#   "責務": {"read_games": "harness の games.jsonl を 1 行ずつ読む"},
#   "処理": ["空行を除いて JSON として読む"],
#   "引数": {"path": "games.jsonl のパス"},
#   "戻り値": {"games": "対局記録の辞書の列"}
# }
def read_games(path: Path) -> List[Dict]:
    with Path(path).open(encoding="utf-8") as fh:
        return [json.loads(line) for line in fh if line.strip()]


# {
#   "責務": {"check_own_league_pair": "対局の両側が自分のリーグの個体かを確かめる"},
#   "処理": ["両方の名前が own_names に含まれるかを見る"],
#   "引数": {"engine_names": "対局に出る名前の列", "own_names": "自分のリーグの個体の名前"},
#   "戻り値": {"ok": "全て含まれれば true"},
#   "エラー": {"ValueError": "他個体が含まれる"}
# }
def check_own_league_pair(engine_names: Sequence[str], own_names: Iterable[str]) -> bool:
    own = set(own_names)
    foreign = [n for n in engine_names if n not in own]
    if foreign:
        raise ValueError(f"他個体との対局は学習・判定に使えません: {foreign}")
    return True


# {
#   "責務": {"gate_from_match": "対局結果からユナの強さゲートを判定する"},
#   "処理": [
#     "ユナ側の勝ち・引き分けを数える（引き分けは半勝ち）",
#     "半勝ちを 1 試行として扱い、試行数 2 × 局数・成功数 2 × 勝ち + 引き分けで Wilson 下限を求める",
#     "same_deploy_compute_gate に渡す"
#   ],
#   "引数": {
#     "games_path": "games.jsonl", "yuna_is_a": "ユナが a 側か", "deploy_units": "ユナの本番計算量",
#     "baseline_units": "基準の本番計算量", "leakage": "漏洩検査の結果", "engine_names": "a・b の名前", "own_names": "自分のリーグの個体名"
#   },
#   "戻り値": {"result": "GateResult", "counts": "勝ち・引き分け・負けの数"},
#   "エラー": {"ValueError": "他個体との対局、または対局が 0 件"}
# }
def gate_from_match(
    games_path: Path,
    yuna_is_a: bool,
    deploy_units: float,
    baseline_units: float,
    leakage: Sequence[LeakageResult],
    engine_names: Sequence[str],
    own_names: Iterable[str],
) -> tuple:
    check_own_league_pair(engine_names, own_names)
    games = read_games(games_path)
    if not games:
        raise ValueError("対局が 0 件です")
    yuna_win_key = "a_win" if yuna_is_a else "b_win"
    yuna_lose_key = "b_win" if yuna_is_a else "a_win"
    wins = sum(1 for g in games if g["result"] == yuna_win_key)
    losses = sum(1 for g in games if g["result"] == yuna_lose_key)
    draws = sum(1 for g in games if g["result"] == "draw")
    trials = 2 * len(games)
    successes = 2 * wins + draws
    result: GateResult = same_deploy_compute_gate(successes, trials, deploy_units, baseline_units, leakage)
    return result, {"wins": wins, "draws": draws, "losses": losses}


__all__ = ["read_games", "check_own_league_pair", "gate_from_match"]
