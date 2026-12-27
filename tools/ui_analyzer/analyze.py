"""UI Analyzer の CLI。静的な画面をローカルで配り、ヘッドレス Chromium で検査して result.json を書く。

使い方:
  python3 tools/ui_analyzer/analyze.py --out <出力ディレクトリ> [--ui-root ui] [--screens tools/ui_analyzer/screens.json]

終了コード: 0 は合格、1 は必須の検査に失敗、2 は実行できない（画面定義の誤り、Node や Chromium が無い等）。
ブラウザの場所は --chromium、--playwright、--node または環境変数 UI_ANALYZER_CHROMIUM、UI_ANALYZER_PLAYWRIGHT、UI_ANALYZER_NODE で指定する。
"""

import argparse
import importlib.util
import json
import os
import subprocess
import sys
import threading
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = Path(__file__).resolve().parents[2]
SERVE_PATH = REPO / "tools" / "ui_server" / "serve.py"
PROBE_PATH = HERE / "probe.js"
DEFAULT_SCREENS = HERE / "screens.json"
DEFAULT_UI_ROOT = REPO / "ui"
# ブラウザ側の既定の制限時間（秒）。画面と操作の数に合わせて変える。
DEFAULT_TIMEOUT_SEC = 600

sys.path.insert(0, str(HERE))
import rules  # noqa: E402


# {
#   "責務": { "load_serve": "標準ライブラリだけの静的サーバーのモジュールを、パスから読む" },
#   "処理": ["serve.py の場所から読み込む", "モジュールを返す"],
#   "引数": {},
#   "戻り値": { "module": "serve.py のモジュール" },
#   "副作用": [],
#   "エラー": { "ImportError": "serve.py が読めない時" }
# }
def load_serve():
    spec = importlib.util.spec_from_file_location("serve", SERVE_PATH)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


# {
#   "責務": { "build_probe_input": "ブラウザ側へ渡す入力を作る（画面ごとに検査する要素の testid を集める）" },
#   "処理": ["画面ごとの testid を重複なく集める", "操作の手順に出る testid も含める", "サイズ・配信先・ブラウザの場所を入れる"],
#   "引数": { "doc": "screens.json の dict", "base_url": "配信先の URL", "out_dir": "スクリーンショットの保存先", "options": "ブラウザの場所などの dict" },
#   "戻り値": { "spec": "probe.js の入力 dict" },
#   "副作用": [],
#   "エラー": {}
# }
def build_probe_input(doc, base_url, out_dir, options):
    screens = []
    for screen in doc["screens"]:
        testids = []
        for key in ("testids_visible", "testids_present", "labelled", "controls", "must_reach"):
            testids += screen[key]
        testids.append(screen["error_region"])
        for operation in screen["operations"]:
            for step in operation["steps"]:
                if "testid" in step:
                    testids.append(step["testid"])
        screens.append(dict(screen, testids=sorted(set(testids))))
    return {
        "base_url": base_url,
        "screenshot_dir": str(out_dir / "screenshots"),
        "sizes": doc["sizes"],
        "screens": screens,
        "chromium": options.get("chromium") or None,
        "playwright": options.get("playwright") or "playwright",
    }


# {
#   "責務": { "run_probe": "Node で probe.js を動かし、画面の状態を受け取る" },
#   "処理": ["入力を書き出す", "node で probe.js を起動する", "出力の JSON を読む"],
#   "引数": { "spec": "probe の入力", "out_dir": "作業ディレクトリ", "options": "node の場所と制限時間の dict" },
#   "戻り値": { "snapshots": "probe.js の出力の dict" },
#   "副作用": ["ブラウザを起動する", "作業ディレクトリに入力と出力を書く"],
#   "エラー": { "RuntimeError": "node が終了コード 0 以外で終わった時、または出力が無い時" }
# }
def run_probe(spec, out_dir, options):
    input_path = out_dir / "probe_input.json"
    output_path = out_dir / "probe_output.json"
    input_path.write_text(json.dumps(spec, ensure_ascii=False, indent=2), encoding="utf-8")
    command = [options.get("node") or "node", str(PROBE_PATH), str(input_path), str(output_path)]
    completed = subprocess.run(
        command,
        capture_output=True,
        encoding="utf-8",
        errors="replace",
        timeout=options.get("timeout", DEFAULT_TIMEOUT_SEC),
    )
    if completed.returncode != 0:
        raise RuntimeError("probe.js が失敗しました: " + completed.stderr.strip())
    if not output_path.exists():
        raise RuntimeError("probe.js の出力がありません")
    return json.loads(output_path.read_text(encoding="utf-8"))


# {
#   "責務": { "main": "検査を行い、result.json を書き、終了コードを返す" },
#   "処理": ["標準出力と標準エラーを UTF-8 にする（Windows の cp1252 でも日本語を出せるように）", "引数と既定値を読む", "画面定義を検査する", "検査用サーバーを起動する", "probe を動かす", "判定して result.json を書く", "サーバーを止める"],
#   "引数": { "argv": "コマンドライン引数の一覧（省略時は sys.argv）" },
#   "戻り値": { "code": "終了コード（0 合格、1 必須の検査に失敗、2 実行できない）" },
#   "副作用": ["ブラウザと一時的なローカルサーバーを使う", "出力ディレクトリに result.json とスクリーンショットを書く"],
#   "エラー": { "実行エラー": "画面定義の誤り・Node や Chromium が無い時は標準エラーに書き、2 を返す" }
# }
def main(argv=None):
    # Windows の既定の標準出力（cp1252 など）では日本語の表示で例外になるため、UTF-8 に切り替える。
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="replace")
    parser = argparse.ArgumentParser(description="UI Analyzer: 画面を検査して result.json を書く")
    parser.add_argument("--ui-root", default=str(DEFAULT_UI_ROOT), help="配信する画面ディレクトリ")
    parser.add_argument("--screens", default=str(DEFAULT_SCREENS), help="画面定義の JSON")
    parser.add_argument("--out", required=True, help="結果とスクリーンショットの出力先")
    parser.add_argument("--chromium", default=os.environ.get("UI_ANALYZER_CHROMIUM", ""), help="Chromium の実行ファイル")
    parser.add_argument("--playwright", default=os.environ.get("UI_ANALYZER_PLAYWRIGHT", ""), help="Playwright の読み込み名または場所")
    parser.add_argument("--node", default=os.environ.get("UI_ANALYZER_NODE", "node"), help="Node の実行ファイル")
    parser.add_argument("--timeout", type=int, default=DEFAULT_TIMEOUT_SEC, help="ブラウザ側の制限時間（秒）")
    args = parser.parse_args(argv)

    try:
        doc = json.loads(Path(args.screens).read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        print("画面定義を読めません: " + str(error), file=sys.stderr)
        return 2
    errors = rules.validate_screens_doc(doc)
    if errors:
        print("画面定義が不正です:\n" + "\n".join(errors), file=sys.stderr)
        return 2

    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)
    serve = load_serve()
    server = serve.make_server(Path(args.ui_root), 0)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    options = {"chromium": args.chromium, "playwright": args.playwright, "node": args.node, "timeout": args.timeout}
    base_url = "http://127.0.0.1:{}".format(server.server_address[1])
    try:
        spec = build_probe_input(doc, base_url, out_dir, options)
        probe_out = run_probe(spec, out_dir, options)
    except (RuntimeError, OSError, subprocess.TimeoutExpired) as error:
        print("UI Analyzer を実行できません: " + str(error), file=sys.stderr)
        return 2
    finally:
        server.shutdown()
        server.server_close()
        thread.join(timeout=5)

    snapshots = {}
    for screen in doc["screens"]:
        snapshots[screen["id"]] = probe_out["screens"][screen["id"]]
    report = rules.build_report(doc, snapshots)
    (out_dir / "result.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    for screen in report["screens"]:
        for check in screen["checks"]:
            if check["required"] and check["result"] == "fail":
                print("FAIL {} [{}] {}: {}".format(screen["id"], check["size"], check["id"], check["reason"]))
    print("UI Analyzer: 必須の失敗 {} 件 → {}".format(report["required_failures"], "合格" if report["ok"] else "不合格"))
    return 0 if report["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
