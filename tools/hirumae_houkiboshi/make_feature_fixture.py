#!/usr/bin/env python3
"""C++ の特徴量（state_features）と Python の特徴量が一致するかを確かめる fixture を作る（#308）。

usi_match の games.jsonl の 1 局から、先頭の指定手数までの手順と、各手数の Python 特徴量を書き出す。
出力された JSON は tests/hirumae_houkiboshi/fixtures に置き、C++ の単体テストが読む。
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import game_replay as gr  # noqa: E402
import learner as ln  # noqa: E402


# {
#   "責務": {"build_fixture": "1 局の記録から、手順と、定跡の後の各手数の特徴量と確率の fixture を作る"},
#   "処理": ["局の記録を再生して特徴量を得る", "先頭 plies 手分の手順と特徴量を切り出す"],
#   "引数": {"record": "usi_match の 1 局分の記録", "plies": "切り出す手数（1 以上）", "checkpoint": "予測に使うチェックポイントのパス"},
#   "戻り値": {"fixture": "moves（USI の手順）、start_ply、features と probs（手数ごと）を含む辞書"},
#   "エラー": {"ValueError": "手数が 1 未満、または局が手数より短い時に送出される"}
# }
def build_fixture(record: dict, plies: int, checkpoint: Path) -> dict:
    if plies < 1:
        raise ValueError("手数は 1 以上で指定してください")
    # 特徴量は開始局面ではなく、定跡（opening_moves）の後の局面から作られる。start_ply はその手数。
    start_ply = len(record.get("opening_moves", []))
    moves = list(record["moves"])
    if len(moves) < start_ply + plies:
        raise ValueError("局の手数が指定より短いです")
    replayed = gr.replay_game(record)
    rows = replayed["features"][: plies + 1]
    # 同じチェックポイントで Python が予測した確率も書き出し、C++ の予測と比べられるようにする。
    model, _ = ln.load_checkpoint(checkpoint)
    probs = model.predict_probs(rows)
    return {
        "moves": moves[: start_ply + plies],
        "start_ply": start_ply,
        "features": [row.tolist() for row in rows],
        "probs": [row.tolist() for row in probs],
    }


# {
#   "責務": {"main": "games.jsonl の 1 局から fixture の JSON ファイルを書き出す"},
#   "処理": ["引数を読む", "指定の局を取り出す", "fixture を作って書き出す"],
#   "引数": {"argv": "コマンドライン引数（入力・出力・局の番号・手数）"},
#   "戻り値": {"status": "正常終了なら 0"},
#   "副作用": ["出力ファイルを書く"],
#   "エラー": {"SystemExit": "引数や局の番号が不正な時"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("games", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--game-index", type=int, default=0)
    parser.add_argument("--plies", type=int, default=60)
    parser.add_argument("--checkpoint", type=Path, required=True)
    args = parser.parse_args(argv)
    records = [json.loads(line) for line in args.games.read_text(encoding="utf-8").splitlines() if line.strip()]
    if not 0 <= args.game_index < len(records):
        parser.error("局の番号が範囲外です")
    fixture = build_fixture(records[args.game_index], args.plies, args.checkpoint)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(fixture, ensure_ascii=False), encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
