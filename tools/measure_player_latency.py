#!/usr/bin/env python3
"""外部プロセス Player の通信余裕（transport_margin）を決めるための遅延測定。"""
import argparse
import subprocess
import sys
import time

# Player 側の最小実装。実際の AI が読み込みがちな標準モジュールも import する。
CHILD = (
    "import sys, json, random, pathlib, collections\n"
    "for line in sys.stdin:\n"
    "    json.loads(line)\n"
    "    print('{\"schema\":\"kadoka.player_action\",\"version\":1,\"type\":\"resign\"}', flush=True)\n"
)
REQUEST = '{"schema":"kadoka.player_observation","version":1,"sfen":"startpos"}\n'


# {
#   "責務": "1つの子の起動込み初回応答と継続応答の時間を測る",
#   "処理": "起動して要求を繰り返し送り、応答行までの経過を記録する",
#   "引数": {"turns": "継続応答の回数"},
#   "戻り値": "(初回応答 ms, 継続応答 ms の一覧)"
# }
def measure_session(turns):
    started = time.perf_counter()
    child = subprocess.Popen([sys.executable, "-c", CHILD], stdin=subprocess.PIPE,
                             stdout=subprocess.PIPE, text=True)
    samples = []
    first = 0.0
    for turn in range(turns + 1):
        sent = time.perf_counter()
        child.stdin.write(REQUEST)
        child.stdin.flush()
        child.stdout.readline()
        now = time.perf_counter()
        if turn == 0:
            first = (now - started) * 1000
        else:
            samples.append((now - sent) * 1000)
    child.stdin.close()
    child.wait()
    return first, samples


# {
#   "責務": "無負荷と CPU 競合の2条件で測定して表示する",
#   "処理": "競合条件では busy loop を起動し、測定後に停止する",
#   "引数": {"--sessions": "起動回数", "--turns": "1起動あたりの応答回数", "--load": "競合プロセス数"},
#   "戻り値": "なし（標準出力へ中央値・p99・最大値）"
# }
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sessions", type=int, default=100)
    parser.add_argument("--turns", type=int, default=200)
    parser.add_argument("--load", type=int, default=4)
    args = parser.parse_args()
    for load, sessions in ((0, args.sessions), (args.load, max(1, args.sessions // 5))):
        busy = [subprocess.Popen([sys.executable, "-c", "while True: pass"]) for _ in range(load)]
        try:
            firsts, turns = [], []
            for _ in range(sessions):
                first, samples = measure_session(args.turns)
                firsts.append(first)
                turns.extend(samples)
        finally:
            for process in busy:
                process.kill()
                process.wait()
        for label, values in (("first", firsts), ("turn", turns)):
            values.sort()
            print(f"load={load} {label}: n={len(values)} median={values[len(values) // 2]:.3f}ms "
                  f"p99={values[int(len(values) * 0.99)]:.3f}ms max={values[-1]:.3f}ms")


if __name__ == "__main__":
    main()
