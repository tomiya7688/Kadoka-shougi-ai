#!/usr/bin/env python3
"""kadoka_usi_engine の USI 応答を検査する（標準ライブラリだけで動く）。

使い方: python3 tests/usi_engine_protocol_test.py <kadoka_usi_engine のパス>
環境変数 KADOKA_USI_ENGINE でも指定できる。引数が優先される。
"""

from __future__ import annotations

import os
import queue
import re
import subprocess
import sys
import threading
from pathlib import Path

# 応答を待つ秒数。正常な応答は即座に返る。
RESPONSE_TIMEOUT_S = 10.0
# 終了を待つ秒数。
EXIT_TIMEOUT_S = 10.0

# bestmove の形式。通常手・成り・打ちのいずれか。
BESTMOVE_PATTERN = re.compile(r"^(?:[1-9][a-i][1-9][a-i]\+?|[PLNSGBR]\*[1-9][a-i])$")


# {
#   責務: [resolve_engine_path: 検査する実行ファイルのパスを引数または環境変数から得る]
#   引数: [argv: コマンドライン引数の一覧]
#   戻り値: [path: 実行ファイルのパス。指定が無ければ None]
# }
def resolve_engine_path(argv: list[str]) -> Path | None:
    if len(argv) >= 2:
        return Path(argv[1])
    value = os.environ.get("KADOKA_USI_ENGINE")
    return Path(value) if value else None


# {
#   責務: [LineReader: 子プロセスの標準出力を、タイムアウト付きで1行ずつ読む]
#   フィールド: [fd: 読み取り元の file descriptor], [lines: 読んだ行・EOF・例外を順に入れる queue]
#   副作用: [fd: 起動時に daemon スレッドが読み続ける]
#   補足: [select はパイプに使えない Windows でも動くよう、読み取りは専用スレッドで行い、本体は queue で待つ]
# }
class LineReader:
    # {
    #   責務: [__init__: 読み取り元を保持し、行を読むスレッドを起動する]
    #   引数: [fd: 読み取り元の file descriptor]
    #   戻り値: [なし]
    #   副作用: [daemon スレッドを開始する]
    # }
    def __init__(self, fd: int) -> None:
        self.fd = fd
        self.lines: queue.Queue[object] = queue.Queue()
        # EOF を読んだ後の read_line が待ち続けないよう、状態を持つ。
        self.closed = False
        # 子プロセス終了後にテストを止められるよう daemon にする。
        self.thread = threading.Thread(target=self._pump, daemon=True)
        self.thread.start()

    # {
    #   責務: [_pump: 読み取り元から行を切り出し、queue に入れる（スレッド本体）]
    #   処理: ["os.read で読み足す", "改行ごとに1行を切り出し、末尾の b\"\\r\" を除く", "1行を queue に入れる", "EOF では EOF の印を入れて終わる"]
    #   引数: [なし]
    #   戻り値: [なし]
    #   エラー: [UnicodeDecodeError: 行が UTF-8 でない場合は queue に入れて read_line で再送出する]
    #   補足: [os.read はパイプで Windows でも使える]
    # }
    def _pump(self) -> None:
        buffer = bytearray()
        while True:
            try:
                chunk = os.read(self.fd, 4096)
            except OSError as error:
                # 読み取りに失敗したら、その例外を read_line へ渡して終わる。
                self.lines.put(error)
                return
            if not chunk:
                # 残りの未完成の行は捨て、EOF の印を入れる。
                self.lines.put(_EOF)
                return
            buffer += chunk
            while b"\n" in buffer:
                index = buffer.index(b"\n")
                # Windows のエンジンは "\r\n" で改行するため、末尾の \r を除いてから比較できるようにする。
                raw = bytes(buffer[:index]).rstrip(b"\r")
                del buffer[: index + 1]
                try:
                    self.lines.put(raw.decode("utf-8"))
                except UnicodeDecodeError as error:
                    self.lines.put(error)
                    return

    # {
    #   責務: [read_line: 次の1行をタイムアウト付きで読む]
    #   処理: ["queue から次の項目を制限時間付きで取り出す", "EOF なら EOFError にする", "時間切れなら TimeoutError にする"]
    #   引数: [timeout: 待つ秒数]
    #   戻り値: [line: 改行を除いた1行]
    #   エラー: [TimeoutError: 制限時間内に1行揃わなかった], [EOFError: 応答前に終了した]
    # }
    def read_line(self, timeout: float) -> str:
        if self.closed:
            raise EOFError("USI エンジンが応答前に終了しました")
        try:
            item = self.lines.get(timeout=timeout)
        except queue.Empty:
            raise TimeoutError("USI エンジンの応答がありません") from None
        if item is _EOF:
            self.closed = True
            raise EOFError("USI エンジンが応答前に終了しました")
        if isinstance(item, BaseException):
            raise item
        assert isinstance(item, str)
        return item


# 読み取りスレッドが EOF を伝えるための印。
_EOF = object()


# {
#   責務: [expect_line: 応答行が期待する値と一致することを確かめる]
#   引数: [actual: 実際の行], [expected: 期待する行]
#   戻り値: [なし]
#   エラー: [AssertionError: 行が一致しない]
# }
def expect_line(actual: str, expected: str) -> None:
    if actual != expected:
        raise AssertionError(f"期待 {expected!r} に対して実際 {actual!r}")


# {
#   責務: [run_session: 対話的に USI の初期化・局面設定・思考・終了を行い、応答を検査する]
#   処理: [
#     "usi と isready の応答を確かめる",
#     "setoption と usinewgame は無視されることを確かめる",
#     "position startpos moves 7g7f の後に go を送り bestmove を確かめる",
#     "quit で終了コード 0 を確かめる"
#   ]
#   引数: [engine: 実行ファイルのパス]
#   戻り値: [なし]
#   エラー: [AssertionError: 応答や終了コードが期待と異なる]
# }
def run_session(engine: Path) -> None:
    process = subprocess.Popen(
        [str(engine)],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )
    assert process.stdin is not None and process.stdout is not None
    reader = LineReader(process.stdout.fileno())

    def send(line: str) -> None:
        # 各コマンドは送信後すぐ届くよう flush する。
        process.stdin.write((line + "\n").encode("utf-8"))
        process.stdin.flush()

    try:
        send("usi")
        lines = []
        while True:
            line = reader.read_line(RESPONSE_TIMEOUT_S)
            if line == "usiok":
                break
            lines.append(line)
        assert "id name Kadoka" in lines, lines
        assert "id author Tomiya" in lines, lines

        send("isready")
        expect_line(reader.read_line(RESPONSE_TIMEOUT_S), "readyok")

        # 無視されるコマンドは応答を返さないため、続けて isready で同期を取る。
        send("setoption name Threads value 1")
        send("usinewgame")
        send("position startpos moves 7g7f")
        send("go")
        bestmove_line = reader.read_line(RESPONSE_TIMEOUT_S)
        assert bestmove_line.startswith("bestmove "), bestmove_line
        bestmove = bestmove_line.split(" ", 1)[1]
        assert bestmove != "resign", "合法手があるのに resign を返しました"
        assert BESTMOVE_PATTERN.match(bestmove), f"不正な bestmove: {bestmove!r}"
        # 7g7f の後は後手番で持ち駒が無いため、移動元は a 段から c 段の後手の駒になる。
        assert bestmove[1] in "abc", bestmove

        send("isready")
        expect_line(reader.read_line(RESPONSE_TIMEOUT_S), "readyok")

        send("quit")
        process.stdin.close()
        exit_code = process.wait(timeout=EXIT_TIMEOUT_S)
        assert exit_code == 0, f"quit 後の終了コードが {exit_code}"
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
        process.stdout.close()
        process.stderr.close()


# {
#   責務: [run_once: 与えた入力を一度に流し、標準出力と標準エラーを返す]
#   引数: [engine: 実行ファイルのパス], [commands: 送るコマンドの列]
#   戻り値: [result: (終了コード, 標準出力の行, 標準エラー) の組]
# }
def run_once(engine: Path, commands: list[str]) -> tuple[int, list[str], str]:
    data = "".join(command + "\n" for command in commands).encode("utf-8")
    completed = subprocess.run(
        [str(engine)],
        input=data,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        timeout=EXIT_TIMEOUT_S,
        check=False,
    )
    lines = completed.stdout.decode("utf-8").splitlines()
    return completed.returncode, lines, completed.stderr.decode("utf-8")


# {
#   責務: [run_batch_checks: 一括入力での応答・不正な手の扱い・探索の設定・決定性・詰み・引数を確かめる]
#   引数: [engine: 実行ファイルのパス]
#   戻り値: [なし]
#   エラー: [AssertionError: 期待と異なる]
# }
def run_batch_checks(engine: Path) -> None:
    # 不正な手を含む position は無視され、標準エラーに報告される。
    code, lines, stderr = run_once(engine, ["position startpos moves 7g7e", "go", "quit"])
    assert code == 0, code
    assert "合法でない手です: 7g7e" in stderr, stderr
    bestmove = lines[-1]
    assert bestmove.startswith("bestmove "), lines
    # 開始局面は先手番で持ち駒が無いため、移動元は g から i 段の先手の駒になる。
    move = bestmove.split(" ", 1)[1]
    assert move[1] in "ghi", move

    # 同じ局面なら、同じプロセス内の go も別プロセスの go も bestmove は同じになる。
    script = ["position startpos", "go", "go", "quit"]
    first = run_once(engine, script)[1]
    second = run_once(engine, script)[1]
    assert first[0] == first[1], first
    assert first == second, (first, second)

    # go nodes N で探索ノード数を指定しても、合法手の USI 文字列を返す。
    code, lines, _ = run_once(engine, ["position startpos", "go nodes 2000", "quit"])
    assert code == 0, code
    assert lines[-1].startswith("bestmove "), lines
    node_move = lines[-1].split(" ", 1)[1]
    assert node_move != "resign", "合法手があるのに resign を返しました"
    assert BESTMOVE_PATTERN.match(node_move), f"不正な bestmove: {node_move!r}"
    # 返した手を position に適用して合法手であることを確かめる（不正なら標準エラーに出る）。
    code, lines, stderr = run_once(engine, [f"position startpos moves {node_move}", "go", "quit"])
    assert code == 0, code
    assert "合法でない手です" not in stderr, stderr
    assert lines[-1].startswith("bestmove "), lines

    # setoption name Depth で不正な値を渡すと標準エラーに報告し、探索は続けられる。
    code, lines, stderr = run_once(
        engine, ["setoption name Depth value 0", "setoption name Depth value abc", "position startpos", "go", "quit"]
    )
    assert code == 0, code
    assert "Depth の値が不正です: 0" in stderr, stderr
    assert "Depth の値が不正です: abc" in stderr, stderr
    assert lines[-1].startswith("bestmove ") and lines[-1] != "bestmove resign", lines

    # 深さ 1 の設定でも合法手を返す。
    code, lines, _ = run_once(engine, ["setoption name Depth value 1", "position startpos", "go", "quit"])
    assert code == 0, code
    assert lines[-1].startswith("bestmove ") and lines[-1] != "bestmove resign", lines

    # CandidateReport を有効にすると、bestmove の前に根の全候補手を info multipv 行で出す（#308）。
    code, lines, _ = run_once(
        engine,
        ["setoption name Depth value 2", "setoption name CandidateReport value true", "position startpos", "go", "quit"],
    )
    assert code == 0, code
    multipv = [line for line in lines if line.startswith("info multipv ")]
    assert len(multipv) == 30, len(multipv)
    assert all(" score cp " in line and " pv " in line for line in multipv), multipv[:2]
    scores = [int(line.split(" score cp ")[1].split()[0]) for line in multipv]
    assert scores == sorted(scores, reverse=True), scores
    assert lines[-1].startswith("bestmove "), lines
    # CandidateMargin を指定すると、最善手から margin 以内の候補だけを出し、全幅の窓より少ないノードで済む。
    code, lines, _ = run_once(
        engine,
        [
            "setoption name Depth value 3",
            "setoption name CandidateReport value true",
            "setoption name CandidateMargin value 0",
            "position startpos moves 7g7f 3c3d",
            "go",
            "quit",
        ],
    )
    assert code == 0, code
    narrow = [line for line in lines if line.startswith("info multipv ")]
    narrow_scores = {int(line.split(" score cp ")[1].split()[0]) for line in narrow}
    assert len(narrow_scores) == 1 and 1 <= len(narrow) < 39, narrow
    narrow_nodes = int(next(line for line in lines if line.startswith("info depth ")).split(" nodes ")[1])
    code, lines, _ = run_once(
        engine,
        [
            "setoption name Depth value 3",
            "setoption name CandidateReport value true",
            "position startpos moves 7g7f 3c3d",
            "go",
            "quit",
        ],
    )
    full_nodes = int(next(line for line in lines if line.startswith("info depth ")).split(" nodes ")[1])
    assert narrow_nodes < full_nodes, (narrow_nodes, full_nodes)
    # 既定（無効）では info 行を出さない。
    code, lines, _ = run_once(engine, ["setoption name Depth value 2", "position startpos", "go", "quit"])
    assert not any(line.startswith("info multipv ") for line in lines), lines

    # RiskBackup を有効にすると、info multipv に std が付き、合法な bestmove を返す。off で通常探索へ戻る（#308）。
    code, lines, _ = run_once(
        engine,
        ["setoption name Depth value 2", "setoption name RiskBackup value 0.5", "setoption name MultiPV value 3",
         "position startpos", "go nodes 4000", "quit"],
    )
    assert code == 0, code
    risk_lines = [line for line in lines if line.startswith("info multipv ")]
    assert len(risk_lines) == 3 and all(" std " in line for line in risk_lines), risk_lines
    assert lines[-1].startswith("bestmove ") and lines[-1] != "bestmove resign", lines
    code, lines, stderr = run_once(engine, ["setoption name RiskBackup value abc", "position startpos", "go nodes 500", "quit"])
    assert "RiskBackup の値が不正です" in stderr and lines[-1].startswith("bestmove "), (stderr, lines)
    # ScoreReport で通常探索の評価値を出す。
    code, lines, _ = run_once(engine, ["setoption name Depth value 2", "setoption name ScoreReport value true", "position startpos", "go", "quit"])
    assert any(line.startswith("info depth 2 nodes ") and " score cp " in line for line in lines), lines
    # GameJudge による履歴の判定: 詰みの局面では resign、千日手の履歴でも手番側が負けでなければ探索を続ける。
    code, lines, _ = run_once(engine, ["position sfen 8k/7G1/7L1/9/9/9/9/9/K8 w - 1", "go", "quit"])
    assert any(line.startswith("info string judge status") for line in lines) and lines[-1] == "bestmove resign", lines
    loop = "5i5h 5a5b 5h5i 5b5a " * 3
    code, lines, stderr = run_once(engine, [f"position startpos moves {loop}".strip(), "go nodes 500", "quit"])
    assert "合法でない手です" not in stderr, stderr
    assert any(line.startswith("info string judge status") for line in lines), lines
    assert lines[-1].startswith("bestmove ") and lines[-1] != "bestmove resign", lines

    # 後手番の玉（9a）が詰んでいる局面では合法手が無く、resign を返す（alpha_beta_search_test と同じ局面）。
    code, lines, _ = run_once(engine, ["position sfen 8k/7G1/7L1/9/9/9/9/9/K8 w - 1", "go", "quit"])
    assert code == 0, code
    assert lines[-1] == "bestmove resign", lines

    # 先手玉 1i が後手香 1a と後手飛 2a に詰まされた局面では合法手が無く、resign を返す。
    code, lines, _ = run_once(engine, ["position sfen 4k2rl/9/9/9/9/9/9/9/8K b - 1", "go", "quit"])
    assert code == 0, code
    assert lines[-1] == "bestmove resign", lines

    # コマンドライン引数を渡しても起動して正常終了する（引数は無視される）。
    completed = subprocess.run(
        [str(engine), "12345"],
        input=b"usi\nisready\nquit\n",
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        timeout=EXIT_TIMEOUT_S,
        check=False,
    )
    assert completed.returncode == 0, completed.returncode
    assert "readyok" in completed.stdout.decode("utf-8").splitlines(), completed.stdout


# {
#   責務: [main: 実行ファイルを指定して全検査を実行する]
#   引数: [argv: コマンドライン引数の一覧]
#   戻り値: [exit_code: 全検査が通れば 0、それ以外は 1、引数不足は 2]
# }
def main(argv: list[str]) -> int:
    engine = resolve_engine_path(argv)
    if engine is None or not engine.exists():
        print("使い方: usi_engine_protocol_test.py <kadoka_usi_engine のパス>", file=sys.stderr)
        return 2
    run_session(engine)
    run_batch_checks(engine)
    print("usi_engine_protocol_test: OK")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main(sys.argv))
    except (AssertionError, TimeoutError, EOFError, subprocess.TimeoutExpired) as error:
        print(f"usi_engine_protocol_test: 失敗: {error}", file=sys.stderr)
        raise SystemExit(1)
