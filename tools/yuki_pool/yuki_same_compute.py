#!/usr/bin/env python3
"""ユキムラの同一 compute の A/B 判定を行う CLI（#517）。新版と旧版の登録記録が同じ時間制御・探索設定であることを確かめ、勝敗の集計を勝率の95%信頼区間（Wilson）で判定する。"""

from __future__ import annotations

import argparse
import json
import math
import sys
from pathlib import Path

# 比較の最低局数。#305 の統計判定の規則に合わせる（仮の値（#517）。#305 の値を正本とし、差を見分ける局数はまだ確定していない）。
MIN_COMPARISON_GAMES = 400
# 95% の両側に対応する標準正規分布の分位点（C++ 側の judge_comparison と同じ値）。
Z_95 = 1.959963984540054
# 同一 compute を判定する登録記録のフィールド（時間制御と探索設定が一致すること）。
COMPUTE_FIELDS = ("time_control_config_hash", "search_config_hash")
# 判定結果の名前（C++ 側の ComparisonVerdict と対応する）。
VERDICT_INSUFFICIENT = "insufficient_games"
VERDICT_NEW_BETTER = "new_better"
VERDICT_NEW_WORSE = "new_worse"
VERDICT_UNDECIDED = "undecided"
# 終了コード。
EXIT_OK = 0
EXIT_INVALID = 1


# {
#   "責務": {"wilson_interval": "勝ち・引き分け・負けから勝率と Wilson の95%信頼区間を求める"},
#   "処理": ["勝率 p を 勝ち＋0.5×引き分け ÷ 対局数で求める", "Wilson のスコア区間の中心と半幅を求める", "区間を 0 以上 1 以下に収める"],
#   "引数": {"wins": "新版の勝ち数", "draws": "引き分け数（0.5 勝として数える）", "losses": "新版の負け数"},
#   "戻り値": {"result": "games・win_rate・ci_low・ci_high を持つ辞書"},
#   "エラー": {"ValueError": "いずれかの件数が負のとき"},
#   "補足": ["対局数が 0 のときは区間を 0 から 1 とする（判定は局数不足になる）"]
# }
def wilson_interval(wins: int, draws: int, losses: int) -> dict[str, float | int]:
    if wins < 0 or draws < 0 or losses < 0:
        raise ValueError("対局の件数は負にできません")
    games = wins + draws + losses
    if games == 0:
        return {"games": 0, "win_rate": 0.0, "ci_low": 0.0, "ci_high": 1.0}
    n = float(games)
    p = (wins + 0.5 * draws) / n
    z2 = Z_95 * Z_95
    denominator = 1.0 + z2 / n
    center = (p + z2 / (2.0 * n)) / denominator
    half_width = Z_95 * math.sqrt(p * (1.0 - p) / n + z2 / (4.0 * n * n)) / denominator
    return {
        "games": games,
        "win_rate": p,
        "ci_low": max(0.0, center - half_width),
        "ci_high": min(1.0, center + half_width),
    }


# {
#   "責務": {"judge_same_compute": "新版と旧版の登録記録が同一 compute かを確かめ、違えば理由を返す"},
#   "処理": ["COMPUTE_FIELDS の各フィールドが両方の記録にあるかを見る", "値が一致するかを比べる", "同じ重み（weight_sha256 が一致）同士は比べない"],
#   "引数": {"new_record": "新版の登録記録の辞書", "old_record": "旧版の登録記録の辞書"},
#   "戻り値": {"problems": "同一 compute でない理由の一覧。空なら同一 compute"},
#   "副作用": "なし"
# }
def judge_same_compute(new_record: dict, old_record: dict) -> list[str]:
    problems: list[str] = []
    for name in COMPUTE_FIELDS:
        if name not in new_record or name not in old_record:
            problems.append(f"{name} が登録記録にありません")
        elif new_record[name] != old_record[name]:
            problems.append(f"{name} が一致しません（同一 compute ではありません）")
    if "weight_sha256" in new_record and new_record.get("weight_sha256") == old_record.get("weight_sha256"):
        problems.append("新版と旧版が同じ重みです（比較の対象になりません）")
    return problems


# {
#   "責務": {"verdict_of": "対局数と信頼区間から判定名を決める（#305 の規則）"},
#   "処理": ["対局数が MIN_COMPARISON_GAMES 未満なら局数不足", "区間の下限が 0.5 を超えれば新版が良い", "区間の上限が 0.5 未満なら新版が悪い", "それ以外は決められない"],
#   "引数": {"games": "対局数", "ci_low": "信頼区間の下限", "ci_high": "信頼区間の上限"},
#   "戻り値": {"verdict": "insufficient_games・new_better・new_worse・undecided のどれか"},
#   "副作用": "なし"
# }
def verdict_of(games: int, ci_low: float, ci_high: float) -> str:
    if games < MIN_COMPARISON_GAMES:
        return VERDICT_INSUFFICIENT
    if ci_low > 0.5:
        return VERDICT_NEW_BETTER
    if ci_high < 0.5:
        return VERDICT_NEW_WORSE
    return VERDICT_UNDECIDED


# {
#   "責務": {"load_record": "登録記録の JSON ファイルを読み、辞書として返す"},
#   "処理": ["ファイルを UTF-8 で読む", "JSON として解析する", "辞書でなければ拒否する"],
#   "引数": {"path": "登録記録 JSON のパス"},
#   "戻り値": {"record": "登録記録の辞書"},
#   "エラー": {"ValueError": "JSON が不正、または辞書でないとき", "OSError": "ファイルを読めないとき"}
# }
def load_record(path: Path) -> dict:
    record = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(record, dict):
        raise ValueError(f"{path} は JSON オブジェクトである必要があります")
    return record


# {
#   "責務": {"run_judge": "2 つの登録記録の同一 compute を確かめ、勝敗の集計を判定して結果の JSON を標準出力へ書く"},
#   "処理": ["登録記録を両方読む", "judge_same_compute で同一 compute を確かめる", "wilson_interval で区間を求める", "verdict_of で判定する", "結果を JSON で標準出力へ書く"],
#   "引数": {
#     "new_record_path": "新版の登録記録 JSON のパス",
#     "old_record_path": "旧版の登録記録 JSON のパス",
#     "wins": "新版の勝ち数", "draws": "引き分け数", "losses": "新版の負け数"
#   },
#   "戻り値": {"exit_code": "判定を出せたら 0、入力の不備・同一 compute でないときは 1"},
#   "副作用": "標準出力へ結果を書く。不備は標準エラーへ書く",
#   "補足": ["局数不足も判定結果なので終了コードは 0 とし、verdict で採否の根拠にしないことを示す"]
# }
def run_judge(new_record_path: Path, old_record_path: Path, wins: int, draws: int, losses: int) -> int:
    try:
        new_record = load_record(new_record_path)
        old_record = load_record(old_record_path)
        problems = judge_same_compute(new_record, old_record)
        if problems:
            for problem in problems:
                print(f"yuki_same_compute: {problem}", file=sys.stderr)
            return EXIT_INVALID
        result = wilson_interval(wins, draws, losses)
    except (ValueError, OSError) as error:
        print(f"yuki_same_compute: {error}", file=sys.stderr)
        return EXIT_INVALID
    result["verdict"] = verdict_of(int(result["games"]), float(result["ci_low"]), float(result["ci_high"]))
    result["min_comparison_games"] = MIN_COMPARISON_GAMES
    json.dump(result, sys.stdout, ensure_ascii=True, indent=2, sort_keys=True)
    sys.stdout.write("\n")
    return EXIT_OK


# {
#   "責務": {"main": "コマンドライン引数から A/B 判定を行う"},
#   "処理": ["引数を読む", "run_judge へ渡す"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "判定できたら 0、入力の不備や同一 compute でないとき 1"},
#   "補足": ["League の対局結果の取り込みは行わない。件数は呼び出し側が渡す（League 対局は #517 の未実装項目）"]
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="ユキムラの同一 compute の A/B 判定（#517）")
    parser.add_argument("--new-record", type=Path, required=True, help="新版の登録記録 JSON")
    parser.add_argument("--old-record", type=Path, required=True, help="旧版（直前の採用版）の登録記録 JSON")
    parser.add_argument("--wins", type=int, required=True, help="新版の勝ち数")
    parser.add_argument("--draws", type=int, required=True, help="引き分け数")
    parser.add_argument("--losses", type=int, required=True, help="新版の負け数")
    args = parser.parse_args(argv)
    return run_judge(args.new_record, args.old_record, args.wins, args.draws, args.losses)


if __name__ == "__main__":
    sys.exit(main())
