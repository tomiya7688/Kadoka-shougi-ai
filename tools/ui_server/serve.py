"""静的な画面を配る、標準ライブラリだけのローカルサーバー。

使い方: python3 tools/ui_server/serve.py [--root ui/] [--port 8765]

待ち受けは必ず 127.0.0.1 です。--root の外のパスは 404 を返します。
"""

import argparse
import json
import os
import subprocess
import sys
import threading
import uuid
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, unquote, urlsplit

# 待ち受けのアドレス。外部からの接続は受けないように固定する。
HOST = "127.0.0.1"
# 既定の画面ディレクトリ（リポジトリの ui/）。
DEFAULT_ROOT = Path(__file__).resolve().parents[2] / "ui"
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
# AI作成 API（Issue #98）の URL の接頭辞。
API_PREFIX = "/api/ai_create/"
# POST に必須の見出し。別サイトからの書き込み要求（CSRF）を拒むために使う。
REQUIRED_POST_HEADER = "X-Requested-By"
# 受け付ける Host 名。DNS rebinding を避けるため、ローカルの名前だけを許す。
ALLOWED_HOSTS = ("127.0.0.1", "localhost")
# 一覧に出すフォルダ数の上限。
BROWSE_LIMIT = 500
# 1 回の POST 本文の上限（バイト）。
MAX_BODY_BYTES = 65536
# 既定の AI 作成コマンド（環境変数 KADOKA_AI_CREATE_CLI で上書きできる）。
DEFAULT_AI_CLI = os.environ.get("KADOKA_AI_CREATE_CLI", "")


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
#   "責務": { "AiCreateApi": "AI作成画面（Issue #98）の API。フォルダ一覧・走査・モデル作成ジョブ・登録モデル一覧を、AI 作成コマンドへ橋渡しする" },
#   "フィールド": { "cli": "kadoka_ai_create の実行ファイル", "data_dir": "Registry と作業フォルダの置き場", "jobs": "ジョブ ID ごとの状態", "lock": "jobs の更新を守る鍵" },
#   "処理": ["info・scan は同期で実行する", "create は別スレッドで実行し、標準出力の JSON 行を進捗として溜める", "ジョブの状態は GET で読む"],
#   "副作用": ["子プロセスを起動する", "data_dir 配下にファイルを作る"],
#   "エラー": { "cli 未設定": "503 相当の理由文を返す", "入力不正": "400 相当の理由文を返す" }
# }
class AiCreateApi:
    # {
    #   "責務": { "__init__": "コマンドと保存先を受け取る" },
    #   "引数": { "cli": "kadoka_ai_create の実行ファイルのパス（空なら未設定）", "data_dir": "保存先（None なら ~/.kadoka/ai_create）" },
    #   "戻り値": {},
    #   "副作用": [],
    #   "エラー": {}
    # }
    def __init__(self, cli, data_dir):
        self.cli = cli or ""
        self.data_dir = Path(data_dir) if data_dir else Path.home() / ".kadoka" / "ai_create"
        self.jobs = {}
        self.lock = threading.Lock()

    # {
    #   "責務": { "_run_cli": "コマンドを同期で実行し、標準出力の JSON を返す" },
    #   "処理": ["未設定なら理由を返す", "実行して標準出力の最後の JSON 行を読む"],
    #   "引数": { "args": "コマンドの引数" },
    #   "戻り値": { "result": "(状態コード, JSON にできる辞書)" },
    #   "副作用": ["子プロセスを起動する"],
    #   "エラー": { "503": "コマンド未設定・起動失敗", "500": "出力が JSON でない" }
    # }
    def _run_cli(self, args):
        if not self.cli:
            return 503, {"error": "AI 作成コマンドが設定されていません（--ai-create-cli）。"}
        try:
            done = subprocess.run([self.cli] + args, capture_output=True, text=True, timeout=120)
        except (OSError, subprocess.SubprocessError) as exc:
            return 503, {"error": "AI 作成コマンドを実行できませんでした: %s" % exc}
        lines = [line for line in done.stdout.splitlines() if line.strip()]
        try:
            return 200, json.loads(lines[-1])
        except (IndexError, ValueError):
            return 500, {"error": "AI 作成コマンドの出力を読めませんでした。", "detail": done.stderr[-500:]}

    # {
    #   "責務": { "info": "プリセットとテンプレートの一覧を返す" },
    #   "戻り値": { "result": "(状態コード, 辞書)" },
    #   "副作用": ["子プロセスを起動する"],
    #   "エラー": {}
    # }
    def info(self):
        return self._run_cli(["info"])

    # {
    #   "責務": { "browse": "親フォルダを選ぶための、サブフォルダの一覧を返す" },
    #   "処理": ["空なら利用者のホームを使う", "実在するフォルダだけ受け付ける", "サブフォルダ名を並べ替えて上限まで返す"],
    #   "引数": { "raw_path": "一覧を見るフォルダ（空なら既定）" },
    #   "戻り値": { "result": "(状態コード, path・parent・entries を持つ辞書)" },
    #   "副作用": [],
    #   "エラー": { "400": "フォルダでない・読めない" }
    # }
    def browse(self, raw_path):
        target = Path(raw_path).expanduser() if raw_path else Path.home()
        try:
            target = target.resolve()
            if not target.is_dir():
                return 400, {"error": "フォルダではありません: %s" % raw_path}
            names = sorted(
                entry.name for entry in target.iterdir() if entry.is_dir() and not entry.is_symlink() and not entry.name.startswith(".")
            )
        except OSError as exc:
            return 400, {"error": "フォルダを読めません: %s" % exc}
        parent = str(target.parent) if target.parent != target else ""
        return 200, {"path": str(target), "parent": parent, "entries": names[:BROWSE_LIMIT], "truncated": len(names) > BROWSE_LIMIT}

    # {
    #   "責務": { "scan": "選んだフォルダを走査して結果を返す" },
    #   "引数": { "folder": "学習データの親フォルダ" },
    #   "戻り値": { "result": "(状態コード, 辞書)" },
    #   "副作用": ["子プロセスを起動する"],
    #   "エラー": { "400": "フォルダが空文字" }
    # }
    def scan(self, folder):
        if not isinstance(folder, str) or not folder.strip():
            return 400, {"error": "学習データのフォルダを選んでください。"}
        return self._run_cli(["scan", folder])

    # {
    #   "責務": { "start_job": "モデル作成ジョブを開始する" },
    #   "処理": ["入力を検査する", "ジョブを登録する", "別スレッドでコマンドを実行する"],
    #   "引数": { "body": "folder・preset・template・model_id を持つ辞書" },
    #   "戻り値": { "result": "(状態コード, job_id を持つ辞書)" },
    #   "副作用": ["スレッドと子プロセスを起動する", "data_dir 配下にフォルダを作る"],
    #   "エラー": { "400": "必須項目が無い・文字列でない", "503": "コマンド未設定" }
    # }
    def start_job(self, body):
        if not self.cli:
            return 503, {"error": "AI 作成コマンドが設定されていません（--ai-create-cli）。"}
        values = {}
        for key, label in (("folder", "学習データのフォルダ"), ("preset", "プリセット"), ("template", "学習テンプレート")):
            value = body.get(key) if isinstance(body, dict) else None
            if not isinstance(value, str) or not value.strip():
                return 400, {"error": "%sを選んでください。" % label}
            values[key] = value.strip()
        model_id = body.get("model_id", "")
        if not isinstance(model_id, str):
            return 400, {"error": "モデル ID は文字列で指定してください。"}
        job_id = uuid.uuid4().hex[:12]
        job = {"id": job_id, "state": "running", "progress": [], "result": None, "error": ""}
        with self.lock:
            self.jobs[job_id] = job
        args = [
            "create", values["folder"], "--preset", values["preset"], "--template", values["template"],
            "--registry", str(self.data_dir / "registry"), "--work", str(self.data_dir / "work" / job_id),
        ]
        if model_id.strip():
            args += ["--model-id", model_id.strip()]
        threading.Thread(target=self._run_job, args=(job, args), daemon=True).start()
        return 202, {"job_id": job_id}

    # {
    #   "責務": { "_run_job": "作成コマンドを実行し、標準出力の JSON 行を進捗・結果として記録する" },
    #   "処理": ["子プロセスを起動する", "1 行ずつ読み、progress は溜め result は保存する", "終了後に状態を succeeded か failed にする"],
    #   "引数": { "job": "ジョブの辞書" , "args": "コマンドの引数" },
    #   "戻り値": {},
    #   "副作用": ["job を更新する"],
    #   "エラー": { "異常終了": "結果が無いまま終了した時は error に理由を入れて failed にする" }
    # }
    def _run_job(self, job, args):
        try:
            proc = subprocess.Popen([self.cli] + args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        except OSError as exc:
            with self.lock:
                job["state"], job["error"] = "failed", "作成コマンドを起動できませんでした: %s" % exc
            return
        for line in proc.stdout:
            try:
                message = json.loads(line)
            except ValueError:
                continue
            with self.lock:
                if message.get("type") == "progress":
                    job["progress"].append(message)
                elif message.get("type") == "result":
                    job["result"] = message
        stderr = proc.stderr.read()
        proc.wait()
        with self.lock:
            result = job["result"]
            if result is not None and result.get("success"):
                job["state"] = "succeeded"
            else:
                job["state"] = "failed"
                job["error"] = (result or {}).get("failure_reason") or (
                    "作成プロセスが結果を返さずに終了しました（終了コード %s）。%s" % (proc.returncode, stderr[-300:])
                )

    # {
    #   "責務": { "job_status": "ジョブの現在の状態を返す" },
    #   "引数": { "job_id": "ジョブ ID", "since": "この件数より後の進捗だけ返す" },
    #   "戻り値": { "result": "(状態コード, 辞書)" },
    #   "副作用": [],
    #   "エラー": { "404": "未知のジョブ" }
    # }
    def job_status(self, job_id, since=0):
        with self.lock:
            job = self.jobs.get(job_id)
            if job is None:
                return 404, {"error": "ジョブが見つかりません。"}
            return 200, {
                "id": job["id"], "state": job["state"], "progress": job["progress"][since:],
                "progress_count": len(job["progress"]), "result": job["result"], "error": job["error"],
            }

    # {
    #   "責務": { "models": "Model Registry に登録されたモデルの一覧を返す" },
    #   "処理": ["registry 配下の manifest JSON を読む", "読めないものは読み飛ばす"],
    #   "戻り値": { "result": "(200, models 配列を持つ辞書)" },
    #   "副作用": [],
    #   "エラー": {}
    # }
    def models(self):
        found = []
        registry = self.data_dir / "registry"
        if registry.is_dir():
            for path in sorted(registry.glob("*.json")):
                try:
                    manifest = json.loads(path.read_text(encoding="utf-8"))
                    found.append({"model_id": manifest["model_id"], "model_version": manifest["model_version"], "model_type": manifest.get("model_type", "")})
                except (OSError, ValueError, KeyError):
                    continue
        return 200, {"models": found}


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
        if urlsplit(self.path).path.startswith(API_PREFIX):
            self._handle_api("GET")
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
    #   "責務": { "do_POST": "書き込みの要求を受け付けず、405 を返す" },
    #   "処理": ["Allow を付けて 405 を返す"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": ["HTTP 応答を書き出す"],
    #   "エラー": { "405": "常に返す" }
    # }
    def do_POST(self):
        if urlsplit(self.path).path.startswith(API_PREFIX):
            self._handle_api("POST")
            return
        self._send_error_response(HTTPStatus.METHOD_NOT_ALLOWED, allow="GET, HEAD")

    # {
    #   "責務": { "_send_json": "辞書を JSON の応答として返す" },
    #   "引数": { "status": "HTTP の状態コード", "payload": "JSON にできる辞書" },
    #   "戻り値": {},
    #   "副作用": ["HTTP 応答を書き出す"],
    #   "エラー": {}
    # }
    def _send_json(self, status, payload):
        body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.end_headers()
        self.wfile.write(body)

    # {
    #   "責務": { "_handle_api": "AI 作成 API の要求を振り分ける" },
    #   "処理": ["Host を検査する（DNS rebinding 対策）", "POST は X-Requested-By 見出しと JSON 本文を検査する", "パスごとに AiCreateApi を呼ぶ"],
    #   "引数": { "method": "GET か POST" },
    #   "戻り値": {},
    #   "副作用": ["HTTP 応答を書き出す", "ジョブを開始することがある"],
    #   "エラー": { "403": "Host や見出しが不正", "400": "本文が JSON でない", "404": "未知の API" }
    # }
    def _handle_api(self, method):
        host = (self.headers.get("Host") or "").rsplit(":", 1)[0]
        if host not in ALLOWED_HOSTS:
            self._send_json(HTTPStatus.FORBIDDEN, {"error": "この Host からは使えません。"})
            return
        api = self.server.ai_api
        parts = urlsplit(self.path)
        route = parts.path[len(API_PREFIX):].strip("/")
        query = parse_qs(parts.query)
        body = {}
        if method == "POST":
            if self.headers.get(REQUIRED_POST_HEADER) != "kadoka-ui":
                self._send_json(HTTPStatus.FORBIDDEN, {"error": "要求の見出しが足りません。"})
                return
            try:
                length = int(self.headers.get("Content-Length") or 0)
                if length < 0 or length > MAX_BODY_BYTES:
                    raise ValueError("size")
                body = json.loads(self.rfile.read(length) or b"{}")
            except ValueError:
                self._send_json(HTTPStatus.BAD_REQUEST, {"error": "本文は 64KB 以下の JSON にしてください。"})
                return
        if method == "GET" and route == "info":
            status, payload = api.info()
        elif method == "GET" and route == "browse":
            status, payload = api.browse((query.get("path") or [""])[0])
        elif method == "GET" and route == "models":
            status, payload = api.models()
        elif method == "GET" and route.startswith("jobs/"):
            try:
                since = int((query.get("since") or ["0"])[0])
            except ValueError:
                since = 0
            status, payload = api.job_status(route[len("jobs/"):], max(since, 0))
        elif method == "POST" and route == "scan":
            status, payload = api.scan(body.get("folder") if isinstance(body, dict) else None)
        elif method == "POST" and route == "jobs":
            status, payload = api.start_job(body)
        else:
            status, payload = 404, {"error": "未知の API です。"}
        self._send_json(status, payload)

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
#   "引数": { "root": "配信する画面ディレクトリ", "port": "待ち受けポート（0 なら空きポート）", "ai_cli": "kadoka_ai_create のパス（None なら環境変数）", "data_dir": "AI 作成の保存先（None なら既定）" },
#   "戻り値": { "server": "起動前の ThreadingHTTPServer" },
#   "副作用": ["ソケットを開く"],
#   "エラー": { "OSError": "ポートが使えない時は標準の例外を投げる" }
# }
def make_server(root, port, ai_cli=None, data_dir=None):
    resolved = Path(root).resolve()
    server = ThreadingHTTPServer((HOST, port), StaticHandler)
    server.root_dir = resolved
    server.ai_api = AiCreateApi(DEFAULT_AI_CLI if ai_cli is None else ai_cli, data_dir)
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
    parser.add_argument("--ai-create-cli", default=None, help="kadoka_ai_create の実行ファイル（AI 作成画面に必要）")
    parser.add_argument("--data-dir", default=None, help="AI 作成の保存先（既定 ~/.kadoka/ai_create）")
    args = parser.parse_args(argv)
    try:
        server = make_server(args.root, args.port, args.ai_create_cli, args.data_dir)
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
