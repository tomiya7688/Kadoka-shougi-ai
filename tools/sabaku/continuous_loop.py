"""砂漠のおてんば姫の継続改善 loop（#304）。

学習の契機と採否は tools/league_learning の既存部品に任せ、この module は1回の改善 cycle を組み立てます。
リーグ対局からの学習データ投入（#428）は、呼び出し側が渡す callable に置きます。
"""

from __future__ import annotations

import sys
from pathlib import Path

# tools/league_learning を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_learning"))

import adoption_gate  # noqa: E402
import benchmark_runner  # noqa: E402
import learning_trigger  # noqa: E402


# {
#   "責務": {"plan_cycle": "終了対局数から、この回で学習を走らせるかを決める"},
#   "処理": ["learning_trigger.should_trigger を every_n 方式で呼ぶ"],
#   "引数": {"finished_games_total": "累計の終了対局数", "last_trigger_total": "前回の契機時の累計", "every_n": "何局ごとに契機にするか"},
#   "戻り値": {"plan": "learning_trigger の判定結果（dict）"},
#   "エラー": {"TriggerError": "値が不正な場合（learning_trigger の例外をそのまま送る）"}
# }
def plan_cycle(
    finished_games_total: int, last_trigger_total: int, every_n: int
) -> dict:
    return learning_trigger.should_trigger(
        finished_games_total, last_trigger_total, "every_n", every_n
    )


# {
#   "責務": {"decide_adoption": "学習前後の統計から採用・不採用を決める（既存の採否 gate を使う）"},
#   "処理": ["min-gain 文字列を Fraction に直す", "adoption_gate.judge で判定する"],
#   "引数": {"metric": "指標名（adoption_gate.METRICS のいずれか）", "min_gain_text": "最小改善量の文字列", "min_games": "判定に必要な最小局数", "before": "学習前の統計", "after": "学習後の統計"},
#   "戻り値": {"result": "decision（adopt・reject・undetermined）を含む dict", "exit_code": "adoption_gate の終了コード"},
#   "エラー": {"GateError": "指標や分母が不正な場合"}
# }
def decide_adoption(
    metric: str, min_gain_text: str, min_games: int, before: dict, after: dict
) -> tuple[dict, int]:
    min_gain = adoption_gate.parse_min_gain(min_gain_text)
    return adoption_gate.judge(metric, min_gain, min_games, before, after)


# {
#   "責務": {"decide_with_population_gate": "既存の採否 gate に、最悪の相手層で退行しないかの gate を加えて採否を決める"},
#   "処理": ["decide_adoption で採否を決める", "採用候補でも worst_population_gate が不合格なら reject に変える（#304 v3）", "reject に変えた時は exit_code を reject 側にする"],
#   "引数": {"metric": "指標名", "min_gain_text": "最小改善量の文字列", "min_games": "判定に必要な最小局数", "before": "学習前の統計", "after": "学習後の統計", "before_report": "既存版の benchmark report", "after_report": "候補版の benchmark report", "max_drop": "最悪相手層で許容する勝率の低下量"},
#   "戻り値": {"result": "採否 dict（population_gate を含む）", "exit_code": "終了コード"},
#   "エラー": {"GateError": "指標や分母が不正な場合", "ValueError": "benchmark report の相手集合が一致しない場合"}
# }
def decide_with_population_gate(
    metric: str,
    min_gain_text: str,
    min_games: int,
    before: dict,
    after: dict,
    before_report: dict,
    after_report: dict,
    max_drop: float,
) -> tuple[dict, int]:
    result, exit_code = decide_adoption(metric, min_gain_text, min_games, before, after)
    population = benchmark_runner.worst_population_gate(
        before_report, after_report, max_drop
    )
    result["population_gate"] = population["gate"]
    if result["decision"] == "adopt" and not population["gate"]["pass"]:
        result["decision"] = "reject"
        result["reason"] = "最悪の相手層で退行したため不採用にしました（#304 v3）"
        exit_code = adoption_gate.EXIT_REJECT
    return result, exit_code


# {
#   "責務": {"run_cycle":"1回の改善 cycle を契機の判定・学習・採否の順に進め、記録を返す"},
#   "処理": ["plan_cycle で契機を判定する", "契機があれば train と evaluate を呼ぶ（#428 のリーグ学習データ投入の接続点）", "decide_adoption で採否を決める", "採用なら promoted を現在の版にする、不採用なら前の版を残す"],
#   "引数": {"finished_games_total": "累計の終了対局数", "last_trigger_total": "前回の契機時の累計", "every_n": "契機の間隔", "current_version": "現在採用中の版", "train": "学習を行い新しい版を返す callable（#428）", "evaluate": "同一条件で学習前後の統計を返す callable（#428）", "metric": "採否に使う指標名", "min_gain_text": "最小改善量", "min_games": "最小局数"},
#   "戻り値": {"record": "契機・採否・採用中の版を含む記録 dict"},
#   "エラー": {"TriggerError": "契機の値が不正な場合", "GateError": "採否の値が不正な場合"}
# }
def run_cycle(
    finished_games_total: int,
    last_trigger_total: int,
    every_n: int,
    current_version: str,
    train,
    evaluate,
    metric: str,
    min_gain_text: str,
    min_games: int,
) -> dict:
    plan = plan_cycle(finished_games_total, last_trigger_total, every_n)
    record = {
        "plan": plan,
        "current_version": current_version,
        "promoted_version": current_version,
    }
    if not plan.get("trigger"):
        record["decision"] = "skipped"
        return record
    # #428: リーグ対局の棋譜を学習データへ入れる部分。#428 の仕組みが入るまで、呼び出し側が callable で渡す。
    candidate_version = train()
    before, after = evaluate(candidate_version)
    result, exit_code = decide_adoption(metric, min_gain_text, min_games, before, after)
    record["candidate_version"] = candidate_version
    record["decision"] = result["decision"]
    record["result"] = result
    record["exit_code"] = exit_code
    if result["decision"] == "adopt":
        record["promoted_version"] = candidate_version
    return record
