#!/usr/bin/env python3
"""USI エンジンで局面を評価し、評価値（cp・手番側から見た値）を1つの数値として返す CLI。

analysis_record.py の --eval-cmd に渡せます。標準入力に USI の position 行を1行受け取り、
標準出力に score cp の整数を1つ返します。エンジンのパス・探索の深さ・制限時間は必須で、
既定値を持ちません。失敗（起動・予期しない応答・score cp が無い・mate・タイムアウト）は
終了コード 2 で、理由を標準エラーに出します。
"""

from __future__ import annotations

import argparse
import math
import queue
import subprocess
import sys
import threading
import time

# 終了コード。成功は 0、失敗（入力・起動・応答・タイムアウト）は 2 を返す。
EXIT_OK = 0
EXIT_FAILURE = 2


# {
#   "責務": {"UsiEvalError": "入力の不備・エンジンの起動失敗・予期しない応答・タイムアウトを、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"UsiEvalError": "入力・エンジン・応答・タイムアウトの失敗時に送出される"}
# }
class UsiEvalError(Exception):
    pass


# {
#   "責務": {"parse_depth": "--depth の値を 1 以上の整数として受け取る"},
#   "処理": ["整数に変換する", "1 以上か検査する"],
#   "引数": {"text": "コマンドラインの文字列"},
#   "戻り値": {"depth": "1 以上の整数"},
#   "エラー": {"ArgumentTypeError": "整数でない・1 未満のとき（argparse が終了コード 2 にする）"}
# }
def parse_depth(text: str) -> int:
    try:
        depth = int(text)
    except ValueError as error:
        raise argparse.ArgumentTypeError(f"--depth は整数で指定してください: {text!r}") from error
    if depth < 1:
        raise argparse.ArgumentTypeError(f"--depth は 1 以上で指定してください: {text!r}")
    return depth


# {
#   "責務": {"parse_timeout_sec": "--timeout-sec の値を正の有限の秒数として受け取る"},
#   "処理": ["浮動小数に変換する", "有限かつ 0 より大きいか検査する"],
#   "引数": {"text": "コマンドラインの文字列"},
#   "戻り値": {"seconds": "正の有限の秒数"},
#   "エラー": {"ArgumentTypeError": "数でない・0 以下・有限でないとき（argparse が終了コード 2 にする）"}
# }
def parse_timeout_sec(text: str) -> float:
    try:
        seconds = float(text)
    except ValueError as error:
        raise argparse.ArgumentTypeError(f"--timeout-sec は数で指定してください: {text!r}") from error
    if not math.isfinite(seconds) or seconds <= 0:
        raise argparse.ArgumentTypeError(f"--timeout-sec は 0 より大きい有限の数で指定してください: {text!r}")
    return seconds


# {
#   "責務": {"parse_engine_option": "--engine-option の『名前=値』を、setoption に送る組にする"},
#   "処理": ["最初の '=' で名前と値に分ける", "名前が空・空白を含む場合は拒否する", "値に改行を含む場合は拒否する"],
#   "引数": {"text": "『名前=値』の文字列"},
#   "戻り値": {"option": "(名前, 値) の組"},
#   "エラー": {"ArgumentTypeError": "'=' が無い・名前が不正・値に改行があるとき（argparse が終了コード 2 にする）"}
# }
def parse_engine_option(text: str) -> tuple[str, str]:
    name, separator, value = text.partition("=")
    if not separator or not name or any(ch.isspace() for ch in name):
        raise argparse.ArgumentTypeError(f"--engine-option は 名前=値 で、名前に空白を含めず指定してください: {text!r}")
    if any(ch in "\r\n" for ch in value):
        raise argparse.ArgumentTypeError(f"--engine-option の値に改行を含められません: {text!r}")
    return name, value


# {
#   "責務": {"read_position_line": "標準入力から USI の position 行を1行だけ読む"},
#   "処理": ["入力全体を読む", "行数が1行か検査する", "空でなく、先頭語が position か検査する", "前後の空白を除いて返す"],
#   "引数": {"stream": "読み込み元（標準入力など）"},
#   "戻り値": {"line": "position で始まる1行の文字列"},
#   "エラー": {"UsiEvalError": "0行・2行以上・空・position で始まらないとき"}
# }
def read_position_line(stream) -> str:
    lines = stream.read().splitlines()
    if len(lines) != 1:
        raise UsiEvalError(f"標準入力は position 行を1行だけ受け付けます（受けた行数: {len(lines)}）")
    line = lines[0].strip()
    if not line:
        raise UsiEvalError("標準入力の position 行が空です")
    if line.split()[0] != "position":
        raise UsiEvalError(f"標準入力は position で始まる行である必要があります: {line!r}")
    return line


# {
#   "責務": {"score_cp_from_lines": "エンジンの応答行から、bestmove の直前の評価値（cp）を取り出す"},
#   "処理": ["score を含む info 行（info string を除く）を集める", "最後の1行を使う", "score の次が cp なら整数を返す", "mate や不明な種類はエラーにする"],
#   "引数": {"lines": "bestmove までに受けた行の配列（順序どおり）"},
#   "戻り値": {"cp": "手番側から見た評価値の整数"},
#   "エラー": {"UsiEvalError": "score を含む info が無い・mate・cp の値が整数でないとき"},
#   "補足": "score を含まない後続の info 行（nps や hashfull など）は無視します。"
# }
def score_cp_from_lines(lines: list[str]) -> int:
    scored = []
    for line in lines:
        tokens = line.split()
        if tokens[:1] == ["info"] and tokens[1:2] != ["string"] and "score" in tokens[1:]:
            scored.append(tokens)
    if not scored:
        raise UsiEvalError("bestmove の前に score を含む info 行がありません")
    tokens = scored[-1]
    index = tokens.index("score", 1)
    if index + 1 >= len(tokens):
        raise UsiEvalError("score の種類がありません")
    kind = tokens[index + 1]
    if kind == "mate":
        raise UsiEvalError("score mate は扱いません（評価値は cp で返す契約です）")
    if kind != "cp":
        raise UsiEvalError(f"予期しない score の種類です: {kind!r}")
    if index + 2 >= len(tokens):
        raise UsiEvalError("score cp の値がありません")
    try:
        return int(tokens[index + 2])
    except ValueError as error:
        raise UsiEvalError(f"score cp の値が整数ではありません: {tokens[index + 2]!r}") from error


# {
#   "責務": {"UsiEngine": "エンジンを子プロセスで起動し、USI の送信と応答の待機を行う"},
#   "処理": ["stdin と stdout をパイプにして起動する", "stdout を読む専用スレッドで行をキューへ入れる", "送信は1行ごとに flush する", "終了時は quit を送り、残ったプロセスは kill する"],
#   "引数": {"path": "エンジンの実行ファイル"},
#   "フィールド": {"_proc": "子プロセス", "_lines": "stdout から読んだ行のキュー（EOF は None）"},
#   "副作用": {"子プロセス": "起動し、close で必ず終了させる", "標準エラー": "エンジンの標準エラーは捨てる（読まないとパイプが詰まるため）"},
#   "エラー": {"UsiEvalError": "実行ファイルを起動できないとき"}
# }
class UsiEngine:
    def __init__(self, path: str) -> None:
        try:
            self._proc = subprocess.Popen(
                [path],
                stdin=subprocess.PIPE,
                stdout=subprocess.PIPE,
                stderr=subprocess.DEVNULL,
                text=True,
                encoding="utf-8",
                errors="replace",
                bufsize=1,
            )
        except OSError as error:
            raise UsiEvalError(f"エンジンを起動できません: {error}") from error
        self._lines: queue.Queue = queue.Queue()
        threading.Thread(target=self._pump, daemon=True).start()

    # {
    #   "責務": {"_pump": "エンジンの stdout を1行ずつキューへ入れる"},
    #   "処理": ["EOF か読み取り失敗まで行を読む", "終わりに None を入れて、待機側へ終了を知らせる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {"_lines": "行を入れる"}
    # }
    def _pump(self) -> None:
        try:
            while True:
                line = self._proc.stdout.readline()
                if not line:
                    break
                self._lines.put(line.rstrip("\r\n"))
        except (OSError, ValueError):
            pass
        finally:
            self._lines.put(None)

    # {
    #   "責務": {"send": "エンジンの標準入力へ1行を送る"},
    #   "処理": ["改行を付けて書き、flush する"],
    #   "引数": {"line": "送る1行（改行は付けない）"},
    #   "戻り値": {},
    #   "副作用": {"子プロセス": "標準入力へ書く"},
    #   "エラー": {"UsiEvalError": "書き込めないとき（エンジンが終了している場合を含む）"}
    # }
    def send(self, line: str) -> None:
        try:
            self._proc.stdin.write(line + "\n")
            self._proc.stdin.flush()
        except (OSError, ValueError) as error:
            raise UsiEvalError(f"エンジンへ送れません（{line!r}）: {error}") from error

    # {
    #   "責務": {"read_until": "指定の語で始まる行が来るまで応答を読み、受けた行をすべて返す"},
    #   "処理": ["期限まで1行ずつキューから取る", "先頭語が word の行で終える"],
    #   "引数": {"word": "終わりとみなす先頭語（usiok・readyok・bestmove）", "deadline": "打ち切る時刻（time.monotonic の値）"},
    #   "戻り値": {"received": "受けた行の配列（word の行を含む）"},
    #   "エラー": {"UsiEvalError": "期限を過ぎたとき・エンジンが終了したとき"}
    # }
    def read_until(self, word: str, deadline: float) -> list[str]:
        received: list[str] = []
        while True:
            received.append(self._next_line(deadline, word))
            if received[-1].split()[:1] == [word]:
                return received

    # {
    #   "責務": {"_next_line": "期限までに次の1行をキューから取る"},
    #   "処理": ["残り時間を計算する", "残りが無ければタイムアウトにする", "キューから待って取る", "None なら終了として扱う"],
    #   "引数": {"deadline": "打ち切る時刻（time.monotonic の値）", "waiting_for": "待っている語（エラー文に使う）"},
    #   "戻り値": {"line": "受けた1行"},
    #   "エラー": {"UsiEvalError": "期限を過ぎたとき・エンジンが終了したとき"}
    # }
    def _next_line(self, deadline: float, waiting_for: str) -> str:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise UsiEvalError(f"{waiting_for} を待ちましたが、タイムアウトしました")
        try:
            line = self._lines.get(timeout=remaining)
        except queue.Empty as error:
            raise UsiEvalError(f"{waiting_for} を待ちましたが、タイムアウトしました") from error
        if line is None:
            raise UsiEvalError(f"{waiting_for} を待つ間に、エンジンが終了しました")
        return line

    # {
    #   "責務": {"quit": "quit を送り、期限までにエンジンが終了するのを待つ"},
    #   "処理": ["quit を送る（既に終了していれば無視する）", "期限まで終了を待つ", "終わらなければエラーにする"],
    #   "引数": {"deadline": "打ち切る時刻（time.monotonic の値）"},
    #   "戻り値": {},
    #   "副作用": {"子プロセス": "quit を受けて終了させる"},
    #   "エラー": {"UsiEvalError": "期限までに終了しないとき"}
    # }
    def quit(self, deadline: float) -> None:
        try:
            self._proc.stdin.write("quit\n")
            self._proc.stdin.flush()
        except (OSError, ValueError):
            pass
        remaining = max(deadline - time.monotonic(), 0.0)
        try:
            self._proc.wait(timeout=remaining)
        except subprocess.TimeoutExpired as error:
            raise UsiEvalError("quit を送った後、期限までにエンジンが終了しませんでした") from error

    # {
    #   "責務": {"close": "エンジンが残っていれば kill し、入出力を閉じる"},
    #   "処理": ["実行中なら kill して終了を待つ", "標準入力を閉じる（失敗は無視する）"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {"子プロセス": "実行中なら強制終了する"}
    # }
    def close(self) -> None:
        if self._proc.poll() is None:
            self._proc.kill()
        self._proc.wait()
        for stream in (self._proc.stdin, self._proc.stdout):
            try:
                stream.close()
            except (OSError, ValueError):
                pass


# {
#   "責務": {"evaluate_position": "エンジンで局面を探索し、bestmove 直前の評価値（cp）を返す"},
#   "処理": ["制限時間の期限を決める", "usi を送って usiok を待つ", "オプションを setoption で送る", "isready を送って readyok を待つ", "position 行を送り、go depth を送る", "bestmove まで読み、評価値を取る", "quit を送って終了を待つ", "最後に必ず kill と close をする"],
#   "引数": {"engine_path": "エンジンの実行ファイル", "engine_options": "(名前, 値) の配列", "position": "position 行（1行）", "depth": "go depth の値（1 以上）", "timeout_sec": "全体の制限時間（秒）"},
#   "戻り値": {"cp": "手番側から見た評価値の整数"},
#   "副作用": {"子プロセス": "起動し、終了させる"},
#   "エラー": {"UsiEvalError": "起動・応答・評価値の取得・タイムアウトのいずれかが失敗したとき"},
#   "補足": "制限時間は1回の評価全体（quit の待ちを含む）に掛かります。"
# }
def evaluate_position(
    engine_path: str,
    engine_options: list[tuple[str, str]],
    position: str,
    depth: int,
    timeout_sec: float,
) -> int:
    deadline = time.monotonic() + timeout_sec
    engine = UsiEngine(engine_path)
    try:
        engine.send("usi")
        engine.read_until("usiok", deadline)
        for name, value in engine_options:
            engine.send(f"setoption name {name} value {value}")
        engine.send("isready")
        engine.read_until("readyok", deadline)
        engine.send(position)
        engine.send(f"go depth {depth}")
        lines = engine.read_until("bestmove", deadline)
        cp = score_cp_from_lines(lines)
        engine.quit(deadline)
        return cp
    finally:
        engine.close()


# {
#   "責務": {"build_parser": "CLI の引数を定義する"},
#   "処理": ["--engine・--depth・--timeout-sec は必須にする", "--engine-option は繰り返し可で、指定がなければ何も送らない"],
#   "引数": {},
#   "戻り値": {"parser": "argparse の parser"}
# }
def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="USI エンジンで局面を評価し、評価値（cp・手番側から見た値）を標準出力へ1つ返します。標準入力は position 行1行です。既定値はありません。"
    )
    parser.add_argument("--engine", required=True, metavar="PATH", help="USI エンジンの実行ファイル")
    parser.add_argument("--depth", required=True, type=parse_depth, metavar="N", help="go depth の値（1 以上の整数）")
    parser.add_argument("--timeout-sec", required=True, type=parse_timeout_sec, metavar="SEC", help="1回の評価全体の制限時間（秒、必須）")
    parser.add_argument(
        "--engine-option",
        action="append",
        default=None,
        type=parse_engine_option,
        metavar="NAME=VALUE",
        help="setoption として送るオプション（繰り返し可。例: EvalFile=...）",
    )
    return parser


# {
#   "責務": {"main": "CLI を実行し、評価値を標準出力へ書いて終了コードを返す"},
#   "処理": ["引数を解析する", "標準入力から position 行を読む", "エンジンで評価する", "成功なら cp を1行で出す", "失敗は理由を標準エラーへ出し、終了コード 2 を返す"],
#   "引数": {"argv": "コマンドライン引数（None なら sys.argv）"},
#   "戻り値": {"code": "終了コード（成功0、失敗2）"}
# }
def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    try:
        position = read_position_line(sys.stdin)
        cp = evaluate_position(
            args.engine,
            args.engine_option or [],
            position,
            args.depth,
            args.timeout_sec,
        )
    except UsiEvalError as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_FAILURE
    print(cp)
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
