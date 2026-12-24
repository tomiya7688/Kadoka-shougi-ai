#!/usr/bin/env python3
"""1回の学習サイクルの記録（データセット・チェックポイント・学習前後の採用判定）を JSON に書き出す CLI。"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from datetime import datetime, timezone
from pathlib import Path

import adoption_gate

# 記録に使う終了コードは adoption_gate と同じ値にする。
EXIT_ADOPT = adoption_gate.EXIT_ADOPT
EXIT_REJECT = adoption_gate.EXIT_REJECT
EXIT_UNDETERMINED = adoption_gate.EXIT_UNDETERMINED


# {
#   "責務": {"CycleError": "記録の入力や出力の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"CycleError": "manifest の読み込み・検査、checkpoint-id の検査、記録の書き出しに失敗したとき送出される"}
# }
class CycleError(Exception):
    pass


# {
#   "責務": {"load_manifest": "export_games が出した manifest.json を読み、記録に使う項目を取り出す"},
#   "処理": ["ファイルを JSON として読む", "オブジェクトか検査する", "dataset_id と games_file_sha256 が空でない文字列か検査する"],
#   "引数": {"path": "manifest.json のパス"},
#   "戻り値": {"dataset": "dataset_id と games_file_sha256 を持つ辞書"},
#   "エラー": {"CycleError": "読めない、JSON でない、または項目が無い・不正なとき"}
# }
def load_manifest(path: Path) -> dict:
    try:
        with open(path, encoding="utf-8") as f:
            manifest = json.load(f)
    except OSError as error:
        raise CycleError(f"manifest を読めません: {path} ({error})") from error
    except ValueError as error:
        raise CycleError(f"manifest が JSON ではありません: {path} ({error})") from error
    if not isinstance(manifest, dict):
        raise CycleError(f"manifest がオブジェクトではありません: {path}")
    for key in ("dataset_id", "games_file_sha256"):
        value = manifest.get(key)
        if not isinstance(value, str) or not value.strip():
            raise CycleError(f"manifest の {key} が空でない文字列ではありません: {path}")
    return {
        "dataset_id": manifest["dataset_id"],
        "games_file_sha256": manifest["games_file_sha256"],
    }


# {
#   "責務": {"sha256_file": "ファイルの内容から SHA-256 の16進文字列を求める"},
#   "処理": ["ファイルをバイト列として読む", "SHA-256 を計算する"],
#   "引数": {"path": "ハッシュを求めるファイルのパス"},
#   "戻り値": {"digest": "64文字の16進文字列"},
#   "エラー": {"CycleError": "ファイルを読めないとき"}
# }
def sha256_file(path: Path) -> str:
    try:
        data = path.read_bytes()
    except OSError as error:
        raise CycleError(f"ファイルを読めません: {path} ({error})") from error
    return hashlib.sha256(data).hexdigest()


# {
#   "責務": {"check_checkpoint_id": "checkpoint-id が空でない文字列か検査する"},
#   "処理": ["前後の空白を除いて空でないか見る"],
#   "引数": {"checkpoint_id": "--checkpoint-id の値"},
#   "戻り値": {},
#   "エラー": {"CycleError": "空文字または空白だけのとき"}
# }
def check_checkpoint_id(checkpoint_id: str) -> None:
    if not checkpoint_id.strip():
        raise CycleError("--checkpoint-id は空文字にできません")


# {
#   "責務": {"build_record": "判定結果と入力の情報を1つの記録の辞書にまとめる"},
#   "処理": ["判定結果をそのまま judgement に入れる", "データセットと入力の項目を並べる", "採用を示す項目は作らない"],
#   "引数": {"dataset": "load_manifest の結果", "checkpoint_id": "チェックポイントID", "before_sha256": "学習前 summary.json の SHA-256", "after_sha256": "学習後 summary.json の SHA-256", "metric": "判定に使った指標名", "min_gain": "改善量の下限（Fraction）", "min_games": "必要な最少局数", "judgement": "judge の判定結果の辞書", "created_at": "UTC の ISO 8601 文字列"},
#   "戻り値": {"record": "記録の辞書"},
#   "エラー": {}
# }
def build_record(
    dataset: dict,
    checkpoint_id: str,
    before_sha256: str,
    after_sha256: str,
    metric: str,
    min_gain,
    min_games: int,
    judgement: dict,
    created_at: str,
) -> dict:
    return {
        "created_at": created_at,
        "dataset": {
            "dataset_id": dataset["dataset_id"],
            "games_file_sha256": dataset["games_file_sha256"],
        },
        "checkpoint_id": checkpoint_id,
        "inputs": {
            "before_summary_sha256": before_sha256,
            "after_summary_sha256": after_sha256,
            "metric": metric,
            # 判定の値と揃えるため、改善量の下限は float で記録する。
            "min_gain": float(min_gain),
            "min_games": min_games,
        },
        "judgement": judgement,
    }


# {
#   "責務": {"write_record": "記録の JSON を新しいファイルとして書き出す（既存のファイルは上書きしない）"},
#   "処理": ["既存のファイルがあればエラーにする", "排他的な新規作成で UTF-8 の JSON を書く"],
#   "引数": {"out_path": "記録ファイルのパス", "record": "build_record の辞書"},
#   "戻り値": {},
#   "副作用": {"out_path": "新しい記録ファイルを1つ作る"},
#   "エラー": {"CycleError": "既に存在するとき、または書き出せないとき"}
# }
def write_record(out_path: Path, record: dict) -> None:
    text = json.dumps(record, ensure_ascii=False, indent=2) + "\n"
    try:
        # "x" は既存ファイルがあれば失敗するため、確認と作成の間に作られても上書きしない。
        with open(out_path, "x", encoding="utf-8") as f:
            f.write(text)
    except FileExistsError as error:
        raise CycleError(f"--out が既に存在するため上書きしません: {out_path}") from error
    except OSError as error:
        raise CycleError(f"記録を書き出せません: {out_path} ({error})") from error


# {
#   "責務": {"build_parser": "learning_cycle_record の CLI 引数を定義する"},
#   "処理": ["必須の引数を定義する", "指標は既定値なしで adoption_gate の METRICS に限定する", "min-gain と min-games は adoption_gate と同じ検査を使う"],
#   "引数": {},
#   "戻り値": {"parser": "argparse.ArgumentParser"},
#   "エラー": {}
# }
def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="1回の学習サイクルの記録を作り、学習前後の結果から採用判定を行います。学習は起動しません。"
    )
    parser.add_argument("--dataset-manifest", required=True, type=Path, metavar="manifest.json", help="export_games が出した <dataset_id>.manifest.json")
    parser.add_argument("--checkpoint-id", required=True, help="学習に使ったチェックポイントのID（空文字は不可）")
    parser.add_argument("--before", required=True, type=Path, metavar="summary.json", help="学習前の summary.json（同じフォルダの games.jsonl を読む）")
    parser.add_argument("--after", required=True, type=Path, metavar="summary.json", help="学習後の summary.json（同じフォルダの games.jsonl を読む）")
    parser.add_argument("--metric", required=True, choices=adoption_gate.METRICS, help="判定に使う指標（既定値はありません）")
    parser.add_argument("--min-gain", required=True, type=adoption_gate.parse_min_gain, help="採用に必要な改善量の下限（0 以上の数）")
    parser.add_argument("--min-games", required=True, type=adoption_gate.parse_min_games, help="before と after の両方に必要な最少局数（1 以上）")
    parser.add_argument("--out", required=True, type=Path, metavar="record.json", help="書き出す記録ファイル（既存のファイルは上書きしない）")
    return parser


# {
#   "責務": {"run_cycle": "入力を検査し、採用判定を行い、記録を書き出す"},
#   "処理": ["manifest を読む", "checkpoint-id を検査する", "--out が無いことを確かめる", "学習前後の統計を読み判定する", "summary の sha256 を求める", "記録を作って書き出す"],
#   "引数": {"args": "argparse の結果"},
#   "戻り値": {"record": "書き出した記録の辞書", "exit_code": "判定の終了コード（adopt=0、reject=1、判定不能=2）"},
#   "副作用": {"out": "判定が終わった時に記録ファイルを1つ作る"},
#   "エラー": {"CycleError": "入力の不備、既存の --out、書き出し失敗のとき（記録は作らない）", "GateError": "summary や games.jsonl の読み込み・検査に失敗したとき（記録は作らない）"}
# }
def run_cycle(args: argparse.Namespace) -> tuple[dict, int]:
    dataset = load_manifest(args.dataset_manifest)
    check_checkpoint_id(args.checkpoint_id)
    if args.out.exists():
        raise CycleError(f"--out が既に存在するため上書きしません: {args.out}")
    before = adoption_gate.load_side(args.before)
    after = adoption_gate.load_side(args.after)
    judgement, exit_code = adoption_gate.judge(
        args.metric, args.min_gain, args.min_games, before, after
    )
    record = build_record(
        dataset=dataset,
        checkpoint_id=args.checkpoint_id,
        before_sha256=sha256_file(args.before),
        after_sha256=sha256_file(args.after),
        metric=args.metric,
        min_gain=args.min_gain,
        min_games=args.min_games,
        judgement=judgement,
        created_at=datetime.now(timezone.utc).isoformat(timespec="seconds"),
    )
    write_record(args.out, record)
    return record, exit_code


# {
#   "責務": {"main": "CLI を実行し、記録を書き出して判定の終了コードを返す"},
#   "処理": ["引数を解析する", "run_cycle で記録と判定を行う", "記録の JSON を標準出力へ出す", "入力の不備は標準エラーへ出し終了コード2を返す"],
#   "引数": {"argv": "コマンドライン引数（None なら sys.argv）"},
#   "戻り値": {"code": "終了コード（adopt=0、reject=1、判定不能・入力エラー=2）"},
#   "エラー": {"CycleError": "記録の入力・出力に失敗したとき（終了コード2）", "GateError": "採用判定の入力に失敗したとき（終了コード2）"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        record, exit_code = run_cycle(args)
    except (CycleError, adoption_gate.GateError) as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_UNDETERMINED
    print(json.dumps(record, ensure_ascii=False, indent=2))
    return exit_code


if __name__ == "__main__":
    sys.exit(main())
