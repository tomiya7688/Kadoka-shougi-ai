"""静的な画面を配る、標準ライブラリだけのローカルサーバー。

使い方: python3 tools/ui_server/serve.py [--root ui/] [--port 8765] [--bridge 実行ファイル]

待ち受けは必ず 127.0.0.1 です。--root の外のパスは 404 を返します。
--bridge を指定すると、POST /api/game を対局の常駐プロセス（kadoka_game_ui_bridge）へ中継します。
"""

import argparse
import json
import subprocess
import sys
import threading
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import unquote, urlsplit

# 待ち受けのアドレス。外部からの接続は受けないように固定する。
HOST = "127.0.0.1"
# 既定の画面ディレクトリ（リポジトリの ui/）。
DEFAULT_ROOT = Path(__file__).resolve().parents[2] / "ui"
# 既定のポート。
DEFAULT_PORT = 8765
# "/" を開いた時に転送する先の画面。
HOME_PATH = "/alpha_beta_preset/index.html"
# 対局の要求を受ける API のパス（POST のみ）。
GAME_API_PATH = "/api/game"
# API の要求本文の上限（バイト）。超えたものは 413 で拒否する。
MAX_API_BODY_BYTES = 65536
# 拡張子ごとの Content-Type。ここに無いものは application/octet-stream にする。
CONTENT_TYPES = {
    ".html": "text/html; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".js": "text/javascript; charset=utf-8",
    ".json": "application/json; charset=utf-8",
    ".png": "image/png",
    ".svg": "image/svg+xml",
}


# {
#   "責務": { "resolve_static_path": "URL のパスを、画面ディレクトリ内の実ファイルに対応させる" },
#   "処理": ["クエリと #以降を除き、%エンコードを戻す", "NUL を含むものを拒否する", "root 配下に解決し、外へ出たものを拒否する", "通常のファイルだけを返す"],
#   "引数": { "root": "配信する画面ディレクトリ（解決済み）", "url_path": "HTTP リクエストのパス" },
#   "戻り値": { "path": "配信するファイルの Path。対象が無い・外へ出る時は None" },
#   "副作用": [],
#   "エラー": { "不正なパス": "NUL を含む、または root の外を指す時は None を返す" }
# }
def resolve_static_path(root, url_path):
    # クエリ文字列と #以降を除き、%エンコードを戻す
    raw = unquote(urlsplit(url_path).path)
    if "\x00" in raw:
        return None
    # 比較の基準を実パスに揃える
    base = Path(root).resolve()
    # 末尾が / のものはディレクトリとして index.html を見る
    relative = raw.lstrip("/")
    if relative == "" or relative.endswith("/"):
        relative = relative + "index.html"
    candidate = (base / relative).resolve()
    # root の外（../ やシンボリックリンク先）へ出たものは配らない
    if candidate != base and base not in candidate.parents:
        return None
    if not candidate.is_file():
        return None
    return candidate


# {
#   "責務": { "GameBridge": "対局の常駐プロセス（kadoka_game_ui_bridge）に1行1要求で中継する" },
#   "フィールド": {
#     "_command": "起動する実行ファイルとその引数",
#     "_lock": "同時に1つの要求だけを子プロセスへ送るための錠",
#     "_process": "起動中の子プロセス（未起動なら None）"
#   },
#   "処理": ["初回の要求で子プロセスを起動する", "要求を1行で書き、応答の1行を読む", "子プロセスが止まったら次の要求で起動し直す"],
#   "副作用": ["子プロセスを起動・終了する"],
#   "エラー": { "BridgeError": "起動できない・応答が途切れた時" },
#   "補足": ["1局の状態は子プロセスが持つ。サーバーを止めると対局も終わる"]
# }
class GameBridge:
    # {
    #   "責務": { "__init__": "起動コマンドを覚え、まだ起動しない状態にする" },
    #   "処理": ["起動コマンドを複製して保存する", "錠と子プロセスの欄を用意する"],
    #   "引数": { "command": "起動する実行ファイルと引数の並び" },
    #   "戻り値": {},
    #   "副作用": [],
    #   "エラー": {}
    # }
    def __init__(self, command):
        self._command = list(command)
        self._lock = threading.Lock()
        self._process = None

    # {
    #   "責務": { "request": "1行の要求を子プロセスへ送り、応答の1行を返す" },
    #   "処理": ["錠を取る", "子プロセスが無ければ起動する", "要求を1行書いて読む", "応答が空なら BridgeError にする"],
    #   "引数": { "line": "改行を含まない1行の JSON 要求" },
    #   "戻り値": { "response": "改行を除いた1行の JSON 応答" },
    #   "副作用": ["子プロセスの標準入出力を使う"],
    #   "エラー": { "BridgeError": "起動できない、または子プロセスが応答せず終了した" }
    # }
    def request(self, line):
        with self._lock:
            try:
                if self._process is None or self._process.poll() is not None:
                    # 止まった子プロセスの標準入出力を閉じてから、起動し直す
                    self._stop_locked()
                    self._process = subprocess.Popen(
                        self._command,
                        stdin=subprocess.PIPE,
                        stdout=subprocess.PIPE,
                        stderr=subprocess.DEVNULL,
                        text=True,
                        encoding="utf-8",
                        bufsize=1,
                    )
                self._process.stdin.write(line + "\n")
                self._process.stdin.flush()
                response = self._process.stdout.readline()
            except OSError as exc:
                raise BridgeError("起動できません: %s" % exc)
            if not response:
                raise BridgeError("対局プロセスが応答しません")
            return response.rstrip("\n")

    # {
    #   "責務": { "close": "子プロセスを終了させる" },
    #   "処理": ["子プロセスが動いていれば終了を要求し、待つ", "子プロセスの欄を空にする"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": ["子プロセスを終了させる"],
    #   "エラー": {}
    # }
    def close(self):
        with self._lock:
            self._stop_locked()

    # {
    #   "責務": { "_stop_locked": "子プロセスを終了させ、標準入出力を閉じる（錠を持つ呼び出し元から使う）" },
    #   "処理": ["動いていれば終了を要求して待つ（応答が無ければ強制終了する）", "標準入出力を閉じ、子プロセスの欄を空にする"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": ["子プロセスを終了させ、パイプを閉じる"],
    #   "エラー": {}
    # }
    def _stop_locked(self):
        process = self._process
        self._process = None
        if process is None:
            return
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        for stream in (process.stdin, process.stdout):
            if stream is not None:
                stream.close()


# {
#   "責務": { "BridgeError": "対局プロセスへの中継に失敗したことを表す" },
#   "処理": [],
#   "副作用": [],
#   "エラー": {},
#   "補足": ["画面の応答では 503 として返す"]
# }
class BridgeError(RuntimeError):
    pass


# {
#   "責務": { "StaticHandler": "画面ディレクトリのファイルを GET と HEAD で返し、対局 API の POST を中継する" },
#   "フィールド": { "server.root_dir": "配信する画面ディレクトリ（解決済み）" },
#   "処理": ["パスを実ファイルへ対応させる", "見つからなければ 404 を返す", "拡張子に応じた Content-Type で本文を返す"],
#   "副作用": ["ログ出力は行わない"],
#   "エラー": { "404": "root の外・存在しないパス", "405": "GET と HEAD 以外の要求" },
#   "補足": ["/ は画面の入口へ 302 で転送する"]
# }
class StaticHandler(BaseHTTPRequestHandler):
    # {
    #   "責務": { "do_GET": "GET の要求に応じて、ファイルの本文を返す" },
    #   "処理": ["/ なら入口へ転送する", "パスを解決する", "本文を送る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": ["HTTP 応答を書き出す"],
    #   "エラー": { "404": "パスが解決できない" }
    # }
    def do_GET(self):
        self._send_file(include_body=True)

    # {
    #   "責務": { "do_HEAD": "HEAD の要求に応じて、本文を除いた応答を返す" },
    #   "処理": ["GET と同じ判定をする", "本文は送らない"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": ["HTTP 応答のヘッダを書き出す"],
    #   "エラー": { "404": "パスが解決できない" }
    # }
    def do_HEAD(self):
        self._send_file(include_body=False)

    # {
    #   "責務": { "do_POST": "対局 API の要求を対局プロセスへ中継し、それ以外の POST は拒否する" },
    #   "処理": ["対局 API のパス以外は 405 を返す", "本文を上限まで読み、JSON オブジェクトか確かめる", "1行に直して対局プロセスへ中継し、応答を返す"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": ["対局プロセスへ要求を送る"],
    #   "エラー": {
    #     "405": "対局 API 以外のパス",
    #     "400": "本文が JSON オブジェクトでない",
    #     "413": "本文が上限を超える",
    #     "503": "対局プロセスが設定されていない、または応答しない"
    #   }
    # }
    def do_POST(self):
        if urlsplit(self.path).path != GAME_API_PATH:
            self._send_error_response(HTTPStatus.METHOD_NOT_ALLOWED, allow="GET, HEAD")
            return
        try:
            length = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            self._send_error_response(HTTPStatus.BAD_REQUEST)
            return
        if length < 0 or length > MAX_API_BODY_BYTES:
            self._send_error_response(HTTPStatus.REQUEST_ENTITY_TOO_LARGE)
            return
        body = self.rfile.read(length)
        try:
            request = json.loads(body.decode("utf-8"))
        except (UnicodeDecodeError, ValueError):
            self._send_json(HTTPStatus.BAD_REQUEST, {"ok": False, "error": "invalid_json", "state": None})
            return
        if not isinstance(request, dict):
            self._send_json(HTTPStatus.BAD_REQUEST, {"ok": False, "error": "invalid_json", "state": None})
            return
        bridge = self.server.game_bridge
        if bridge is None:
            self._send_json(HTTPStatus.SERVICE_UNAVAILABLE, {"ok": False, "error": "bridge_not_configured", "state": None})
            return
        # 1行に直す。JSON の文字列の中の改行は \n に変換されるので、区切りは壊れない
        line = json.dumps(request, ensure_ascii=False, separators=(",", ":"))
        try:
            response = bridge.request(line)
        except BridgeError:
            self._send_json(HTTPStatus.SERVICE_UNAVAILABLE, {"ok": False, "error": "bridge_unavailable", "state": None})
            return
        self._send_bytes(HTTPStatus.OK, response.encode("utf-8"), "application/json; charset=utf-8")

    # {
    #   "責務": { "_send_json": "辞書を JSON の応答として返す" },
    #   "処理": ["辞書を JSON の本文にする", "_send_bytes で送る"],
    #   "引数": { "status": "HTTP ステータス", "payload": "返す辞書" },
    #   "戻り値": {},
    #   "副作用": ["HTTP 応答を書き出す"],
    #   "エラー": {}
    # }
    def _send_json(self, status, payload):
        body = json.dumps(payload, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
        self._send_bytes(status, body, "application/json; charset=utf-8")

    # {
    #   "責務": { "_send_bytes": "本文を持つ応答を、ヘッダつきで送る" },
    #   "処理": ["ステータスと Content-Type・長さを書く", "本文を書く"],
    #   "引数": {
    #     "status": "HTTP ステータス",
    #     "body": "送る本文（バイト列）",
    #     "content_type": "Content-Type の値"
    #   },
    #   "戻り値": {},
    #   "副作用": ["HTTP 応答を書き出す"],
    #   "エラー": {}
    # }
    def _send_bytes(self, status, body, content_type):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    # {
    #   "責務": { "_send_file": "要求パスの実ファイルを応答として送る" },
    #   "処理": ["/ なら入口へ 302 を返す", "パスを解決する", "見つからなければ 404 を返す", "Content-Type と長さを付けて本文を送る"],
    #   "引数": { "include_body": "本文を送るか（HEAD では False）" },
    #   "戻り値": {},
    #   "副作用": ["HTTP 応答を書き出す"],
    #   "エラー": { "404": "解決できないパス" }
    # }
    def _send_file(self, include_body):
        path_only = urlsplit(self.path).path
        if path_only == "/":
            self.send_response(HTTPStatus.FOUND)
            self.send_header("Location", HOME_PATH)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        target = resolve_static_path(self.server.root_dir, self.path)
        if target is None:
            self._send_error_response(HTTPStatus.NOT_FOUND)
            return
        body = target.read_bytes()
        content_type = CONTENT_TYPES.get(target.suffix.lower(), "application/octet-stream")
        self.send_response(HTTPStatus.OK)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Cache-Control", "no-cache")
        self.end_headers()
        if include_body:
            self.wfile.write(body)

    # {
    #   "責務": { "_send_error_response": "短い本文のエラー応答を返す" },
    #   "処理": ["ステータスと Allow を書く", "本文に状態の名前を入れる"],
    #   "引数": { "status": "HTTP ステータス", "allow": "405 の時に返す許可メソッド（省略可）" },
    #   "戻り値": {},
    #   "副作用": ["HTTP 応答を書き出す"],
    #   "エラー": {}
    # }
    def _send_error_response(self, status, allow=None):
        body = status.phrase.encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "text/plain; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        if allow:
            self.send_header("Allow", allow)
        self.end_headers()
        self.wfile.write(body)

    # {
    #   "責務": { "log_message": "標準のアクセスログを抑える" },
    #   "処理": ["何も出力しない"],
    #   "引数": { "format": "書式文字列", "args": "書式の引数" },
    #   "戻り値": {},
    #   "副作用": [],
    #   "エラー": {}
    # }
    def log_message(self, format, *args):
        return


# {
#   "責務": { "make_server": "127.0.0.1 で待ち受ける画面サーバーを作る" },
#   "処理": ["root を解決する", "ThreadingHTTPServer を 127.0.0.1 の指定ポートで作る", "root_dir と対局の中継先を載せる"],
#   "引数": {
#     "root": "配信する画面ディレクトリ",
#     "port": "待ち受けポート（0 なら空きポート）",
#     "bridge_command": "対局プロセスの起動コマンド（None なら対局 API は 503）"
#   },
#   "戻り値": { "server": "起動前の ThreadingHTTPServer" },
#   "副作用": ["ソケットを開く"],
#   "エラー": { "OSError": "ポートが使えない時は標準の例外を投げる" }
# }
def make_server(root, port, bridge_command=None):
    resolved = Path(root).resolve()
    server = ThreadingHTTPServer((HOST, port), StaticHandler)
    server.root_dir = resolved
    server.game_bridge = GameBridge(bridge_command) if bridge_command else None
    return server


# {
#   "責務": { "main": "引数を読み、画面サーバーを起動する" },
#   "処理": ["--root と --port を読む", "サーバーを作る", "待ち受け先を表示する", "Ctrl+C で止める"],
#   "引数": { "argv": "コマンドライン引数（None なら sys.argv）" },
#   "戻り値": { "code": "終了コード（0 は正常終了）" },
#   "副作用": ["標準出力へ待ち受け先を書く", "ソケットを開く"],
#   "エラー": { "起動失敗": "ポートが使えない時は 1 を返す" }
# }
def main(argv=None):
    parser = argparse.ArgumentParser(description="αβ探索プリセット画面の静的サーバー")
    parser.add_argument("--root", default=str(DEFAULT_ROOT), help="配信する画面ディレクトリ（既定は ui/）")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT, help="待ち受けポート（既定 8765）")
    parser.add_argument("--bridge", default=None, help="対局プロセス（kadoka_game_ui_bridge）の実行ファイル")
    args = parser.parse_args(argv)
    try:
        server = make_server(args.root, args.port, [args.bridge] if args.bridge else None)
    except OSError as exc:
        print("起動できません: %s" % exc, file=sys.stderr)
        return 1
    host, port = server.server_address[0], server.server_address[1]
    print("http://%s:%d/ で待ち受けます（root: %s）" % (host, port, server.root_dir))
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
        if server.game_bridge is not None:
            server.game_bridge.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
