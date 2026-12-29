#!/usr/bin/env python3
"""固定ノード予算の USI 対局でユキムラ候補版と採用版を比較する。"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "usi_match"))
import usi_match  # noqa: E402


# {
#   "責務": {"validate_budget": "比較に使う設定が共通の固定ノード予算か検査する"},
#   "引数": {"cfg": "USI ランナーの検証済み設定"},
#   "戻り値": [],
#   "エラー": {"ValueError": "予算や実行条件が一致しないとき"}
# }
def validate_budget(cfg: dict) -> None:
    count = cfg["match"]["games"]
    if type(count) is not int or count < 2 or count % 2:
        raise ValueError("対局数は 2 以上の偶数にしてください")
    go = cfg["match"]["go"]
    if (
        set(go) - {"time_control", "nodes"}
        or go.get("time_control", "per_move") != "per_move"
    ):
        raise ValueError("go は per_move の固定 nodes にしてください")
    if type(go.get("nodes")) is not int or go["nodes"] < 1:
        raise ValueError("nodes は正の整数にしてください")
    if cfg["match"]["pass_threshold"] <= 0.5:
        raise ValueError("pass_threshold は 0.5 より大きくしてください")
    a, b = (cfg["engines"][side] for side in ("a", "b"))
    if a["name"] == b["name"]:
        raise ValueError("候補 a と採用版 b の名前を分けてください")
    for key in ("Threads", "USI_Hash"):
        av, bv = a["options"].get(key), b["options"].get(key)
        if type(av) is not int or av < 1 or type(bv) is not int or av != bv:
            raise ValueError(f"両エンジンの {key} に同じ正の整数を指定してください")


# {
#   "責務": {"evaluate_games": "全局と先後交換を検証し、既存の Wilson 判定で比較する"},
#   "引数": {"games": "USI 対局記録", "cfg": "検証済み比較設定"},
#   "戻り値": {"report": "比較結果。a は候補、b は採用版"},
#   "エラー": {"ValueError": "欠落・重複・異常終局があるとき"}
# }
def evaluate_games(games: list[dict], cfg: dict) -> dict:
    validate_budget(cfg)
    count = cfg["match"]["games"]
    if len(games) != count:
        raise ValueError("対局数が設定と一致しません")
    by_number = {}
    for game in games:
        if not isinstance(game, dict) or type(game.get("game")) is not int:
            raise ValueError("対局番号が不正です")
        number = game["game"]
        if number in by_number or not 0 <= number < count:
            raise ValueError("対局番号が重複または範囲外です")
        if game.get("result") not in ("a_win", "b_win", "draw"):
            raise ValueError("対局結果が不正です")
        if game.get("reason") not in ("resign", "win", "none", "max_plies"):
            raise ValueError("異常終局を含むため採用判定できません")
        if (game["reason"] == "max_plies") != (game["result"] == "draw"):
            raise ValueError("終局理由と対局結果が一致しません")
        by_number[number] = game
    for number in range(0, count, 2):
        first, second = by_number[number], by_number[number + 1]
        if (
            first.get("opening") != number // 2
            or second.get("opening") != number // 2
            or first.get("a_is_black") is not True
            or second.get("a_is_black") is not False
            or not isinstance(first.get("opening_moves"), list)
            or first["opening_moves"] != second.get("opening_moves")
        ):
            raise ValueError("同じ開始局面での先後交換を確認できません")
    summary = usi_match.summarize(games, cfg["match"]["pass_threshold"])
    return {
        "schema": "kadoka.yuki_same_compute.v1",
        "budget": {
            "nodes_per_move": cfg["match"]["go"]["nodes"],
            "threads": cfg["engines"]["a"]["options"]["Threads"],
            "usi_hash": cfg["engines"]["a"]["options"]["USI_Hash"],
        },
        "engines": {side: cfg["engines"][side]["name"] for side in ("a", "b")},
        "summary": summary,
    }


# {
#   "責務": {"run_comparison": "新しい出力先で対局を実行し、記録を検査して判定を保存する"},
#   "引数": {"config": "USI 設定ファイル", "out": "未作成の出力ディレクトリ"},
#   "戻り値": {"report": "検証済みの比較結果"},
#   "副作用": ["対局ログ・設定・判定を出力する"],
#   "エラー": {"OSError": "出力先や記録を操作できないとき"}
# }
def run_comparison(config: Path, out: Path) -> dict:
    cfg = usi_match.load_config(config)
    validate_budget(cfg)
    out.mkdir(parents=True, exist_ok=False)
    (out / "config.json").write_text(
        json.dumps(cfg, ensure_ascii=False, indent=2), encoding="utf-8"
    )
    usi_match.run_match(cfg, str(out), cfg["match"]["jobs"])
    with (out / "games.jsonl").open(encoding="utf-8") as stream:
        games = [json.loads(line) for line in stream if line.strip()]
    report = evaluate_games(games, cfg)
    (out / "comparison.json").write_text(
        json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8"
    )
    return report


# {
#   "責務": {"main": "比較を実行して判定を終了コードで通知する"},
#   "引数": {"argv": "省略時はコマンドライン引数"},
#   "戻り値": {"code": "合格 0、不合格・保留 1、入力・実行失敗 2"}
# }
def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--config", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args(argv)
    try:
        report = run_comparison(args.config, args.out)
    except (
        OSError,
        ValueError,
        usi_match.ConfigError,
        usi_match.EngineStartError,
    ) as error:
        print(f"比較できません: {error}", file=sys.stderr)
        return 2
    print(json.dumps(report, ensure_ascii=True))
    return 0 if report["summary"]["verdict"] == usi_match.VERDICT_PASS else 1


if __name__ == "__main__":
    raise SystemExit(main())
