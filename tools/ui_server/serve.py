"""静的な画面を配る、標準ライブラリだけのローカルサーバー。

使い方: python3 tools/ui_server/serve.py [--root ui/] [--port 8765]

待ち受けは必ず 127.0.0.1 です。--root の外のパスは 404 を返します。
"""

import argparse
import json
import sys
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import unquote, urlsplit

# 同じフォルダの橋を、読み込み方によらず読めるようにする。
sys.path.insert(0, str(Path(__file__).resolve().parent))
from negai_bridge import NegaiBridge  # noqa: E402

# 待ち受けのアドレス。外部からの接続は受けないように固定する。
HOST = "127.0.0.1"
# 既定の画面ディレクトリ（リポジトリの ui/）。
DEFAULT_ROOT = Path(__file__).resolve().parents[2] / "ui"
# 願いの大樹のループの命令を受ける API のパス（--negai-service を付けた時だけ有効）。
NEGAI_API_PATH = "/api/negai"
# 既定のポート。
DEFAULT_PORT = 8765
# "/" を開いた時に転送する先の画面。
HOME_PATH = "/alpha_beta_preset/index.html"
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
#   "責務": { "StaticHandler": "画面ディレクトリのファイルを GET と HEAD で返す" },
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
    #   "責務": { "do_POST": "書き込みの要求を受け付けず、405 を返す" },
    #   "処理": ["Allow を付けて 405 を返す"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": ["HTTP 応答を書き出す"],
    #   "エラー": { "405": "常に返す" }
    # }
    def do_POST(self):
        bridge = getattr(self.server, "negai_bridge", None)
        if bridge is not None and urlsplit(self.path).path == NEGAI_API_PATH:
            self._handle_negai_api(bridge)
            return
        self._send_error_response(HTTPStatus.METHOD_NOT_ALLOWED, allow="GET, HEAD")

    # {
    #   "責務": { "_handle_negai_api": "願いの大樹のループの命令（start・status・stop・result）を常駐プロセスへ渡して JSON で返す" },
    #   "処理": ["本文を読む（上限つき）", "JSON として解釈する", "橋へ渡す", "応答を JSON で返す"],
    #   "引数": { "bridge": "NegaiBridge" },
    #   "戻り値": {},
    #   "副作用": ["常駐プロセスへ命令を送る", "HTTP 応答を書き出す"],
    #   "エラー": { "400": "不正な JSON・命令・値", "502": "常駐プロセスが応答しない" }
    # }
    def _handle_negai_api(self, bridge):
        try:
            length = int(self.headers.get("Content-Length", "0"))
            if length < 0 or length > 4096:
                raise ValueError("body too large")
            payload = json.loads(self.rfile.read(length).decode("utf-8"))
            answer = bridge.request(payload)
            status = HTTPStatus.OK
            # 常駐プロセスが条件の誤りを返した時は 400、実行中の二重起動は 409 にする。
            if answer.get("ok") is False:
                running = "already running" in str(answer.get("error", ""))
                status = HTTPStatus.CONFLICT if running else HTTPStatus.BAD_REQUEST
        except (ValueError, UnicodeDecodeError) as exc:
            answer = {"ok": False, "error": str(exc)}
            status = HTTPStatus.BAD_REQUEST
        except (RuntimeError, OSError) as exc:
            answer = {"ok": False, "error": str(exc)}
            status = HTTPStatus.BAD_GATEWAY
        body = json.dumps(answer).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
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
#   "処理": ["root を解決する", "ThreadingHTTPServer を 127.0.0.1 の指定ポートで作る", "root_dir を載せる"],
#   "引数": { "root": "配信する画面ディレクトリ", "port": "待ち受けポート（0 なら空きポート）", "negai_service": "negai_league_service の実行ファイル（省略可。あれば /api/negai を有効にする）" },
#   "戻り値": { "server": "起動前の ThreadingHTTPServer" },
#   "副作用": ["ソケットを開く"],
#   "エラー": { "OSError": "ポートが使えない時は標準の例外を投げる" }
# }
def make_server(root, port, negai_service=None):
    resolved = Path(root).resolve()
    server = ThreadingHTTPServer((HOST, port), StaticHandler)
    server.root_dir = resolved
    server.negai_bridge = NegaiBridge(negai_service) if negai_service else None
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
    parser.add_argument("--negai-service", default=None, help="negai_league_service の実行ファイル（願いの大樹のループ画面の API を有効にする）")
    args = parser.parse_args(argv)
    try:
        server = make_server(args.root, args.port, args.negai_service)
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
        if server.negai_bridge is not None:
            server.negai_bridge.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
