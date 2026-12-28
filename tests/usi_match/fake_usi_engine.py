#!/usr/bin/env python3
"""テスト用の偽 USI エンジン。決められた応答を返す。"""

import argparse
import queue
import sys
import threading
import time

# 開始局面生成用の候補手（実在の合法手かどうかは問わない）
POOL = ["7g7f", "2g2f", "6i7h", "5i6h", "3g3f", "1g1f"]


# {
#   "責務": {"main": "USI の標準入出力を処理し、モードに応じて終局応答を返す"},
#   "処理": ["引数を解析する（--weights は受け取るだけで使わない）", "標準入力を 1 行ずつ処理する", "go では局面の手数に応じて応答する"],
#   "引数": {},
#   "戻り値": []
# }
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mode", default="play", choices=["play", "resign", "win", "none", "timeout", "crash", "exit_on_setoption"])
    ap.add_argument("--at-ply", type=int, default=0)
    ap.add_argument("--delay-ms", type=int, default=0)
    # 指定すると、遅延中に stop を受けた時点で応答を返す
    ap.add_argument("--honor-stop", action="store_true")
    # 受け取った go の行を、このファイルへ追記する（送られた時間の検査用）
    ap.add_argument("--log-go", default="")
    # 重み指定は受け取るだけで使わない（同一 compute 判定の重み照合の試験用、#517）
    ap.add_argument("--weights", default="")
    args = ap.parse_args()
    moves = []
    # 標準入力は別スレッドで読み、遅延中でも stop を受け取れるようにする
    inbox = queue.Queue()

    def reader():
        for raw in sys.stdin:
            inbox.put(raw)
        inbox.put(None)

    threading.Thread(target=reader, daemon=True).start()
    while True:
        line = inbox.get()
        if line is None:
            break
        tok = line.split()
        if not tok:
            continue
        cmd = tok[0]
        if cmd == "usi":
            print("id name fake\nusiok", flush=True)
        elif cmd == "isready":
            print("readyok", flush=True)
        elif cmd == "position":
            moves = tok[tok.index("moves") + 1 :] if "moves" in tok else []
        elif cmd == "setoption" and args.mode == "exit_on_setoption":
            # setoption を受けた時点で終了する（MultiPV 設定の送信中に EOF になる状況を作る）
            sys.exit(1)
        elif cmd == "go":
            if args.log_go:
                with open(args.log_go, "a", encoding="utf-8") as f:
                    f.write(line.strip() + "\n")
            n = len(moves)
            if args.mode not in ("play", "exit_on_setoption") and n >= args.at_ply:
                if args.mode == "crash":
                    sys.exit(1)
                if args.mode == "timeout":
                    time.sleep(30)
                    continue
                print(f"bestmove {'resign' if args.mode == 'resign' else args.mode}", flush=True)
                continue
            # 既定 0 以外なら指定ミリ秒だけ応答を遅らせる（時間切れの試験用）
            if args.delay_ms > 0:
                if args.honor_stop:
                    # stop が来たら遅延を打ち切る
                    end = time.monotonic() + args.delay_ms / 1000.0
                    while time.monotonic() < end:
                        try:
                            nxt = inbox.get(timeout=max(end - time.monotonic(), 0.0))
                        except queue.Empty:
                            break
                        if nxt is not None and nxt.split()[:1] == ["stop"]:
                            break
                else:
                    time.sleep(args.delay_ms / 1000.0)
            # 候補を 3 つ返す（MultiPV 想定）
            for k in range(3):
                print(f"info multipv {k + 1} pv {POOL[(n + k) % len(POOL)]} {POOL[(n + k + 1) % len(POOL)]}", flush=True)
            print(f"bestmove {POOL[n % len(POOL)]}", flush=True)
        elif cmd == "quit":
            break


if __name__ == "__main__":
    main()
