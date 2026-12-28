#!/usr/bin/env python3
"""番犬ヌーヌーの Python 側の bridge。kadoka_banken_nunu_bridge を呼び、定跡候補の取得と合法手の適用を行う（#509）。

コマンドとして実行すると、縄張りの設定ファイルを取り込み、anchor への到達を実際の合法手で走査します。
  python3 registry_bridge.py <territory.json> --bridge <実行ファイル> [--start-sfen <SFEN>]

実行ファイルは標準入力と標準出力で話す。局面の識別子を 1 行送ると、候補の行（USI TAB 信頼度 TAB 重み）が
並び、END の行で終わる。定跡 TSV の検査は実行ファイルが行い、不備があれば起動時に終了コード 1 で失敗する。
"""

from __future__ import annotations

import argparse
import subprocess
import sys
from pathlib import Path
from typing import Callable, NamedTuple, Sequence

from banken_nunu_territory import OpeningTerritory
from shogi_adapter import load_verified_territory

# 平手の SFEN。経路の開始局面の既定値。
STARTPOS_SFEN = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"

# 定跡候補 1 件（USI の着手・信頼度・重み）。実行ファイルの出力の 1 行に対応する。
# {
#   "責務": {"OpeningBridgeCandidate": "定跡候補 1 件を、USI の着手・信頼度・重みの組で表す"},
#   "フィールド": {
#     "usi": "候補の着手（USI 形式）",
#     "confidence": "信頼度（0 以上 1 以下）",
#     "weight": "重み（0 以上）"
#   }
# }
class OpeningBridgeCandidate(NamedTuple):
    usi: str
    confidence: float
    weight: float


# kadoka_banken_nunu_bridge を opening の動作で起動し、局面の識別子ごとに定跡候補を問い合わせる。
# {
#   "責務": {"OpeningBridge": "実行ファイルの opening 動作を起動し、局面の識別子から定跡候補を得る"},
#   "フィールド": {"_process": "起動した実行ファイルの子プロセス"},
#   "副作用": ["子プロセスを起動する（close で終了を待つ）"],
#   "補足": ["問い合わせは 1 件ずつ順に行う（同じ子プロセスを使い回す）", "with 文で使うと確実に閉じられる"]
# }
class OpeningBridge:
    # {
    #   "責務": {"__init__": "定跡 TSV を読ませて実行ファイルを起動する"},
    #   "処理": ["実行ファイルを opening と定跡のパスで起動する", "標準入力・標準出力・標準エラーをパイプにする"],
    #   "引数": {"binary": "kadoka_banken_nunu_bridge の実行ファイルのパス", "book": "定跡 TSV のパス"},
    #   "副作用": ["子プロセスを起動する"],
    #   "エラー": {"OSError": "実行ファイルを起動できない時"}
    # }
    def __init__(self, binary: Path, book: Path) -> None:
        self._process = subprocess.Popen(
            [str(binary), "opening", str(book)],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
        )

    # {
    #   "責務": {"candidates": "局面の識別子を 1 件送り、その局面の定跡候補を登録順に返す"},
    #   "処理": [
    #     "識別子が空で、タブや改行を含まないかを確かめる",
    #     "子プロセスが生きていることを確かめ、識別子を 1 行送る",
    #     "END の行まで候補の行を読み、USI・信頼度・重みに分ける"
    #   ],
    #   "引数": {"position_id": "定跡 TSV の局面の識別子"},
    #   "戻り値": {"candidates": "候補の組（定跡に無い局面は空の組）"},
    #   "副作用": ["子プロセスの標準入力へ書き、標準出力から読む"],
    #   "エラー": {
    #     "ValueError": "識別子が空、またはタブや改行を含む時",
    #     "RuntimeError": "子プロセスが終了した時（標準エラーの内容を含む）、または応答の形式が不正な時"
    #   }
    # }
    def candidates(self, position_id: str) -> tuple[OpeningBridgeCandidate, ...]:
        if not position_id or any(ch in position_id for ch in "\t\r\n"):
            raise ValueError("局面の識別子は空でなく、タブや改行を含まない必要があります")
        if self._process.poll() is not None:
            raise RuntimeError(self._dead_message())
        try:
            self._process.stdin.write(position_id + "\n")  # type: ignore[union-attr]
            self._process.stdin.flush()  # type: ignore[union-attr]
        except (BrokenPipeError, OSError) as error:
            raise RuntimeError(self._dead_message()) from error

        rows: list[OpeningBridgeCandidate] = []
        while True:
            line = self._process.stdout.readline()  # type: ignore[union-attr]
            if line == "":
                raise RuntimeError(self._dead_message())
            text = line.rstrip("\n")
            if text == "END":
                return tuple(rows)
            fields = text.split("\t")
            if len(fields) != 3:
                raise RuntimeError(f"候補の行の形式が不正です: {text}")
            rows.append(OpeningBridgeCandidate(fields[0], float(fields[1]), float(fields[2])))

    # {
    #   "責務": {"close": "標準入力を閉じ、子プロセスの終了を待って終了コードを返す"},
    #   "処理": ["標準入力を閉じる", "子プロセスの終了を待つ", "終了コードを返す"],
    #   "戻り値": {"returncode": "子プロセスの終了コード（0 は正常）"},
    #   "副作用": ["子プロセスを終了させて待つ"]
    # }
    def close(self) -> int:
        if self._process.stdin is not None and not self._process.stdin.closed:
            self._process.stdin.close()
        returncode = self._process.wait()
        if self._process.stdout is not None:
            self._process.stdout.close()
        if self._process.stderr is not None:
            self._process.stderr.close()
        return returncode

    # {
    #   "責務": {"__enter__": "with 文に入る時に自分自身を返す"},
    #   "戻り値": {"bridge": "自分自身"}
    # }
    def __enter__(self) -> "OpeningBridge":
        return self

    # {
    #   "責務": {"__exit__": "with 文を出る時に子プロセスを閉じる"},
    #   "引数": {"exc_type": "例外の型（無ければ None）", "exc": "例外（無ければ None）", "tb": "トレースバック（無ければ None）"},
    #   "副作用": ["子プロセスを閉じて待つ"]
    # }
    def __exit__(self, exc_type: object, exc: object, tb: object) -> None:
        self.close()

    # 子プロセスが終了した時の理由（標準エラーの内容）を含む文言を作る。
    # {
    #   "責務": {"_dead_message": "子プロセスが応答しない時の失敗の文言を作る"},
    #   "処理": ["子プロセスの終了を待って終了コードを得る", "標準エラーの内容を読む", "両方を含む文言にする"],
    #   "戻り値": {"message": "失敗の理由の文言"},
    #   "副作用": ["子プロセスの標準エラーを読む（終了していなければ終了を待つ）"]
    # }
    def _dead_message(self) -> str:
        returncode = self._process.wait()
        detail = self._process.stderr.read() if self._process.stderr is not None else ""  # type: ignore[union-attr]
        return f"kadoka_banken_nunu_bridge が応答しません（終了コード {returncode}）: {detail.strip()}"


# 実行ファイルの apply 動作を使う、合法手の適用関数を作る。
# {
#   "責務": {"bridge_apply_move": "kadoka_banken_nunu_bridge の apply 動作で着手を適用する関数を返す"},
#   "処理": ["SFEN と USI がタブや改行を含まないかを確かめる", "実行ファイルを apply で起動して 1 行送る", "適用後の SFEN を返す"],
#   "引数": {"binary": "kadoka_banken_nunu_bridge の実行ファイルのパス"},
#   "戻り値": {"apply_move": "SFEN と USI を受け取り、着手後の SFEN を返す関数"},
#   "副作用": ["返す関数は呼ばれるたびに子プロセスを起動する"],
#   "エラー": {"ValueError": "合法でない手や不正な SFEN の時", "OSError": "実行ファイルを起動できない時"}
# }
def bridge_apply_move(binary: Path) -> Callable[[str, str], str]:
    # {
    #   "責務": {"apply_move": "1 手を適用して着手後の SFEN を返す"},
    #   "引数": {"sfen": "現在の局面", "move": "USI の着手"},
    #   "戻り値": {"sfen": "着手後の局面"},
    #   "エラー": {"ValueError": "実行ファイルが拒否した時"}
    # }
    def apply_move(sfen: str, move: str) -> str:
        if any(ch in sfen + move for ch in "\t\r\n"):
            raise ValueError("SFEN と USI はタブや改行を含められません")
        result = subprocess.run(
            [str(binary), "apply"],
            input=f"{sfen}\t{move}\n",
            capture_output=True,
            text=True,
            encoding="utf-8",
        )
        if result.returncode != 0:
            raise ValueError(f"着手を適用できません: {result.stderr.strip()}")
        return result.stdout.rstrip("\n")

    return apply_move


# 設定ファイルから縄張りを取り込み、実際の合法手で anchor への到達を確かめる入口。
# {
#   "責務": {"import_territory": "設定ファイルの取り込みと、合法手による anchor 到達の走査をまとめて行う"},
#   "引数": {"binary": "実行ファイルのパス", "spec_path": "縄張り仕様の JSON", "start_sfen": "経路の開始局面"},
#   "戻り値": {"territory": "検査済みの縄張り", "plies": "正規経路ごとの anchor 到達手数"},
#   "エラー": {"ValueError": "仕様の不備、合法でない手、anchor に到達しない経路がある時", "OSError": "ファイルや実行ファイルを使えない時"},
#   "副作用": ["ファイルを読み、子プロセスを起動する"]
# }
def import_territory(
    binary: Path,
    spec_path: Path,
    start_sfen: str = STARTPOS_SFEN,
) -> tuple[OpeningTerritory, tuple[int, ...]]:
    return load_verified_territory(spec_path, start_sfen, bridge_apply_move(binary))


# {
#   "責務": {"main": "コマンド引数の縄張り設定を取り込んで検査し、結果を表示する"},
#   "処理": ["引数を解釈する", "import_territory を呼ぶ", "縄張りの識別子と到達手数を表示する"],
#   "引数": {"argv": "コマンド引数（None なら sys.argv）"},
#   "戻り値": {"exit_code": "成功は 0、取り込みや走査の失敗は 1"},
#   "副作用": ["標準出力と標準エラーへ書く"]
# }
def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="番犬ヌーヌーの縄張り設定を取り込んで検査します")
    parser.add_argument("spec", type=Path, help="縄張り仕様の JSON")
    parser.add_argument("--bridge", type=Path, required=True, help="kadoka_banken_nunu_bridge の実行ファイル")
    parser.add_argument("--start-sfen", default=STARTPOS_SFEN, help="経路の開始局面（既定は平手）")
    args = parser.parse_args(argv)
    try:
        territory, plies = import_territory(args.bridge, args.spec, args.start_sfen)
    except (ValueError, TypeError, OSError) as error:
        print(f"取り込みに失敗しました: {error}", file=sys.stderr)
        return 1
    print(f"{territory.territory_id}: anchor 到達手数 {','.join(str(ply) for ply in plies)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
