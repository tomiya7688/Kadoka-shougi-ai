#!/usr/bin/env python3
"""usi_match の games.jsonl から、学習用の対局データ（games.jsonl）とマニフェストを書き出す。"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
from datetime import datetime, timezone
from pathlib import Path

# Dataset Registry v1 と同じ規則。小文字英数字・"_"・"-" のみ、1〜128文字。
DATASET_ID_PATTERN = re.compile(r"^[a-z0-9_-]{1,128}$")
# Windows の予約デバイス名は、ファイル名として使えないため ID にも使わない。
RESERVED_NAMES = frozenset(
    ["con", "prn", "aux", "nul"]
    + [f"com{i}" for i in range(1, 10)]
    + [f"lpt{i}" for i in range(1, 10)]
)
ROLES = ("training", "validation", "benchmark", "league_eval")
# 出力する対局データのキー。順序も出力に反映する。
GAME_KEYS = ("moves", "result", "reason", "plies")


# {
#   "責務": {"ExportError": "CLI の入力や入力ファイルの不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"ExportError": "入力の検査や読み込みに失敗したとき送出される"}
# }
class ExportError(Exception):
    pass


# {
#   "責務": {"validate_dataset_id": "dataset_id が規則を満たすか検査する"},
#   "処理": ["正規表現で文字種と長さを検査する", "Windows予約名でないか検査する"],
#   "引数": {"dataset_id": "検査する ID"},
#   "戻り値": {},
#   "エラー": {"ExportError": "規則に合わない ID のとき"}
# }
def validate_dataset_id(dataset_id: str) -> None:
    if not DATASET_ID_PATTERN.fullmatch(dataset_id):
        raise ExportError(
            "--dataset-id は小文字英数字・'_'・'-' のみ、1〜128文字で指定してください"
        )
    if dataset_id in RESERVED_NAMES:
        raise ExportError("--dataset-id に Windows の予約デバイス名は使えません")


# {
#   "責務": {"check_pair": "IDと版を対で指定する項目の組み合わせを検査する"},
#   "処理": ["両方未指定なら記録しないと決める", "片方だけ指定ならエラーにする", "指定値が空文字ならエラーにする"],
#   "引数": {"id_value": "モデルまたは相手のID（未指定は None）", "version_value": "版（未指定は None）", "label": "エラー表示に使う項目名"},
#   "戻り値": {"paired": "両方指定されたら True、両方未指定なら False"},
#   "エラー": {"ExportError": "片方だけ指定された時、または空文字の時"}
# }
def check_pair(id_value: str | None, version_value: str | None, label: str) -> bool:
    if id_value is None and version_value is None:
        return False
    if id_value is None or version_value is None:
        raise ExportError(f"{label} は ID と版を両方指定してください")
    if not id_value.strip() or not version_value.strip():
        raise ExportError(f"{label} の ID と版は空文字にできません")
    return True


# {
#   "責務": {"check_args": "CLI 引数の組み合わせと値を検査する"},
#   "処理": ["dataset_id を検査する", "license が空でないか検査する", "generator と opponent を対で検査する", "parent_dataset_id は未対応なので拒否する"],
#   "引数": {"args": "argparse の結果"},
#   "戻り値": {},
#   "エラー": {"ExportError": "いずれかの検査に失敗したとき"}
# }
def check_args(args: argparse.Namespace) -> None:
    validate_dataset_id(args.dataset_id)
    if not args.license.strip():
        raise ExportError("--license は空文字にできません（既定値はありません）")
    check_pair(args.generator_model_id, args.generator_model_version, "generator")
    check_pair(args.opponent_model_id, args.opponent_model_version, "opponent")
    if args.parent_dataset_id is not None:
        raise ExportError("--parent-dataset-id は未対応です")


# {
#   "責務": {"is_exportable": "1行の対局が学習用に書き出せるかを判定する"},
#   "処理": ["moves が配列か見る", "plies が整数で moves の長さと一致するか見る"],
#   "引数": {"row": "games.jsonl の1行を読んだ辞書"},
#   "戻り値": {"exportable": "書き出せる行なら True"},
#   "補足": ["moves のない古い行や、長さが一致しない行は対象外とする"]
# }
def is_exportable(row: dict) -> bool:
    moves = row.get("moves")
    if not isinstance(moves, list):
        return False
    plies = row.get("plies")
    # bool は int の一種なので除外する。
    if isinstance(plies, bool) or not isinstance(plies, int):
        return False
    return plies == len(moves)


# {
#   "責務": {"to_game_record": "対象行から出力用の対局データを作る"},
#   "処理": ["GAME_KEYS の順にキーを取り出す", "無いキーは null にする"],
#   "引数": {"row": "書き出し対象と判定された行"},
#   "戻り値": {"record": "moves・result・reason・plies だけを持つ辞書"}
# }
def to_game_record(row: dict) -> dict:
    return {key: row.get(key) for key in GAME_KEYS}


# {
#   "責務": {"fnv1a64": "文字列の FNV-1a 64bit を league_config の識別子の形式で返す（#548）"},
#   "処理": ["UTF-8 の各バイトを畳み込む", "fnv1a64: と16桁の16進数にする"],
#   "引数": {"text": "識別子を作る文字列"},
#   "戻り値": {"hash": "fnv1a64:<16桁の16進数>"}
# }
def fnv1a64(text: str) -> str:
    value = 14695981039346656037
    for byte in text.encode("utf-8"):
        value = ((value ^ byte) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return f"fnv1a64:{value:016x}"


# {
#   "責務": {"collect_league_config": "対局行のリーグ対局規則を検査して集める（#548）"},
#   "処理": ["両方のキーが無い行は何もしない", "規則の文字列と識別子の一致を確かめる", "識別子ごとに1件記録する"],
#   "引数": {"row": "書き出す対局の行", "configs": "識別子から規則の文字列への対応"},
#   "戻り値": {},
#   "副作用": {"configs": "規則を追加する"},
#   "エラー": {"ExportError": "片方のキーだけがある、または識別子が一致しないとき"}
# }
def collect_league_config(row: dict, configs: dict[str, str]) -> None:
    config_hash = row.get("league_config_hash")
    config_text = row.get("league_config")
    if config_hash is None and config_text is None:
        return
    if not isinstance(config_hash, str) or not isinstance(config_text, str) or fnv1a64(config_text) != config_hash:
        raise ExportError("league_config と league_config_hash が一致しません")
    configs[config_hash] = config_text


# {
#   "責務": {"load_games": "games.jsonl を読み、書き出す対局と除外数を集める"},
#   "処理": ["各ファイルを行ごとに読む", "空行は無視する", "JSON として読めない行はエラーにする", "書き出し対象は収集し、対象外は数える"],
#   "引数": {"paths": "games.jsonl のパスの列", "configs": "指定した時、書き出す行のリーグ対局規則を集める辞書"},
#   "戻り値": {"games": "書き出す対局データの配列", "skipped_count": "対象外の行数"},
#   "エラー": {"ExportError": "ファイルが読めない、または JSON として不正な行があるとき"},
#   "補足": ["不正な行を黙って飛ばすと、データを失ったことに気づけないためエラーにする"]
# }
def load_games(paths: list[Path], configs: dict[str, str] | None = None) -> tuple[list[dict], int]:
    games: list[dict] = []
    skipped_count = 0
    for path in paths:
        try:
            lines = path.read_text(encoding="utf-8").splitlines()
        except OSError as error:
            raise ExportError(f"読み込めません: {path}: {error}") from error
        for line_no, line in enumerate(lines, start=1):
            if not line.strip():
                continue
            try:
                row = json.loads(line)
            except json.JSONDecodeError as error:
                raise ExportError(f"JSON として不正な行です: {path}:{line_no}") from error
            if not isinstance(row, dict):
                raise ExportError(f"オブジェクトではない行です: {path}:{line_no}")
            if is_exportable(row):
                if configs is not None:
                    collect_league_config(row, configs)
                games.append(to_game_record(row))
            else:
                skipped_count += 1
    return games, skipped_count


# {
#   "責務": {"encode_games": "対局データを games.jsonl の本文（UTF-8）にする"},
#   "処理": ["1局ずつ JSON 1行にする", "改行で連結する"],
#   "引数": {"games": "書き出す対局データの配列"},
#   "戻り値": {"data": "UTF-8 のバイト列"}
# }
def encode_games(games: list[dict]) -> bytes:
    lines = [json.dumps(game, ensure_ascii=False, separators=(",", ":")) for game in games]
    text = "".join(line + "\n" for line in lines)
    return text.encode("utf-8")


# {
#   "責務": {"build_manifest": "出自を記録するマニフェストの辞書を作る"},
#   "処理": ["固定項目を入れる", "generator と opponent は指定された時だけ入れる"],
#   "引数": {"args": "検査済みの CLI 引数", "games_sha256": "games.jsonl の SHA-256", "game_count": "書き出した局数", "skipped_count": "対象外の行数", "created_at": "UTC 秒精度の作成日時"},
#   "戻り値": {"manifest": "マニフェストの辞書"}
# }
def build_manifest(
    args: argparse.Namespace,
    games_sha256: str,
    game_count: int,
    skipped_count: int,
    created_at: str,
) -> dict:
    manifest: dict = {
        "dataset_id": args.dataset_id,
        "source_type": "self_play",
    }
    if check_pair(args.generator_model_id, args.generator_model_version, "generator"):
        manifest["generator_model_id"] = args.generator_model_id
        manifest["generator_model_version"] = args.generator_model_version
    if check_pair(args.opponent_model_id, args.opponent_model_version, "opponent"):
        manifest["opponent_model_id"] = args.opponent_model_id
        manifest["opponent_model_version"] = args.opponent_model_version
    manifest["generation"] = 0
    manifest["created_at"] = created_at
    manifest["license"] = args.license
    manifest["role"] = args.role
    manifest["games_file_sha256"] = games_sha256
    manifest["game_count"] = game_count
    manifest["skipped_count"] = skipped_count
    return manifest


# {
#   "責務": {"export": "games.jsonl とマニフェストを出力先へ書き出す"},
#   "処理": ["入力を読み対象行を集める", "対象が0件ならファイルを作らずエラーにする", "既存の出力があれば上書きせずエラーにする", "games.jsonl を書き、その SHA-256 を求める", "マニフェストを書く"],
#   "引数": {"args": "検査済みの CLI 引数"},
#   "戻り値": {"manifest": "書き出したマニフェストの辞書"},
#   "副作用": {"出力先": "--out-dir に games.jsonl と manifest.json を作る（無ければディレクトリも作る）"},
#   "エラー": {"ExportError": "全行が対象外のとき、出力が既に存在するとき、読み込みに失敗したとき"}
# }
def export(args: argparse.Namespace) -> dict:
    configs: dict[str, str] = {}
    games, skipped_count = load_games([Path(p) for p in args.games_files], configs)
    if not games:
        raise ExportError("書き出せる対局が1件もありません（全行がスキップされました）")

    out_dir = Path(args.out_dir)
    games_path = out_dir / f"{args.dataset_id}.games.jsonl"
    manifest_path = out_dir / f"{args.dataset_id}.manifest.json"
    # 既存の出自を黙って書き換えないように、上書きは行わない。
    for target in (games_path, manifest_path):
        if target.exists():
            raise ExportError(f"既に存在するため上書きしません: {target}")

    data = encode_games(games)
    games_sha256 = hashlib.sha256(data).hexdigest()
    created_at = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    manifest = build_manifest(args, games_sha256, len(games), skipped_count, created_at)
    # 規則の記録がある時だけ追加し、従来の入力の出力は変えない（#548）。
    if configs:
        manifest["league_configs"] = [{"hash": key, "config": configs[key]} for key in sorted(configs)]

    out_dir.mkdir(parents=True, exist_ok=True)
    games_path.write_bytes(data)
    manifest_text = json.dumps(manifest, ensure_ascii=False, indent=2) + "\n"
    manifest_path.write_text(manifest_text, encoding="utf-8")
    return manifest


# {
#   "責務": {"build_parser": "CLI の引数定義を作る"},
#   "処理": ["位置引数と必須オプションを定義する", "未対応の --parent-dataset-id も受けて後で拒否する"],
#   "引数": {},
#   "戻り値": {"parser": "argparse のパーサ"}
# }
def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="usi_match の games.jsonl から学習用対局データとマニフェストを書き出します。"
    )
    parser.add_argument("games_files", nargs="+", metavar="games.jsonl", help="入力の games.jsonl（1個以上）")
    parser.add_argument("--out-dir", required=True, help="出力先ディレクトリ（無ければ作成）")
    parser.add_argument("--dataset-id", required=True, help="Dataset ID（小文字英数字・'_'・'-'、1〜128文字）")
    parser.add_argument("--license", required=True, help="利用条件（空文字不可。既定値はありません）")
    parser.add_argument("--role", required=True, choices=ROLES, help="用途")
    parser.add_argument("--generator-id", dest="generator_model_id", default=None, help="生成モデルのID（版と対で指定）")
    parser.add_argument("--generator-version", dest="generator_model_version", default=None, help="生成モデルの版（IDと対で指定）")
    parser.add_argument("--opponent-id", dest="opponent_model_id", default=None, help="対戦相手のID（版と対で指定）")
    parser.add_argument("--opponent-version", dest="opponent_model_version", default=None, help="対戦相手の版（IDと対で指定）")
    # 未対応の機能。指定されたら check_args でエラーにする。
    parser.add_argument("--parent-dataset-id", default=None, help=argparse.SUPPRESS)
    return parser


# {
#   "責務": {"main": "CLI を実行し、終了コードを返す"},
#   "処理": ["引数を解析する", "引数を検査する", "書き出しを実行する", "エラーは stderr に出して終了コード1を返す"],
#   "引数": {"argv": "コマンドライン引数（None なら sys.argv）"},
#   "戻り値": {"code": "終了コード（0 は成功、1 は処理エラー、2 は引数エラー）"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        check_args(args)
        manifest = export(args)
    except ExportError as error:
        print(f"エラー: {error}", file=sys.stderr)
        return 1
    print(
        f"書き出しました: dataset_id={manifest['dataset_id']} "
        f"game_count={manifest['game_count']} skipped_count={manifest['skipped_count']}"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
