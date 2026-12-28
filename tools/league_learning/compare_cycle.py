#!/usr/bin/env python3
"""学習前後の対局・採用判定・記録・採用中チェックポイントの更新を、続けて自動で行う CLI（Issue #428）。

対局は usi_match、判定は adoption_gate、記録は learning_cycle_record の部品を使います。
採用（adopt）のときだけ「採用中」ファイルを書き換えます。戻す・判定不能・失敗のときは書き換えないため、
悪化した更新は使われません。学習そのものは行いません。
"""

from __future__ import annotations

import argparse
import json
import os
import sys
from datetime import datetime, timezone
from pathlib import Path

# tools/ と tools/league_learning/ を import できるようにする。
TOOLS_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS_DIR))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import adoption_gate  # noqa: E402
import cycle_launch  # noqa: E402
import learning_cycle_record  # noqa: E402
import match_pair  # noqa: E402
from learning_core import learn_slot  # noqa: E402
from learning_core import time_limit  # noqa: E402

# 同じリポジトリの対局ランナー。
DEFAULT_USI_MATCH = TOOLS_DIR / "usi_match" / "usi_match.py"
# 自動比較で使える指標。危険手率は外部の危険判定ファイルが要るため、ここでは扱わない。
METRICS = tuple(name for name in adoption_gate.METRICS if name != adoption_gate.DANGER_METRIC)
# 学習前後を同じ計算資源にそろえるため、対局は1局ずつ進める（1コア固定の枠で並列にすると持ち時間が変わる）。
MATCH_JOBS = 1
# 終了コード。0 は採用、1 は戻す、2 は判定不能・入力の不備、3 は対局の失敗。
EXIT_ADOPT = adoption_gate.EXIT_ADOPT
EXIT_REJECT = adoption_gate.EXIT_REJECT
EXIT_UNDETERMINED = adoption_gate.EXIT_UNDETERMINED
EXIT_STEP_FAILED = 3


# {
#   "責務": {"CompareError": "自動比較の入力の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"CompareError": "指標の指定や採用中ファイルが不正なとき送出される"}
# }
class CompareError(ValueError):
    pass


# {
#   "責務": {"MatchFailed": "学習前後の対局が失敗または時間超過したことを表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"MatchFailed": "usi_match が 0 以外で終了したか、時間上限を超えたとき送出される"}
# }
class MatchFailed(RuntimeError):
    pass


# {
#   "責務": {"collect_guards": "--guard の指定を、重複と対象外の指標を拒否して辞書にする"},
#   "処理": ["目的指標と同じ指標を拒否する", "重複を拒否する", "自動比較で扱わない指標を拒否する"],
#   "引数": {"metric": "目的指標名", "items": "(指標名, 許容量) の配列。None なら指定なし"},
#   "戻り値": {"guards": "指標名から許容量への辞書。指定が無ければ None"},
#   "エラー": {"CompareError": "指定が不正なとき"}
# }
def collect_guards(metric: str, items: list | None) -> dict | None:
    guards: dict = {}
    for name, tolerance in items or []:
        if name == metric or name in guards or name not in METRICS:
            raise CompareError(f"--guard の指標が不正です（目的指標と同じ・重複・対象外）: {name}")
        guards[name] = tolerance
    return guards or None


# {
#   "責務": {"check_adopted": "比較の基準（学習前）が、いま採用中のチェックポイントと一致するか検査する"},
#   "処理": ["採用中ファイルが無ければ初回として通す", "checkpoint_id と eval_dir が学習前の指定と一致するか調べる"],
#   "引数": {"path": "採用中ファイルの場所", "checkpoint_before": "学習前のチェックポイントID", "before_eval_dir": "学習前の評価先"},
#   "戻り値": {},
#   "エラー": {"CompareError": "読めない、または学習前の指定が採用中と違うとき"}
# }
def check_adopted(path: Path, checkpoint_before: str, before_eval_dir: str) -> None:
    if not path.exists():
        return
    try:
        adopted = json.loads(path.read_text(encoding="utf-8"))
        current = (adopted["checkpoint_id"], adopted["eval_dir"])
    except (OSError, ValueError, KeyError, TypeError) as error:
        raise CompareError(f"採用中ファイルを読めません: {path} ({error})") from error
    if current != (checkpoint_before, before_eval_dir):
        raise CompareError(f"学習前の指定が、採用中のチェックポイントと一致しません: 採用中={current}")


# {
#   "責務": {"run_match": "usi_match を学習の枠の中で1回実行し、summary.json の場所を返す"},
#   "処理": ["時間上限と固定コアを環境変数から読む", "run_in_slot で usi_match を jobs=1 で実行する", "終了コードと時間超過を検査する"],
#   "引数": {"usi_match": "対局ランナーのスクリプト", "config": "対局設定の JSON", "out_dir": "対局結果の出力先"},
#   "戻り値": {"summary": "summary.json のパス"},
#   "副作用": {"プロセス": "対局ランナーを起動する", "ファイル": "out_dir に対局結果を書く"},
#   "エラー": {"MatchFailed": "失敗または時間超過のとき"}
# }
def run_match(usi_match: Path, config: Path, out_dir: Path) -> Path:
    cmd = [sys.executable, str(usi_match), "--config", str(config), "--out", str(out_dir), "--jobs", str(MATCH_JOBS)]
    result = learn_slot.run_in_slot(
        cmd,
        time_limit.time_limit_from_environ(),
        core=learn_slot.core_from_environ(),
        lock_path=os.environ.get(learn_slot.LOCK_ENV, learn_slot.DEFAULT_LOCK_PATH),
    )
    if result["timed_out"] or result["exit_code"] != 0:
        raise MatchFailed(f"対局が失敗しました: {config}（exit_code={result['exit_code']}、timed_out={result['timed_out']}）")
    return out_dir / "summary.json"


# {
#   "責務": {"compare": "学習前後を同じ条件で対局させ、判定して記録し、採用のときだけ採用中ファイルを更新する"},
#   "処理": [
#     "入力（チェックポイントID・manifest・guard・採用中ファイル）を対局の前に検査する",
#     "新しい出力先に before.json と after.json を作る",
#     "学習前、学習後の順に対局する",
#     "adoption_gate の judge で判定する",
#     "データセット・チェックポイント・設定のハッシュ・判定を record.json に書く",
#     "adopt のときだけ採用中ファイルを原子的に書き換える"
#   ],
#   "引数": {"args": "parse_args の結果"},
#   "戻り値": {"record": "書いた記録の辞書", "exit_code": "adopt=0、reject=1、判定不能=2"},
#   "副作用": {"ファイル": "out-dir に設定・対局結果・記録を書き、adopt のとき採用中ファイルを置き換える", "プロセス": "対局ランナーを2回起動する"},
#   "エラー": {"CompareError": "入力の不備", "MatchFailed": "対局の失敗", "CycleError": "manifest や記録の失敗", "GateError": "対局結果の読み込み失敗", "MatchPairError": "対局設定の不備"}
# }
def compare(args: argparse.Namespace) -> tuple[dict, int]:
    learning_cycle_record.check_checkpoint_id(args.checkpoint_before)
    learning_cycle_record.check_checkpoint_id(args.checkpoint_after)
    guards = collect_guards(args.metric, args.guard)
    dataset = learning_cycle_record.load_manifest(args.dataset_manifest)
    check_adopted(args.adopted, args.checkpoint_before, args.before_eval_dir)
    base = json.loads(args.base.read_text(encoding="utf-8"))
    pair = match_pair.build_pair(base, args.before_eval_dir, args.after_eval_dir)
    if args.out_dir.exists():
        raise CompareError(f"--out-dir が既に存在するため上書きしません: {args.out_dir}")
    configs = match_pair.write_pair(args.out_dir, pair)

    summaries = [
        run_match(args.usi_match, config, args.out_dir / name)
        for config, name in zip(configs, ("before", "after"))
    ]
    before, after = (adoption_gate.load_side(path) for path in summaries)
    judgement, exit_code = adoption_gate.judge(
        args.metric, args.min_gain, args.min_games, before, after, guards
    )
    record = learning_cycle_record.build_record(
        dataset=dataset,
        checkpoint_id=args.checkpoint_after,
        before_sha256=learning_cycle_record.sha256_file(summaries[0]),
        after_sha256=learning_cycle_record.sha256_file(summaries[1]),
        metric=args.metric,
        min_gain=args.min_gain,
        min_games=args.min_games,
        judgement=judgement,
        created_at=datetime.now(timezone.utc).isoformat(timespec="seconds"),
    )
    record["checkpoint_before"] = args.checkpoint_before
    record["eval_dirs"] = {"before": args.before_eval_dir, "after": args.after_eval_dir}
    record["match_configs_sha256"] = {
        "before": learning_cycle_record.sha256_file(configs[0]),
        "after": learning_cycle_record.sha256_file(configs[1]),
    }
    record["match_jobs"] = MATCH_JOBS
    record_path = args.out_dir / "record.json"
    learning_cycle_record.write_record(record_path, record)

    if exit_code == EXIT_ADOPT:
        args.adopted.parent.mkdir(parents=True, exist_ok=True)
        cycle_launch.write_state(args.adopted, {
            "checkpoint_id": args.checkpoint_after,
            "eval_dir": args.after_eval_dir,
            "record": str(record_path.resolve()),
        })
    return record, exit_code


# {
#   "責務": {"parse_args": "コマンドラインの引数を読む"},
#   "処理": ["対局条件・チェックポイント・判定の引数を定義する", "判定の値に既定値を置かない"],
#   "引数": {"argv": "コマンドラインの引数の配列"},
#   "戻り値": {"args": "読み取った引数の名前空間"},
#   "エラー": {"SystemExit": "必須引数の欠落や不正な値のとき（終了コード 2）"}
# }
def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="学習前後を同じ条件で対局させ、改善した更新だけを採用します。")
    parser.add_argument("--base", required=True, type=Path, metavar="config.json", help="基になる usi_match 設定（engines.a の options に EvalDir）")
    parser.add_argument("--before-eval-dir", required=True, help="学習前（採用中）の評価ファイルの場所")
    parser.add_argument("--after-eval-dir", required=True, help="学習後の評価ファイルの場所")
    parser.add_argument("--checkpoint-before", required=True, help="学習前のチェックポイントID")
    parser.add_argument("--checkpoint-after", required=True, help="学習後のチェックポイントID")
    parser.add_argument("--dataset-manifest", required=True, type=Path, help="学習に使ったデータの manifest.json")
    parser.add_argument("--adopted", required=True, type=Path, help="採用中チェックポイントを持つ JSON（無ければ初回）")
    parser.add_argument("--out-dir", required=True, type=Path, help="新しい出力先（既存なら拒否）")
    parser.add_argument("--metric", required=True, choices=METRICS, help="目的指標")
    parser.add_argument("--min-gain", required=True, type=adoption_gate.parse_min_gain, help="採用に必要な改善量の下限")
    parser.add_argument("--min-games", required=True, type=adoption_gate.parse_min_games, help="前後それぞれに必要な最少局数")
    parser.add_argument("--guard", action="append", type=adoption_gate.parse_guard, metavar="METRIC=TOLERANCE", default=None, help="安全指標と許容量")
    parser.add_argument("--usi-match", type=Path, default=DEFAULT_USI_MATCH, help="対局ランナーのスクリプト")
    return parser.parse_args(argv)


# {
#   "責務": {"main": "自動比較を実行し、記録を1行の JSON で出して終了コードを返す"},
#   "処理": ["引数を読む", "compare を実行する", "失敗の種類ごとに終了コードを返す"],
#   "引数": {"argv": "コマンドラインの引数の配列（省略時は sys.argv[1:]）"},
#   "戻り値": {"exit_code": "adopt=0、reject=1、判定不能・入力の不備=2、対局の失敗=3"},
#   "副作用": {"stdout": "対局ランナーの出力の後に、記録の JSON を最後の1行で出す", "stderr": "失敗の理由を出す"}
# }
def main(argv: list[str] | None = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)
    try:
        record, exit_code = compare(args)
    except (MatchFailed, learn_slot.SlotBusyError) as error:
        print(f"段階の失敗: {error}", file=sys.stderr)
        return EXIT_STEP_FAILED
    except (ValueError, OSError, learning_cycle_record.CycleError, adoption_gate.GateError) as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_UNDETERMINED
    print(json.dumps(record, ensure_ascii=False), flush=True)
    return exit_code


if __name__ == "__main__":
    sys.exit(main())
