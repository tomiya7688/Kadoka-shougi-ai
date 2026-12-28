"""手元の HTTPS server を立てて model_https_fetcher_test を実行する。"""

import http.server
import os
import socket
import ssl
import subprocess
import sys
import tempfile
import threading

PAYLOAD = b"m" * 200000


# {"責務": {"Handler": "試験用の経路ごとに応答を返す"}}
class Handler(http.server.BaseHTTPRequestHandler):
    # {"責務": {"do_GET": "経路に応じて本文・転送・失敗を返す"}, "引数": {}, "戻り値": {}}
    def do_GET(self):
        redirects = {
            "/redirect": "/model",
            "/downgrade": "http://127.0.0.1:1/model",
            "/loop": "/loop",
        }
        statuses = {"/busy": 503, "/limited": 429}
        if self.path in redirects:
            self.send_response(302)
            self.send_header("Location", redirects[self.path])
            self.send_header("Content-Length", "0")
            self.end_headers()
        elif self.path == "/model":
            self.send_response(200)
            self.send_header("Content-Length", str(len(PAYLOAD)))
            self.end_headers()
            self.wfile.write(PAYLOAD)
        elif self.path == "/truncated":
            self.send_response(200)
            self.send_header("Content-Length", "100")
            self.end_headers()
            self.wfile.write(b"half")
            self.close_connection = True
        else:
            self.send_error(statuses.get(self.path, 404))

    # {"責務": {"log_message": "要求の記録を出さない"}, "引数": {"args": "記録の内容"}, "戻り値": {}}
    def log_message(self, *args):
        pass


# {"責務": {"QuietServer": "client が打ち切った接続の例外を出力しない server"}}
class QuietServer(http.server.ThreadingHTTPServer):
    # {"責務": {"handle_error": "接続の失敗を無視する"}, "引数": {"request": "接続", "client_address": "接続元"}, "戻り値": {}}
    def handle_error(self, request, client_address):
        pass


# {"責務": {"main": "証明書を作り、server を起動して試験を実行する"}, "引数": {}, "戻り値": {"code": "試験の終了コード"}}
def main():
    binary = sys.argv[1]
    with tempfile.TemporaryDirectory() as directory:
        cert = os.path.join(directory, "cert.pem")
        key = os.path.join(directory, "key.pem")
        subprocess.run(
            ["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1"]
            + ["-subj", "/CN=127.0.0.1", "-addext", "subjectAltName=IP:127.0.0.1"]
            + ["-keyout", key, "-out", cert],
            check=True,
            capture_output=True,
        )
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(cert, key)
        server = QuietServer(("127.0.0.1", 0), Handler)
        server.socket = context.wrap_socket(server.socket, server_side=True)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        # bind だけして listen しない socket は接続を拒否する
        closed = socket.socket()
        closed.bind(("127.0.0.1", 0))
        environment = dict(os.environ, NO_PROXY="127.0.0.1", no_proxy="127.0.0.1")
        try:
            return subprocess.run(
                [
                    binary,
                    f"https://127.0.0.1:{server.server_port}",
                    cert,
                    f"https://127.0.0.1:{closed.getsockname()[1]}/model",
                ],
                env=environment,
                timeout=60,
            ).returncode
        finally:
            closed.close()
            server.shutdown()
            server.server_close()


if __name__ == "__main__":
    sys.exit(main())
