#!/usr/bin/env python3
"""ユキムラの同一 compute 判定。候補版（a）が直前の採用版（b）より強いかを対局記録から判定する（#517）。

仕様の正本は doc/ai/YUKI_PARTICIPANT_REGISTRATION_V1.md。対局は tools/usi_match/usi_match.py で行う。
"""

from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path

# -I（隔離モード）でも同じ階層のモジュールを読めるように、import 経路を明示する。
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.join(os.path.dirname(_HERE), "usi_match"))

import usi_match
import yuki_pool

# 判定に必要な最低局数（仮値 #305: 勝率差 0.05 を見分ける局数の約 386 局を切り上げた値）。
MIN_GAMES = 400
# 採用には、候補の得点の 95% Wilson 区間の下限がこの値を超える必要がある。
ADOPT_LOWER_BOUND = 0.5
# 双方で一致させる USI オプション（計算資源を決めるもの）。
COMPUTE_OPTIONS = ("Threads", "USI_Hash")
# エンジンが読み込む重みを指定する引数（次の要素が重みファイルの絶対パス）。
WEIGHT_OPTION = "--weights"
# 終了コード。0 は採用、1 は入力の不備、3 は不採用（引数の形式の誤りは argparse により 2）。
EXIT_ADOPTED = 0
EXIT_INVALID = 1
EXIT_REJECTED = 3


# {
#   "責務": {"check_same_compute": "対局設定が同一 compute（固定ノード数・同じ資源オプション）かを確かめる"},
#   "処理": ["持ち時間制でなく per_move の nodes 指定であることを確かめる", "Threads が双方 1 で、資源オプションが一致することを確かめる"],
#   "引数": {"cfg": "usi_match.load_config で検証済みの設定"},
#   "戻り値": {"nodes": "1手あたりのノード数"},
#   "エラー": {"ValueError": "同一 compute と言えない設定のとき"}
# }
def check_same_compute(cfg: dict) -> int:
    go = cfg["match"]["go"]
    if "nodes" not in go or "byoyomi_ms" in go or "main_time_ms" in go or go.get("time_control") == "main_time_only":
        raise ValueError("same compute requires a per_move go with nodes only")
    options_a, options_b = (cfg["engines"][side]["options"] for side in ("a", "b"))
    for name in COMPUTE_OPTIONS:
        if options_a.get(name) != options_b.get(name):
            raise ValueError(f"engine option {name} differs between the two engines")
    if options_a.get("Threads") != 1:
        raise ValueError("Threads must be 1 for both engines")
    return go["nodes"]


# {
#   "責務": {"check_engine_weights": "対局設定の各エンジンが読み込む重みが、申告された重み hash と一致するかを確かめる"},
#   "処理": ["各エンジンの args に --weights がちょうど 1 つあり、次の要素が絶対パスかを確かめる", "そのファイルの sha256 を求め、a は候補、b は基準の hash と比べる"],
#   "引数": {"cfg": "usi_match.load_config で検証済みの設定", "candidate": "候補版の重み hash", "baseline": "直前の採用版の重み hash"},
#   "戻り値": [],
#   "エラー": {"ValueError": "重みの指定が無い・複数・相対パス、または hash が一致しないとき", "OSError": "重みファイルを読めないとき"}
# }
def check_engine_weights(cfg: dict, candidate: str, baseline: str) -> None:
    for side, expected in (("a", candidate), ("b", baseline)):
        args = cfg["engines"][side]["args"]
        positions = [index for index, value in enumerate(args) if value == WEIGHT_OPTION]
        if len(positions) != 1 or positions[0] + 1 >= len(args):
            raise ValueError(f"engine {side} args must contain {WEIGHT_OPTION} <path> exactly once")
        path = Path(args[positions[0] + 1])
        if not path.is_absolute():
            raise ValueError(f"engine {side} weight path must be absolute")
        if yuki_pool.sha256_of_file(path) != expected:
            raise ValueError(f"engine {side} weight file does not match the declared weight hash")


# {
#   "責務": {"load_games": "games.jsonl を読み、局番号・先後・結果の整合を確かめる"},
#   "処理": ["1行ずつ JSON を読む", "局番号の重複と結果の値を検査する", "設定の局数と一致し、先手と後手が同数かを確かめる"],
#   "引数": {"path": "games.jsonl のパス", "expected": "設定の局数"},
#   "戻り値": {"games": "局の辞書の一覧"},
#   "エラー": {"ValueError": "記録が不正、局数が足りない、先後が偏るとき", "OSError": "ファイルを読めないとき"}
# }
def load_games(path: Path, expected: int) -> list[dict]:
    games = [json.loads(line) for line in path.read_text(encoding="utf-8").splitlines() if line.strip()]
    seen: set[int] = set()
    for game in games:
        if (
            not isinstance(game, dict)
            or not isinstance(game.get("game"), int)
            or not isinstance(game.get("a_is_black"), bool)
            or game.get("result") not in ("a_win", "b_win", "draw")
            or not isinstance(game.get("reason"), str)
        ):
            raise ValueError("games.jsonl has an invalid game record")
        if game["game"] in seen:
            raise ValueError(f"duplicate game number: {game['game']}")
        seen.add(game["game"])
    if len(games) != expected:
        raise ValueError(f"games.jsonl has {len(games)} games but the config requires {expected}")
    if sum(game["a_is_black"] for game in games) * 2 != len(games):
        raise ValueError("colors are not balanced")
    return games


# {
#   "責務": {"judge_same_compute": "同一 compute の対局記録から、候補版を採用するかを判定する"},
#   "処理": ["設定が同一 compute か確かめる", "エンジンの重みファイルと申告 hash を照合する", "対局記録を読む", "得点と 95% Wilson 区間を求める", "局数が MIN_GAMES 以上で下限が 0.5 を超える時だけ採用にする"],
#   "引数": {"cfg": "検証済みの対局設定", "games_path": "games.jsonl", "candidate": "候補版の重み hash", "baseline": "直前の採用版の重み hash"},
#   "戻り値": {"verdict": "判定の辞書（adopted・局数・得点・区間・重み hash・対局記録の sha256）"},
#   "エラー": {"ValueError": "重み hash や記録が不正なとき", "OSError": "ファイルを読めないとき"}
# }
def judge_same_compute(cfg: dict, games_path: Path, candidate: str, baseline: str) -> dict:
    for name, value in (("candidate", candidate), ("baseline", baseline)):
        if not yuki_pool.is_valid_hash(value):
            raise ValueError(f"{name} weight hash must be sha256:<64桁小文字hex>")
    if candidate == baseline:
        raise ValueError("candidate and baseline weights must differ")
    nodes = check_same_compute(cfg)
    check_engine_weights(cfg, candidate, baseline)
    games = load_games(games_path, cfg["match"]["games"])
    summary = usi_match.summarize(games, cfg["match"]["pass_threshold"])
    return {
        "adopted": len(games) >= MIN_GAMES and summary["wilson_lower"] > ADOPT_LOWER_BOUND,
        "candidate_weight_sha256": candidate,
        "baseline_weight_sha256": baseline,
        "games": len(games),
        "min_games": MIN_GAMES,
        "score": summary["score"],
        "wilson_lower": summary["wilson_lower"],
        "wilson_upper": summary["wilson_upper"],
        "nodes": nodes,
        "games_sha256": yuki_pool.sha256_of_file(games_path),
    }


# {
#   "責務": {"main": "引数の対局設定と対局記録を判定し、JSON を標準出力へ書く"},
#   "処理": ["引数を読む", "設定を読み judge_same_compute を呼ぶ", "判定を書き、採否を終了コードにする"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "採用 0、入力の不備 1、不採用 3"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="ユキムラの同一 compute 判定")
    parser.add_argument("--config", required=True, help="対局に使った usi_match の設定")
    parser.add_argument("--games", required=True, type=Path, help="games.jsonl")
    parser.add_argument("--candidate-weight", required=True, help="候補版（a）の重み sha256")
    parser.add_argument("--baseline-weight", required=True, help="直前の採用版（b）の重み sha256")
    args = parser.parse_args(argv)
    try:
        cfg = usi_match.load_config(args.config)
        verdict = judge_same_compute(cfg, args.games, args.candidate_weight, args.baseline_weight)
    except (usi_match.ConfigError, ValueError, OSError) as error:
        print(f"yuki_same_compute: {error}", file=sys.stderr)
        return EXIT_INVALID
    json.dump(verdict, sys.stdout, ensure_ascii=True, indent=2, sort_keys=True)
    sys.stdout.write("\n")
    return EXIT_ADOPTED if verdict["adopted"] else EXIT_REJECTED


if __name__ == "__main__":
    sys.exit(main())
