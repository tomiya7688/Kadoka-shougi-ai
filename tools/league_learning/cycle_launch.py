#!/usr/bin/env python3
"""学習サイクルを契機で起動する CLI。累計の判定 → 学習データの書き出し → Dataset Registry への公開 → 学習コマンドを枠の中で実行、の順に進める。

学習本体（学習器）は main に無いため、学習コマンドは利用者が --train-cmd で指定します（既定値は置きません。依存: #43）。
学習前後の対局と採用判定は、match_pair.py・usi_match・adoption_gate.py の既存の手順で行います。
状態ファイルの累計は、書き出し・公開・学習がすべて成功したときだけ更新します（失敗時は次回に再び契機になります）。
"""

from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path

# tools/ と tools/league_learning/ を import できるようにする。
TOOLS_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS_DIR))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import learning_trigger  # noqa: E402
from learning_core import learn_slot  # noqa: E402
from learning_core import time_limit  # noqa: E402
from league_dataset import export_games  # noqa: E402
from league_dataset import registry_publish  # noqa: E402

# 終了コード。0 は起動して完了、1 は契機に達していない、2 は入力の不備、3 は段階の失敗。
EXIT_DONE = 0
EXIT_NO_TRIGGER = 1
EXIT_INPUT_ERROR = 2
EXIT_STEP_FAILED = 3


# {
#   "責務": {"LaunchError": "学習サイクルの起動に使う入力（学習コマンドなど）の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"LaunchError": "学習コマンドの形式が不正なとき送出される"}
# }
class LaunchError(ValueError):
    pass


# {
#   "責務": {"parse_train_cmd": "学習コマンドの JSON 配列を検査して argv の配列にする"},
#   "処理": ["JSON として読む", "非空の配列か検査する", "各要素が非空の文字列か検査する"],
#   "引数": {"text": "--train-cmd の値（例: [\"python3\", \"train.py\"]）"},
#   "戻り値": {"cmd": "検査を通った argv の配列"},
#   "副作用": {},
#   "エラー": {"LaunchError": "JSON でない、配列でない、空、または要素が非空の文字列でないとき"}
# }
def parse_train_cmd(text: str) -> list[str]:
    try:
        cmd = json.loads(text)
    except json.JSONDecodeError as error:
        raise LaunchError(f"--train-cmd は JSON の配列で指定してください: {error}") from error
    if not isinstance(cmd, list) or not cmd:
        raise LaunchError("--train-cmd は 1 個以上の要素を持つ JSON 配列で指定してください")
    for item in cmd:
        if not isinstance(item, str) or not item.strip():
            raise LaunchError("--train-cmd の要素は非空の文字列にしてください")
    return cmd


# {
#   "責務": {"build_export_args": "学習データの書き出しに使う引数を、export_games の CLI と同じ規則で作る"},
#   "処理": ["export_games の引数定義で解析する", "export_games の検査を通す"],
#   "引数": {"args": "launch の引数（games_files・out_dir・dataset_id・license・role を含む）"},
#   "戻り値": {"export_args": "export_games.export に渡せる名前空間"},
#   "副作用": {},
#   "エラー": {"ExportError": "dataset_id・license・role などの検査に失敗したとき"}
# }
def build_export_args(args: argparse.Namespace) -> argparse.Namespace:
    argv = [str(p) for p in args.games_files] + [
        "--out-dir", str(args.out_dir),
        "--dataset-id", args.dataset_id,
        "--license", args.license,
        "--role", args.role,
    ]
    export_args = export_games.build_parser().parse_args(argv)
    export_games.check_args(export_args)
    return export_args


# {
#   "責務": {"write_state": "状態ファイルを一時ファイル経由で原子的に書き換える"},
#   "処理": ["同じフォルダに一時ファイルを書く", "os.replace で置き換える"],
#   "引数": {"path": "状態 JSON のパス", "state": "書き込む累計の辞書"},
#   "戻り値": {},
#   "副作用": {"ファイル": "状態ファイルを上書きする"},
#   "エラー": {"OSError": "書き込みや置き換えに失敗したとき"}
# }
def write_state(path: Path, state: dict) -> None:
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_text(json.dumps(state, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    os.replace(tmp, path)


# {
#   "責務": {"launch": "契機を判定し、学習データを書き出して Registry へ公開し、学習コマンドを枠の中で実行して状態を更新する"},
#   "処理": ["状態と契機を判定し、契機に達していなければ no_trigger を返す", "公開 CLI の存在を確かめる", "export_games で学習データを書き出す", "Dataset Registry へ公開し、失敗したら学習しない", "学習コマンドを run_in_slot で実行し、結果を記録に追記する", "成功（終了 0 かつ時間超過なし）のときだけ累計を更新する"],
#   "引数": {"args": "parse_args の結果"},
#   "戻り値": {"outcome": "status（done・no_trigger・failed）、reason、dataset_id、exit_code を持つ辞書。起動した時は registry_dataset_id も持つ"},
#   "副作用": {"ファイル": "学習データ、Registry、記録ファイル、状態ファイルを書く", "プロセス": "公開 CLI と、学習コマンドを枠の中で起動する"},
#   "エラー": {"PublishError": "Registry への公開を拒否されたとき", "LaunchError": "学習コマンドの形式が不正なとき、または公開 CLI が無いとき", "TriggerError": "契機の入力が不正なとき", "ExportError": "学習データの書き出しに失敗したとき"}
# }
def launch(args: argparse.Namespace) -> dict:
    if args.every_n is not None and args.policy != "every_n":
        raise learning_trigger.TriggerError("--every-n は policy が every_n のときだけ指定できます")
    cmd = parse_train_cmd(args.train_cmd)
    state = learning_trigger.load_state(args.state)
    decision = learning_trigger.should_trigger(
        state["finished_games_total"],
        state["last_trigger_total"],
        args.policy,
        args.every_n,
    )
    if not decision["trigger"]:
        return {"status": "no_trigger", "reason": decision["reason"], "dataset_id": None, "exit_code": None}

    if not args.registry_cli.is_file():
        raise LaunchError(f"--registry-cli の実行ファイルがありません: {args.registry_cli}")
    export_args = build_export_args(args)
    manifest = export_games.export(export_args)
    registered = registry_publish.publish(args.registry_cli, args.registry_dir, args.out_dir, manifest)

    limit_sec = time_limit.time_limit_from_environ()
    result = learn_slot.run_in_slot(
        cmd,
        limit_sec,
        core=learn_slot.core_from_environ(),
        lock_path=os.environ.get(learn_slot.LOCK_ENV, learn_slot.DEFAULT_LOCK_PATH),
    )
    record = dict(
        result,
        dataset_id=manifest["dataset_id"],
        registry_dataset_id=registered,
        trigger_reason=decision["reason"],
    )
    learn_slot.append_result(str(args.record), record)
    if result["timed_out"] or result["exit_code"] != 0:
        return {
            "status": "failed",
            "reason": "学習コマンドが失敗したか、時間上限を超えたため、累計は更新しません",
            "dataset_id": manifest["dataset_id"],
            "registry_dataset_id": registered,
            "exit_code": result["exit_code"],
        }

    state["last_trigger_total"] = state["finished_games_total"]
    write_state(args.state, state)
    return {
        "status": "done",
        "reason": decision["reason"],
        "dataset_id": manifest["dataset_id"],
        "registry_dataset_id": registered,
        "exit_code": result["exit_code"],
    }


# {
#   "責務": {"parse_args": "コマンドラインの引数を読む"},
#   "処理": ["契機・状態・学習データ・学習コマンドの引数を定義する", "必須の項目は既定値を置かない"],
#   "引数": {"argv": "コマンドラインの引数の配列"},
#   "戻り値": {"args": "読み取った引数の名前空間"},
#   "エラー": {"SystemExit": "必須引数の欠落や不明な値のとき（argparse が終了コード 2 で終了する）"}
# }
def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="契機に達したら学習データを書き出し、学習コマンドを枠の中で実行します。")
    parser.add_argument("--state", required=True, type=Path, help="累計を持つ状態 JSON ファイル")
    parser.add_argument("--policy", required=True, choices=learning_trigger.POLICIES, help="契機の方式")
    parser.add_argument("--every-n", type=int, default=None, help="every_n のときの N（1以上の整数、必須）")
    parser.add_argument("--games-file", dest="games_files", action="append", required=True, type=Path, metavar="games.jsonl", help="入力の games.jsonl（1個以上、複数指定可）")
    parser.add_argument("--out-dir", required=True, type=Path, help="学習データの出力先")
    parser.add_argument("--dataset-id", required=True, help="Dataset ID（毎回の起動で新しい ID を指定する。既存の ID は上書きしない）")
    parser.add_argument("--license", required=True, help="利用条件（空文字不可。既定値はありません）")
    parser.add_argument("--role", required=True, choices=export_games.ROLES, help="用途")
    parser.add_argument("--registry-dir", required=True, type=Path, help="Dataset Registry の保存先（既定値はありません）")
    parser.add_argument("--registry-cli", required=True, type=Path, help="kadoka_dataset_publish の実行ファイル（CMake でビルドする）")
    parser.add_argument("--train-cmd", required=True, help="学習コマンドの JSON 配列（既定値はありません。学習本体は #43）")
    parser.add_argument("--record", required=True, type=Path, metavar="JSONL", help="実行結果を追記する JSON 行のファイル")
    return parser.parse_args(argv)


# {
#   "責務": {"main": "契機の判定から学習の実行までを行い、結果を JSON で出して終了コードを返す"},
#   "処理": ["引数を読む", "launch で段階を進める", "結果を JSON 1つで標準出力する"],
#   "引数": {"argv": "コマンドラインの引数の配列（省略時は sys.argv[1:]）"},
#   "戻り値": {"exit_code": "完了 0、契機なし 1、入力の不備 2、段階の失敗 3"},
#   "副作用": {"stdout": "結果の JSON を出す", "stderr": "失敗の理由を出す"}
# }
def main(argv: list[str] | None = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)
    try:
        outcome = launch(args)
    except (LaunchError, learning_trigger.TriggerError) as error:
        print(str(error), file=sys.stderr)
        return EXIT_INPUT_ERROR
    except (export_games.ExportError, registry_publish.PublishError, OSError, ValueError, RuntimeError) as error:
        print(f"段階の失敗: {error}", file=sys.stderr)
        return EXIT_STEP_FAILED
    print(json.dumps(outcome, ensure_ascii=False))
    if outcome["status"] == "no_trigger":
        return EXIT_NO_TRIGGER
    if outcome["status"] == "failed":
        return EXIT_STEP_FAILED
    return EXIT_DONE


if __name__ == "__main__":
    sys.exit(main())
