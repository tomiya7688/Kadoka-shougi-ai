# 環境（審判との接続）。学習経路と評価経路を分ける。
# TrainingEnvironment は学習に渡してよい応答（合法 1 / 違法 0）だけを返す。
# EvalOracle は評価と局面生成のための合法手一覧を返す。学習コードは EvalOracle を受け取らない。

from __future__ import annotations

import subprocess
from pathlib import Path
from typing import List

from .observation import parse_board
from .vocab import square_index


# {
#   "責務": {"JudgeProcess": "審判プロセス（kadoka_tadashi_judge）と1行ずつ要求・応答をやり取りする"},
#   "フィールド": {"_proc": "審判の子プロセス", "_path": "審判の実行ファイル"},
#   "副作用": {"子プロセス": "起動し、close で終了させる"},
#   "エラー": {"起動失敗": "実行ファイルが無い・起動できない場合は OSError"}
# }
class JudgeProcess:
    def __init__(self, path: str) -> None:
        # 実行ファイルの存在を先に確かめ、分かりやすいエラーにする
        if not Path(path).is_file():
            raise FileNotFoundError(f"審判の実行ファイルがありません: {path}")
        self._path = path
        self._proc = subprocess.Popen(
            [path],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            text=True,
            encoding="utf-8",
        )

    # {
    #   "責務": {"request": "1行の要求を送り、1行の応答を受け取る"},
    #   "処理": ["要求の改行を確かめて送る", "応答を1行読む", "応答が無ければ例外にする"],
    #   "引数": {"line": "タブ区切りの要求1行"},
    #   "戻り値": {"response": "審判の応答（改行を除いた文字列）"},
    #   "エラー": {"応答なし": "審判が終了して応答が無い場合は RuntimeError"}
    # }
    def request(self, line: str) -> str:
        # 要求は1行にする（改行を含むと応答の対応が崩れるため）
        if "\n" in line:
            raise ValueError("要求に改行を含めてはいけません")
        assert self._proc.stdin is not None and self._proc.stdout is not None
        self._proc.stdin.write(line + "\n")
        self._proc.stdin.flush()
        response = self._proc.stdout.readline()
        if response == "":
            raise RuntimeError("審判から応答がありません")
        return response.rstrip("\n")

    # {
    #   "責務": {"close": "審判の子プロセスを終了させる"},
    #   "処理": ["入力を閉じる", "終了を待つ"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {"子プロセス": "終了させる"}
    # }
    def close(self) -> None:
        if self._proc.stdin is not None:
            self._proc.stdin.close()
        if self._proc.stdout is not None:
            self._proc.stdout.close()
        self._proc.wait()


# {
#   "責務": {"TrainingEnvironment": "学習に渡す審判の応答を、合法 1 / 違法 0 の二値だけに限定する"},
#   "フィールド": {"_judge": "審判プロセス"},
#   "補足": ["合法手一覧や違法理由を返すメソッドを持たない", "勝敗・駒得などの結果は扱わない"]
# }
class TrainingEnvironment:
    def __init__(self, judge_path: str) -> None:
        self._judge = JudgeProcess(judge_path)

    # {
    #   "責務": {"judge_batch": "同じ局面の候補手について、合法なら 1、違法なら 0 を返す"},
    #   "処理": ["候補ごとに JUDGE 要求を作る", "1行ずつ応答を読む", "応答を 0 か 1 の整数にする"],
    #   "引数": {"sfen": "局面の SFEN", "usis": "候補手の USI 文字列の列"},
    #   "戻り値": {"bits": "候補ごとの 1（合法）または 0（違法）"},
    #   "エラー": {"不正な応答": "0 でも 1 でもない応答は RuntimeError"}
    # }
    def judge_batch(self, sfen: str, usis: List[str]) -> List[int]:
        bits: List[int] = []
        for usi in usis:
            response = self._judge.request(f"JUDGE\t{sfen}\t{usi}")
            if response not in ("0", "1"):
                raise RuntimeError(f"審判の応答が不正です: {response}")
            bits.append(int(response))
        return bits

    # {
    #   "責務": {"close": "審判プロセスを終了させる"},
    #   "処理": ["審判プロセスの終了を依頼する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {"子プロセス": "終了させる"}
    # }
    def close(self) -> None:
        self._judge.close()


# {
#   "責務": {"EvalOracle": "評価と局面生成のため、合法手一覧と着手後の局面を審判から得る"},
#   "フィールド": {"_judge": "審判プロセス"},
#   "補足": ["学習コードには渡さない（評価・局面生成専用）"]
# }
class EvalOracle:
    def __init__(self, judge_path: str) -> None:
        self._judge = JudgeProcess(judge_path)

    # {
    #   "責務": {"legal_moves": "局面の合法手を USI の集合として返す（評価専用）"},
    #   "処理": ["LIST 要求を送る", "空白で区切って集合にする"],
    #   "引数": {"sfen": "局面の SFEN"},
    #   "戻り値": {"moves": "合法手の USI の集合"},
    #   "エラー": {"不正なSFEN": "審判が ERR を返したら RuntimeError"}
    # }
    def legal_moves(self, sfen: str) -> set:
        response = self._judge.request(f"LIST\t{sfen}")
        if response == "ERR":
            raise RuntimeError(f"局面が読めません: {sfen}")
        return set(response.split()) if response else set()

    # {
    #   "責務": {"play": "合法手を1手進めた局面の SFEN を返す（局面生成用）"},
    #   "処理": ["PLAY 要求を送る", "ERR なら例外にする"],
    #   "引数": {"sfen": "進める前の局面", "usi": "進める合法手"},
    #   "戻り値": {"sfen": "進めた後の局面"},
    #   "エラー": {"違法な手": "審判が ERR を返したら RuntimeError"}
    # }
    def play(self, sfen: str, usi: str) -> str:
        response = self._judge.request(f"PLAY\t{sfen}\t{usi}")
        if response == "ERR":
            raise RuntimeError(f"指し手で局面を進められません: {usi}")
        return response

    # {
    #   "責務": {"close": "審判プロセスを終了させる"},
    #   "処理": ["審判プロセスの終了を依頼する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {"子プロセス": "終了させる"}
    # }
    def close(self) -> None:
        self._judge.close()


# {
#   "責務": {"random_positions": "合法手をランダムに選んで進め、指定手数の局面を集める（評価と学習の局面の供給）"},
#   "処理": ["平手から始める", "各手で合法手一覧を取る", "捕獲する手を capture_bias の確率で優先する（局面の分布を変える環境側のカリキュラム）", "乱数で1手選んで進める", "合法手が無い局面で止める"],
#   "引数": {"oracle": "審判の窓口", "count": "集める局面数", "plies": "各対局で進める手数", "rng": "乱数生成器", "capture_bias": "捕獲する手を選ぶ確率（0 で一様）"},
#   "戻り値": {"positions": "局面の SFEN の列"},
#   "補足": ["局面の供給は環境側の処理で、モデルの入力にはならない", "捕獲の優先は持ち駒を作るためで、どの手が合法かは審判だけが決める"]
# }
def random_positions(oracle: EvalOracle, count: int, plies: int, rng, capture_bias: float = 0.0) -> List[str]:
    startpos = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"
    positions: List[str] = []
    while len(positions) < count:
        sfen = startpos
        for _ in range(plies):
            moves = sorted(oracle.legal_moves(sfen))
            if not moves:
                break
            chosen = rng.choice(moves)
            if capture_bias > 0.0 and rng.random() < capture_bias:
                captures = [usi for usi in moves if _is_capture(sfen, usi)]
                if captures:
                    chosen = rng.choice(captures)
            sfen = oracle.play(sfen, chosen)
            positions.append(sfen)
            if len(positions) >= count:
                break
    return positions[:count]


# {
#   "責務": {"_is_capture": "指し手が相手の駒を取るか（升が空でないか）を、局面の盤面から判定する"},
#   "処理": ["盤面を読む", "移動先の升の駒を見る", "空升なら取らない"],
#   "引数": {"sfen": "局面の SFEN", "usi": "指し手（駒打ちは取らない）"},
#   "戻り値": {"capture": "取るなら True"}
# }
def _is_capture(sfen: str, usi: str) -> bool:
    # 駒打ちは移動先が空升なので取らない
    if "*" in usi:
        return False
    cells = parse_board(sfen.split(" ")[0])
    return cells[square_index(usi[2:4])] != 0
