"""つめるやつの攻撃 Metrics（#195）。usi_match の games.jsonl から勝ち切り率と区間を作る。"""

import argparse
import json
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "usi_match"))

from usi_match import VERDICT_HOLD, judge, wilson_interval  # noqa: E402

# 決着が付かずに終わった理由。分母から除外する（unknown）。
UNKNOWN_REASONS = frozenset({"max_plies", "crash"})


# {
#   "責務": {"attack_metrics": "対象側の勝ち切り率と Wilson 区間を、unknown を分母から除いて作る"},
#   "処理": [
#     "対象側の勝ち・負けを数え、draw と UNKNOWN_REASONS の対局を unknown として分母から外す",
#     "勝ち切り率 = 勝ち / 決着数 を求める（決着数が 0 なら None）",
#     "決着数に対する Wilson 95% 区間を求める",
#     "threshold が与えられた時だけ判定する。無ければ保留にする",
#     "勝ちの理由（win = 詰みや勝利条件の成立）の数を内訳に入れる"
#   ],
#   "引数": {
#     "games": "usi_match の games.jsonl の行（result と reason を持つ辞書）の列",
#     "subject": "評価する側。'a' または 'b'",
#     "threshold": "判定の閾値。None なら判定しない（閾値は初回測定後に決める）"
#   },
#   "戻り値": {"metrics": "勝ち切り率、区間、unknown 数、内訳を含む辞書"},
#   "エラー": {"ValueError": "subject が 'a' か 'b' でない"},
#   "補足": ["draw は unknown 扱いとし、勝率の分母に入れない", "強さの数値目標は本関数では決めない（#190）"]
# }
def attack_metrics(games, subject="a", threshold=None):
    if subject not in ("a", "b"):
        raise ValueError("subject は 'a' か 'b' で指定してください")
    other = "b" if subject == "a" else "a"
    wins = losses = unknown = 0
    win_reasons = {}
    for game in games:
        if game["reason"] in UNKNOWN_REASONS or game["result"] == "draw":
            unknown += 1
        elif game["result"] == f"{subject}_win":
            wins += 1
            win_reasons[game["reason"]] = win_reasons.get(game["reason"], 0) + 1
        elif game["result"] == f"{other}_win":
            losses += 1
        else:
            unknown += 1
    decided = wins + losses
    rate = wins / decided if decided else None
    lower, upper = wilson_interval(wins, decided)
    verdict = VERDICT_HOLD if threshold is None or not decided else judge(lower, upper, threshold)
    return {
        "subject": subject,
        "games": len(games),
        "decided": decided,
        "wins": wins,
        "losses": losses,
        "unknown": unknown,
        "conversion_rate": rate,
        "wilson_lower": lower if decided else None,
        "wilson_upper": upper if decided else None,
        "win_reasons": win_reasons,
        "threshold": threshold,
        "verdict": verdict,
    }


# {
#   "責務": {"main": "games.jsonl を読み、攻撃 Metrics を attack_metrics.json に書く"},
#   "処理": ["引数を読む", "games.jsonl の各行を辞書にする", "attack_metrics で集計する", "出力先へ書く"],
#   "引数": {"argv": "コマンドライン引数（--out・--subject・--threshold）"},
#   "戻り値": {"code": "終了コード（成功 0）"},
#   "副作用": {"out_dir": "attack_metrics.json を作る"}
# }
def main(argv=None):
    parser = argparse.ArgumentParser(description="つめるやつの攻撃 Metrics")
    parser.add_argument("--out", required=True, help="usi_match の出力先（games.jsonl がある）")
    parser.add_argument("--subject", default="a", choices=["a", "b"])
    parser.add_argument("--threshold", type=float, default=None)
    args = parser.parse_args(argv)
    with open(os.path.join(args.out, "games.jsonl"), encoding="utf-8") as f:
        games = [json.loads(line) for line in f if line.strip()]
    metrics = attack_metrics(games, args.subject, args.threshold)
    with open(os.path.join(args.out, "attack_metrics.json"), "w", encoding="utf-8") as f:
        json.dump(metrics, f, ensure_ascii=False, indent=2)
    print(json.dumps(metrics, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
