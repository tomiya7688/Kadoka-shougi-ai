"""静的な画面を配る、標準ライブラリだけのローカルサーバー。

使い方: python3 tools/ui_server/serve.py [--root ui/] [--port 8765]
        [--learner-cli build/kadoka_family_learner] [--learner-output learner_models]

--learner-cli を指定した時だけ、学習器の一覧と学習の起動（/api/learners）を受け付けます。
待ち受けは必ず 127.0.0.1 です。--root の外のパスは 404 を返します。
"""

import argparse
import json
import re
import subprocess
import sys
import tempfile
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
# 学習モデルの既定の保存先（起動した場所の下）。
DEFAULT_LEARNER_OUTPUT = "learner_models"
# 学習の要求の本文の上限（バイト）。仮の値（#211）。これより大きいデータは CLI で学習する。
MAX_TRAIN_BODY = 8 * 1024 * 1024
# モデル名に使える文字（パスの区切りを含めない）。
MODEL_NAME = re.compile(r"[a-z0-9_-]{1,64}")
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
        if urlsplit(self.path).path == "/api/learners" and self.server.learner_cli:
            if not self._is_local_host():
                self._send_error_response(HTTPStatus.FORBIDDEN)
                return
            self._send_json(*self._run_cli(["--list"]))
            return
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
    #   "責務": { "do_POST": "学習の起動だけを受け付け、それ以外の書き込みは 405 を返す" },
    #   "処理": ["学習が無効か対象外のパスは 405", "Host と Content-Type を確かめる", "本文の上限を確かめる", "同時に走る学習は1件だけにする"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": ["学習の CLI を起動する", "HTTP 応答を書き出す"],
    #   "エラー": { "403": "ローカル以外の Host", "405": "対象外", "409": "学習の実行中", "413": "本文が大きい", "415": "JSON でない" }
    # }
    def do_POST(self):
        if urlsplit(self.path).path != "/api/learners/train" or not self.server.learner_cli:
            self._send_error_response(HTTPStatus.METHOD_NOT_ALLOWED, allow="GET, HEAD")
            return
        # 他のサイトの画面からの起動を防ぐ（DNS rebinding と単純リクエストの拒否）
        if not self._is_local_host():
            self._send_error_response(HTTPStatus.FORBIDDEN)
            return
        if self.headers.get("Content-Type", "").split(";")[0].strip() != "application/json":
            self._send_error_response(HTTPStatus.UNSUPPORTED_MEDIA_TYPE)
            return
        length = self.headers.get("Content-Length", "")
        if not length.isdigit() or int(length) > MAX_TRAIN_BODY:
            self._send_error_response(HTTPStatus.REQUEST_ENTITY_TOO_LARGE)
            return
        try:
            request = json.loads(self.rfile.read(int(length)).decode("utf-8"))
            if not self.server.train_lock.acquire(blocking=False):
                self._send_json(HTTPStatus.CONFLICT, {"error": "別の学習を実行中です"})
                return
            # 応答を送る前にロックを解放する（直後の次の要求を拒否しないため）
            try:
                response = self._train(request)
            finally:
                self.server.train_lock.release()
            self._send_json(*response)
        except (ValueError, OSError) as exc:
            self._send_json(HTTPStatus.BAD_REQUEST, {"error": str(exc)})

    # {
    #   "責務": { "_is_local_host": "Host ヘッダがこのサーバーのローカル名かを返す" },
    #   "引数": {},
    #   "戻り値": { "ok": "127.0.0.1 か localhost と待ち受けポートなら True" }
    # }
    def _is_local_host(self):
        port = self.server.server_address[1]
        return self.headers.get("Host", "") in ("127.0.0.1:%d" % port, "localhost:%d" % port)

    # {
    #   "責務": { "_train": "要求を検査して学習の CLI の引数へ変換し、実行する" },
    #   "処理": ["モデル名を検査する", "データがあれば一時ファイルへ書く", "保存先は固定のディレクトリにする"],
    #   "引数": { "request": "learner, name, params, seed, dataset_version, data, resume を持つ辞書" },
    #   "戻り値": { "response": "(HTTP ステータス, JSON にする値)" },
    #   "副作用": ["保存先へモデルを書く"],
    #   "エラー": { "ValueError": "要求の形や名前が不正" }
    # }
    def _train(self, request):
        if not isinstance(request, dict) or not isinstance(request.get("params", {}), dict):
            raise ValueError("要求の形が不正です")
        name = request.get("name")
        if not isinstance(name, str) or not MODEL_NAME.fullmatch(name) or name.startswith("official-"):
            raise ValueError("モデル名は英小文字・数字・-_ の64文字以内で、official- で始められません")
        output = self.server.learner_output
        output.mkdir(parents=True, exist_ok=True)
        args = ["--learner", str(request.get("learner", "")), "--model", str(output / (name + ".model"))]
        for key, value in request.get("params", {}).items():
            args += ["--param", "%s=%s" % (key, value)]
        if request.get("seed") not in (None, ""):
            args += ["--seed", str(request["seed"])]
        if request.get("dataset_version"):
            args += ["--dataset-version", str(request["dataset_version"])]
        if request.get("resume"):
            args.append("--resume")
        with tempfile.TemporaryDirectory() as work:
            data = request.get("data")
            if data:
                path = Path(work) / "data.tsv"
                path.write_bytes(str(data).encode("utf-8"))
                args += ["--data", str(path)]
            return self._run_cli(args)

    # {
    #   "責務": { "_run_cli": "学習の CLI をシェルを通さず実行し、JSON の出力を返す" },
    #   "引数": { "args": "CLI の引数" },
    #   "戻り値": { "response": "(HTTP ステータス, JSON にする値)" },
    #   "副作用": ["子プロセスを起動する"],
    #   "エラー": { "400": "CLI がエラーを返した", "500": "CLI を起動できない、出力が JSON でない" }
    # }
    def _run_cli(self, args):
        try:
            result = subprocess.run([self.server.learner_cli] + args, capture_output=True)
            body = json.loads(result.stdout.decode("utf-8"))
        except (OSError, ValueError):
            return HTTPStatus.INTERNAL_SERVER_ERROR, {"error": "学習の CLI を実行できません"}
        return (HTTPStatus.OK if result.returncode == 0 else HTTPStatus.BAD_REQUEST), body

    # {
    #   "責務": { "_send_json": "JSON の応答を返す" },
    #   "引数": { "status": "HTTP ステータス", "value": "JSON にする値" },
    #   "戻り値": {},
    #   "副作用": ["HTTP 応答を書き出す"]
    # }
    def _send_json(self, status, value):
        body = json.dumps(value, ensure_ascii=False).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", CONTENT_TYPES[".json"])
        self.send_header("Content-Length", str(len(body)))
        self.send_header("X-Content-Type-Options", "nosniff")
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
#   "処理": ["root を解決する", "ThreadingHTTPServer を 127.0.0.1 の指定ポートで作る", "root_dir と学習の設定を載せる"],
#   "引数": { "root": "配信する画面ディレクトリ", "port": "待ち受けポート（0 なら空きポート）", "learner_cli": "学習の CLI のパス（None なら学習の起動は無効）", "learner_output": "モデルの保存先" },
#   "戻り値": { "server": "起動前の ThreadingHTTPServer" },
#   "副作用": ["ソケットを開く"],
#   "エラー": { "OSError": "ポートが使えない時は標準の例外を投げる" }
# }
def make_server(root, port, learner_cli=None, learner_output=DEFAULT_LEARNER_OUTPUT):
    resolved = Path(root).resolve()
    server = ThreadingHTTPServer((HOST, port), StaticHandler)
    server.root_dir = resolved
    server.learner_cli = str(Path(learner_cli).resolve()) if learner_cli else None
    server.learner_output = Path(learner_output).resolve()
    server.train_lock = threading.Lock()
    return server


# {
#   "責務": { "main": "引数を読み、画面サーバーを起動する" },
#   "処理": ["--root と --port と学習の設定を読む", "サーバーを作る", "待ち受け先を表示する", "Ctrl+C で止める"],
#   "引数": { "argv": "コマンドライン引数（None なら sys.argv）" },
#   "戻り値": { "code": "終了コード（0 は正常終了）" },
#   "副作用": ["標準出力へ待ち受け先を書く", "ソケットを開く"],
#   "エラー": { "起動失敗": "ポートが使えない時は 1 を返す" }
# }
def main(argv=None):
    parser = argparse.ArgumentParser(description="αβ探索プリセット画面の静的サーバー")
    parser.add_argument("--root", default=str(DEFAULT_ROOT), help="配信する画面ディレクトリ（既定は ui/）")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT, help="待ち受けポート（既定 8765）")
    parser.add_argument("--learner-cli", help="kadoka_family_learner の実行ファイル（指定時だけ学習を起動できる）")
    parser.add_argument("--learner-output", default=DEFAULT_LEARNER_OUTPUT, help="学習モデルの保存先")
    args = parser.parse_args(argv)
    try:
        server = make_server(args.root, args.port, args.learner_cli, args.learner_output)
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
    return 0


if __name__ == "__main__":
    sys.exit(main())
