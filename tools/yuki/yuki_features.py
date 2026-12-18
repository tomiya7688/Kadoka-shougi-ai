#!/usr/bin/env python3
"""雪の村の死神ユキムラの特徴抽出（Issue #305）。局面（SFEN）から NNUE の特徴番号を作る。C++ の kadoka_yuki（tools/yuki_search）と同じ番号付けでなければならない。"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

FEATURE_SET = "kadoka.yuki_features.king_bucket9_psq.v1"
KING_BUCKETS = 9
PIECE_KINDS = 13
BOARD_FEATURES = 2 * KING_BUCKETS * 2 * PIECE_KINDS * 81
HAND_FEATURES = 2 * 7 * 18
SIDE_FEATURE = BOARD_FEATURES + HAND_FEATURES
# 玉位置に依存しない駒の位置の特徴（先手の向きの絶対位置。色 x 駒種13 x 81）。少ない教師データでも駒の価値を学べるようにする。
PIECE_SQUARE_BASE = SIDE_FEATURE + 1
PIECE_SQUARE_FEATURES = 2 * PIECE_KINDS * 81
FEATURE_COUNT = PIECE_SQUARE_BASE + PIECE_SQUARE_FEATURES
EXIT_OK = 0
EXIT_INVALID = 3
# 駒の文字から、玉を除いた0..12の種別番号。歩・香・桂・銀・金・角・飛、と金・成香・成桂・成銀・馬・竜の順。
_BASE = {"P": 0, "L": 1, "N": 2, "S": 3, "G": 4, "B": 5, "R": 6}
_PROMOTED = {"P": 7, "L": 8, "N": 9, "S": 10, "B": 11, "R": 12}
_HAND_ORDER = "PLNSGBR"


# {
#   "責務": {"FeatureError": "SFEN や教師データの不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"FeatureError": "SFEN が読めない、教師の形が不正なときに送出される"}
# }
class FeatureError(Exception):
    pass


# {
#   "責務": {"parse_sfen": "SFEN を盤・持駒・手番へ分解する"},
#   "処理": ["盤を段ごとに読む（段は1が上、筋は9から1の順）", "持駒を数える", "手番を読む"],
#   "引数": {"sfen": "SFEN（盤 手番 持駒 手数）"},
#   "戻り値": {"board": "81要素（段優先の番号 (段-1)*9+(筋-1) → (色0=先手1=後手, 種別文字, 成りか) か None）", "hands": "{(色, 駒文字): 枚数}", "side": "0=先手番 1=後手番"},
#   "エラー": {"FeatureError": "形式が不正なとき"}
# }
def parse_sfen(sfen: str):
    parts = sfen.split()
    if len(parts) < 3:
        raise FeatureError(f"SFEN の項目が足りません: {sfen}")
    rows = parts[0].split("/")
    if len(rows) != 9:
        raise FeatureError(f"SFEN の段が 9 ではありません: {sfen}")
    board = [None] * 81
    for rank_index, row in enumerate(rows):
        file = 9
        promoted = False
        for ch in row:
            if ch.isdigit():
                file -= int(ch)
            elif ch == "+":
                promoted = True
            else:
                upper = ch.upper()
                if upper not in _BASE and upper != "K":
                    raise FeatureError(f"SFEN の駒が不正です: {ch}")
                if file < 1:
                    raise FeatureError(f"SFEN の段が長すぎます: {row}")
                color = 0 if ch.isupper() else 1
                board[rank_index * 9 + (file - 1)] = (color, upper, promoted)
                promoted = False
                file -= 1
        if file != 0:
            raise FeatureError(f"SFEN の段の幅が 9 ではありません: {row}")
    if parts[1] not in ("b", "w"):
        raise FeatureError(f"SFEN の手番が不正です: {parts[1]}")
    hands: dict = {}
    if parts[2] != "-":
        count = ""
        for ch in parts[2]:
            if ch.isdigit():
                count += ch
            else:
                if ch.upper() not in _BASE or ch.upper() == "K":
                    raise FeatureError(f"SFEN の持駒が不正です: {ch}")
                key = (0 if ch.isupper() else 1, ch.upper())
                hands[key] = hands.get(key, 0) + (int(count) if count else 1)
                count = ""
    return board, hands, 0 if parts[1] == "b" else 1


# {
#   "責務": {"king_bucket": "玉の升を 3x3 のバケット(0..8)にする（後手は盤を 180 度回す）"},
#   "処理": ["視点が後手なら筋と段を反転する", "筋と段を 3 で割ってバケットにする"],
#   "引数": {"index": "升の番号 (段-1)*9+(筋-1)", "viewer": "見る側 0=先手 1=後手"},
#   "戻り値": {"bucket": "バケット番号"}
# }
def king_bucket(index: int, viewer: int) -> int:
    rank, file = index // 9 + 1, index % 9 + 1
    if viewer == 1:
        rank, file = 10 - rank, 10 - file
    return ((file - 1) // 3) * 3 + (rank - 1) // 3


# {
#   "責務": {"collect_features": "SFEN から有効な特徴番号を昇順で返す"},
#   "処理": ["両玉の位置からバケットを決める", "盤上の駒ごとに両視点の特徴を作る", "持駒を温度計の形で加える", "後手番なら手番の特徴を加える"],
#   "引数": {"sfen": "SFEN"},
#   "戻り値": {"features": "昇順の特徴番号の配列"},
#   "エラー": {"FeatureError": "SFEN が不正なとき"}
# }
def collect_features(sfen: str) -> list[int]:
    board, hands, side = parse_sfen(sfen)
    kings = [-1, -1]
    for index, cell in enumerate(board):
        if cell is not None and cell[1] == "K":
            kings[cell[0]] = index
    buckets = [king_bucket(kings[v], v) if kings[v] >= 0 else -1 for v in (0, 1)]
    features: list[int] = []
    for index, cell in enumerate(board):
        if cell is None or cell[1] == "K":
            continue
        color, letter, promoted = cell
        kind = _PROMOTED[letter] if promoted else _BASE[letter]
        features.append(PIECE_SQUARE_BASE + (color * PIECE_KINDS + kind) * 81 + index)
        for viewer in (0, 1):
            if buckets[viewer] < 0:
                continue
            rank, file = index // 9 + 1, index % 9 + 1
            if viewer == 1:
                rank, file = 10 - rank, 10 - file
            oriented = (rank - 1) * 9 + (file - 1)
            rel = 0 if color == viewer else 1
            features.append(((((viewer * KING_BUCKETS + buckets[viewer]) * 2 + rel) * PIECE_KINDS + kind) * 81) + oriented)
    for (owner, letter), count in hands.items():
        for nth in range(1, min(count, 18) + 1):
            features.append(BOARD_FEATURES + (owner * 7 + _HAND_ORDER.index(letter)) * 18 + (nth - 1))
    if side == 1:
        features.append(SIDE_FEATURE)
    return sorted(features)


# {
#   "責務": {"sample_from_row": "教師の1行（sfen と targets）を、学習用の行（features と targets）へ変える"},
#   "処理": ["特徴を作る", "教師の評価値（手番側の視点の cp）を先手の視点へ直す"],
#   "引数": {"row": "sfen と targets（教師名→手番側の cp）を持つ辞書", "clip_cp": "評価値の絶対値の上限（None なら切らない）"},
#   "戻り値": {"sample": "features と targets（先手の視点の cp）を持つ辞書"},
#   "エラー": {"FeatureError": "項目が足りない、または評価値が整数でないとき"}
# }
def sample_from_row(row: dict, clip_cp: int | None = None) -> dict:
    if not isinstance(row, dict) or "sfen" not in row or "targets" not in row:
        raise FeatureError("行に sfen と targets が必要です")
    _, _, side = parse_sfen(row["sfen"])
    targets = {}
    for name, value in row["targets"].items():
        if type(value) is not int:
            raise FeatureError(f"targets.{name} が整数ではありません")
        value = -value if side == 1 else value
        if clip_cp is not None:
            value = max(-clip_cp, min(clip_cp, value))
        targets[name] = value
    return {"features": collect_features(row["sfen"]), "targets": targets}


# {
#   "責務": {"main": "特徴の表示（features）と教師データの変換（dataset）の CLI を実行する"},
#   "処理": ["引数を読む", "コマンドに応じて出力する"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "成功は 0、不備は 3"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="ユキムラの特徴抽出")
    sub = parser.add_subparsers(dest="command", required=True)
    feat = sub.add_parser("features")
    feat.add_argument("--sfen", required=True)
    data = sub.add_parser("dataset", help="kadoka_yuki_datagen の出力を学習用の行へ変換する")
    data.add_argument("--input", required=True, type=Path, nargs="+")
    data.add_argument("--clip-cp", type=int, default=None, help="評価値の絶対値の上限（省略時は切らない）")
    data.add_argument("--out", required=True, type=Path, help="出力先（既存ファイルは上書きしません）")
    fixed = sub.add_parser("fixed", help="kadoka_yuki_datagen の出力を固定局面（yuki_bench の入力。探索ベンチ用に sfen も持つ）へ変換する")
    fixed.add_argument("--input", required=True, type=Path)
    fixed.add_argument("--target", required=True, help="label に使う教師名（例: search_result）")
    fixed.add_argument("--clip-cp", type=int, default=None)
    fixed.add_argument("--out", required=True, type=Path, help="出力先（既存ファイルは上書きしません）")
    args = parser.parse_args(argv)
    try:
        if args.command == "fixed":
            if args.out.exists():
                raise FeatureError(f"出力先が既に存在します（上書きしません）: {args.out}")
            lines = [line for line in args.input.read_text(encoding="utf-8").splitlines() if line.strip()]
            with open(args.out, "w", encoding="utf-8") as out:
                for number, line in enumerate(lines, 1):
                    row = json.loads(line)
                    sample = sample_from_row(row, args.clip_cp)
                    if args.target not in sample["targets"]:
                        raise FeatureError(f"{number} 行目に教師 {args.target} がありません")
                    out.write(json.dumps({"id": f"fixed-{number:04d}", "sfen": row["sfen"], "features": sample["features"], "label": sample["targets"][args.target]}) + "\n")
            print(f"{len(lines)} 件を書きました: {args.out}")
            return EXIT_OK
        if args.command == "features":
            print(json.dumps({"features": collect_features(args.sfen)}))
            return EXIT_OK
        if args.out.exists():
            raise FeatureError(f"出力先が既に存在します（上書きしません）: {args.out}")
        count = 0
        with open(args.out, "w", encoding="utf-8") as out:
            for path in args.input:
                for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
                    if not line.strip():
                        continue
                    try:
                        out.write(json.dumps(sample_from_row(json.loads(line), args.clip_cp)) + "\n")
                    except (json.JSONDecodeError, FeatureError) as error:
                        raise FeatureError(f"{path} の {number} 行目: {error}") from error
                    count += 1
        print(f"{count} 件を書きました: {args.out}")
        return EXIT_OK
    except (FeatureError, OSError) as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_INVALID


if __name__ == "__main__":
    sys.exit(main())
