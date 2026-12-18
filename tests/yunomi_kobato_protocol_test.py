#!/usr/bin/env python3
"""湯のみコウモリの USI 対話を実エンジンで確かめる（#57・#58）。

使い方: yunomi_kobato_protocol_test.py <kadoka_yunomi_kobato> <kadoka_yunomi_sample_builder>
標準ライブラリだけで動く。
"""

import os
import subprocess
import sys
import tempfile

# {
#   "責務": {"run_engine": "エンジンを起動し、コマンド列を送って応答を集める"},
#   "処理": ["標準入力へコマンドを1行ずつ書く", "quit まで待つ", "標準出力の行を返す"],
#   "引数": {"engine": "エンジンの実行ファイル", "commands": "送る USI コマンドの列"},
#   "戻り値": {"lines": "標準出力の行の列"},
#   "エラー": {"AssertionError": "エンジンが異常終了した場合"}
# }
def run_engine(engine, commands):
    text = "\n".join(commands) + "\n"
    proc = subprocess.run(
        [engine],
        input=text,
        capture_output=True,
        text=True,
        timeout=120,
    )
    assert proc.returncode == 0, f"engine exit {proc.returncode}: {proc.stderr}"
    return proc.stdout.splitlines()


# {
#   "責務": {"check": "条件が偽なら失敗として例外を投げる"},
#   "引数": {"condition": "検証結果", "message": "失敗時の説明"},
#   "エラー": {"AssertionError": "condition が偽の場合"}
# }
def check(condition, message):
    if not condition:
        raise AssertionError(message)


def main(argv):
    engine, builder = argv[1], argv[2]
    with tempfile.TemporaryDirectory() as tmp:
        games = os.path.join(tmp, "games.txt")
        samples = os.path.join(tmp, "samples.jsonl")
        # 先手勝ちの対局 1 局（平手から 7g7f 3c3d 2g2f）
        with open(games, "w", encoding="utf-8") as f:
            f.write("1 7g7f 3c3d 2g2f\n")
        built = subprocess.run(
            [builder, "--games", games, "--out", samples],
            capture_output=True,
            text=True,
            timeout=120,
        )
        check(built.returncode == 0, f"builder failed: {built.stderr}")
        check("written samples: 3" in built.stdout, f"unexpected builder output: {built.stdout}")

        # 1) 未学習: 退避の αβ 探索で指す
        lines = run_engine(
            engine,
            ["usi", "isready", "position startpos moves 7g7f", "go nodes 2000", "quit"],
        )
        check("usiok" in lines and "readyok" in lines, "handshake")
        check("info string source alpha_beta" in lines, f"unlearned source: {lines}")
        check(any(line.startswith("bestmove ") and line != "bestmove resign" for line in lines), "unlearned bestmove")

        # 2) 学習済み: 同じ経路で学習した手（3c3d）を指す
        lines = run_engine(
            engine,
            [
                "usi",
                f"setoption name SampleFile value {samples}",
                "isready",
                "position startpos moves 7g7f",
                "go nodes 2000",
                "quit",
            ],
        )
        check("info string source trainer_history" in lines, f"learned source: {lines}")
        check("bestmove 3c3d" in lines, f"learned move: {lines}")

        # 3) 存在しないモデルは報告し、未学習の退避で指す
        lines = run_engine(
            engine,
            [
                "usi",
                f"setoption name SampleFile value {os.path.join(tmp, 'missing.jsonl')}",
                "isready",
                "position startpos moves 7g7f",
                "go nodes 2000",
                "quit",
            ],
        )
        check(any(line.startswith("info string SampleFile error") for line in lines), f"missing model report: {lines}")
        check("info string source alpha_beta" in lines, f"missing model fallback: {lines}")

    print("yunomi_kobato_protocol_test: all checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
