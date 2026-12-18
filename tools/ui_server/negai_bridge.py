"""願いの大樹のループ用の常駐プロセス（negai_league_service）と、画面サーバーをつなぐ橋。

ADR-0003 に従い、常駐プロセスを1つだけ起動し、標準入力へ1行1リクエストの JSON を送り、
標準出力から1行1応答の JSON を受け取る。リクエストごとのプロセス起動はしない（Issue #197）。
"""

import json
import subprocess
import threading

# 画面から送ってよい命令。これ以外は常駐プロセスへ渡さない。
ALLOWED_COMMANDS = ("start", "status", "stop", "result", "trigger")
# 数値ではなく文字列を許す条件と、その許す値。
ALLOWED_STRINGS = {"data_source": ("league_all", "own_games", "auto", "league_random_mix")}


# {
#   "責務": { "NegaiBridge": "常駐プロセスを遅延起動し、1行1リクエストの往復を直列化する" },
#   "フィールド": { "executable": "常駐プロセスの実行ファイル", "_process": "起動済みのプロセス", "_lock": "往復の排他" },
#   "処理": ["初回の要求で起動する", "要求を検査して1行で送る", "1行の応答を読む", "終了時に標準入力を閉じる"],
#   "副作用": ["子プロセスを起動する"],
#   "エラー": { "RuntimeError": "常駐プロセスが応答せずに終了した時" }
# }
class NegaiBridge:
    def __init__(self, executable):
        self.executable = str(executable)
        self._process = None
        self._lock = threading.Lock()

    # {
    #   "責務": { "request": "命令を検査して常駐プロセスへ送り、応答を JSON で返す" },
    #   "処理": ["cmd が許可された命令か確かめる", "プロセスが無ければ起動する", "1行を書いて1行を読む"],
    #   "引数": { "payload": "リクエストの辞書（cmd と数値の条件）" },
    #   "戻り値": { "response": "応答の辞書" },
    #   "副作用": ["子プロセスの標準入出力を使う"],
    #   "エラー": { "ValueError": "不正な命令・値", "RuntimeError": "プロセスが終了した" }
    # }
    def request(self, payload):
        if not isinstance(payload, dict) or payload.get("cmd") not in ALLOWED_COMMANDS:
            raise ValueError("cmd must be one of %s" % ", ".join(ALLOWED_COMMANDS))
        for key, value in payload.items():
            if key == "cmd":
                continue
            # 条件は数値だけを通す（真偽値は数値として扱わない）。
            if key in ALLOWED_STRINGS:
                if value not in ALLOWED_STRINGS[key]:
                    raise ValueError("%s must be one of %s" % (key, ", ".join(ALLOWED_STRINGS[key])))
                continue
            # リーグの棋譜フォルダのパスだけは文字列で通す（#323）。空でなく、長すぎる値は拒否する。
            if key == "league_games_dir":
                if not isinstance(value, str) or not value or len(value) > 1024:
                    raise ValueError("league_games_dir must be a non-empty path of at most 1024 characters")
                continue
            if isinstance(value, bool) or not isinstance(value, (int, float)):
                raise ValueError("%s must be a number" % key)
        line = json.dumps(payload, separators=(",", ":"))
        with self._lock:
            if self._process is None or self._process.poll() is not None:
                self._process = subprocess.Popen(
                    [self.executable],
                    stdin=subprocess.PIPE,
                    stdout=subprocess.PIPE,
                    text=True,
                    bufsize=1,
                )
            self._process.stdin.write(line + "\n")
            self._process.stdin.flush()
            answer = self._process.stdout.readline()
            if not answer:
                raise RuntimeError("negai_league_service exited")
        return json.loads(answer)

    # {
    #   "責務": { "close": "常駐プロセスを閉じる（標準入力を閉じると実行中のジョブを止めて終わる）" },
    #   "処理": ["標準入力を閉じる", "終了を待つ"],
    #   "引数": {}, "戻り値": {}, "副作用": ["子プロセスを終える"], "エラー": {}
    # }
    def close(self):
        with self._lock:
            if self._process is not None and self._process.poll() is None:
                self._process.stdin.close()
                self._process.wait(timeout=30)
            if self._process is not None:
                self._process.stdout.close()
            self._process = None
