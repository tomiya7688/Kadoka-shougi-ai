#!/usr/bin/env python3
"""真昼のほうき星の USI エンジン（#308）。

kadoka_usi_engine を子プロセスとして起動し、CandidateReport で根の全候補手の評価値と読み筋を受け取り、
学習済みの分布 Value とリスク方針で 1 手を選んで bestmove を返す。usi_match からは通常の USI エンジンとして使える。

使い方（usi_match の設定）:
  command: python3、args: [このファイル, --engine, kadoka_usi_engine のパス, --margin, 100]

setoption のうち Margin（cp）・Policy（adaptive・ev・safe・upside）・TraceFile（JSON Lines の出力先）は本エンジンが受け持つ。
ほかの setoption（Depth・EvalTerms など）は子プロセスへそのまま渡す。
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path
from typing import IO, Optional, Sequence

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import numpy as np  # noqa: E402

from game_replay import ReplayError, state_features  # noqa: E402
from learner import SUPPORT, DistValueModel, load_checkpoint  # noqa: E402
from risk_policy import GameContext, RiskPolicyError, select_policy_name  # noqa: E402
from manifest import load_manifest  # noqa: E402
from search_integration import (  # noqa: E402
    DEFAULT_EXTRA_TOPK,
    DEFAULT_MARGIN_CP,
    DEFAULT_RISK_LAMBDA,
    EXTRA_SEARCH_VARIANCE,
    POLICY_ADAPTIVE,
    CandidateLine,
    IntegrationError,
    PositionTracker,
    apply_refined_scores,
    choose_with_distributions,
    extra_search_targets,
    go_budget,
    phase_of,
    with_budget,
    parse_candidate_line,
    remaining_ms_from_go,
)

# 本エンジンが受け持つ setoption の名前（子プロセスへ渡さない）。
OWN_OPTIONS = ("Margin", "Policy", "TraceFile", "MultiPV", "AnchorScale", "Mode", "ExtraFraction", "ExtraTopK", "RiskLambda")
MODES = ("rerank", "backup")
POLICIES = (POLICY_ADAPTIVE, "ev", "safe", "upside")


# {
#   "責務": {"_is_number": "文字列が 0 以上の有限な数として読めるかを返す"},
#   "引数": {"text": "調べる文字列"},
#   "戻り値": {"ok": "読めれば真"}
# }
def _is_number(text: str) -> bool:
    try:
        return float(text) >= 0 and float(text) != float("inf")
    except ValueError:
        return False


# {
#   "責務": {"default_checkpoint_path": "manifest の先頭のチェックポイントのパスを返す"},
#   "戻り値": {"path": "チェックポイントの絶対パス"},
#   "エラー": {"ManifestError": "manifest が不正な時に送出される"}
# }
def default_checkpoint_path() -> Path:
    manifest = load_manifest()
    return HERE.parents[1] / manifest["checkpoints"][0]["path"]


# {
#   "責務": {"ChildEngine": "子プロセスの USI エンジンを起動し、行単位で送受信する"},
#   "フィールド": {"proc": "子プロセス"},
#   "副作用": "起動・終了でプロセスを作り、破棄する",
#   "エラー": {"OSError": "起動できない時に送出される"}
# }
class ChildEngine:
    # {
    #   "責務": {"__init__": "子エンジンを起動して usi の初期化を済ませ、CandidateReport を有効にする"},
    #   "引数": {"command": "子エンジンの実行ファイル"}
    # }
    def __init__(self, command: str) -> None:
        self.proc = subprocess.Popen(
            [command], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, bufsize=1
        )
        self.send("usi")
        self.read_until("usiok")
        self.send("setoption name CandidateReport value true")

    # {
    #   "責務": {"send": "子エンジンへ 1 行送る"},
    #   "引数": {"line": "送る行（改行は付けない）"}
    # }
    def send(self, line: str) -> None:
        assert self.proc.stdin is not None
        self.proc.stdin.write(line + "\n")
        self.proc.stdin.flush()

    # {
    #   "責務": {"read_until": "指定の語で始まる行まで読み、読んだ行の列を返す"},
    #   "引数": {"prefix": "終端の行の先頭の語"},
    #   "戻り値": {"lines": "終端の行を含む行の列"},
    #   "エラー": {"RuntimeError": "子エンジンが終了した時に送出される"}
    # }
    def read_until(self, prefix: str) -> list[str]:
        assert self.proc.stdout is not None
        lines: list[str] = []
        while True:
            raw = self.proc.stdout.readline()
            if raw == "":
                raise RuntimeError("子エンジンが終了しました")
            line = raw.strip()
            lines.append(line)
            if line.split(" ")[0] == prefix:
                return lines

    # {
    #   "責務": {"close": "子エンジンを終了させる"},
    #   "副作用": "quit を送り、終わらなければ強制終了する"
    # }
    def close(self) -> None:
        try:
            self.send("quit")
            self.proc.wait(timeout=2)
        except Exception:
            self.proc.kill()
        finally:
            for stream in (self.proc.stdin, self.proc.stdout):
                if stream is not None:
                    stream.close()


# {
#   "責務": {"HirumaeEngine": "USI の命令を受け、子エンジンの候補手に分布と方針を重ねて bestmove を返す"},
#   "フィールド": {
#     "child": "子エンジン", "model": "分布 Value", "tracker": "現在の局面", "margin": "採点にかける評価値の幅（cp）",
#     "policy": "方針の指定", "trace": "トレースの出力先（空なら出さない）"
#   },
#   "副作用": "標準出力へ USI の応答を出す。トレースファイルへ追記する"
# }
class HirumaeEngine:
    # {
    #   "責務": {"__init__": "子エンジンと分布 Value を用意する"},
    #   "引数": {"child": "子エンジン", "model": "分布 Value", "margin": "評価値の幅（cp）", "policy": "方針の指定"}
    # }
    def __init__(self, child: ChildEngine, model: DistValueModel, margin: int, policy: str, anchor_scale: float = 0.0) -> None:
        self.child = child
        self.model = model
        self.tracker = PositionTracker()
        self.margin = margin
        self.child.send(f"setoption name CandidateMargin value {margin}")
        self.policy = policy
        self.multipv = 1
        self.anchor_scale = anchor_scale
        self.position_ok = True
        self.mode = "rerank"
        self.extra_fraction = 0.0
        self.extra_topk = DEFAULT_EXTRA_TOPK
        self.risk_lambda = DEFAULT_RISK_LAMBDA
        self.depth = 3
        self.last_position: list[str] = ["position", "startpos"]
        self.trace: Optional[IO[str]] = None

    # {
    #   "責務": {"set_option": "setoption を処理する。自分の項目は保持し、ほかは子へ渡す"},
    #   "引数": {"tokens": "setoption の語の列"},
    #   "副作用": "Margin・Policy・TraceFile・MultiPV・AnchorScale・Mode・ExtraFraction・ExtraTopK・RiskLambda の設定を変える。ほかは子へ送る"
    # }
    def set_option(self, tokens: Sequence[str]) -> None:
        if len(tokens) >= 5 and tokens[1] == "name" and tokens[2] in OWN_OPTIONS and tokens[3] == "value":
            value = " ".join(tokens[4:])
            if tokens[2] == "Margin" and value.isdigit():
                self.margin = int(value)
                # 子の探索も同じ幅で候補を絞り、範囲外の手に探索量を使わない。
                self.child.send(f"setoption name CandidateMargin value {self.margin}")
            elif tokens[2] == "MultiPV" and value.isdigit() and int(value) >= 1:
                self.multipv = int(value)
            elif tokens[2] == "AnchorScale" and _is_number(value) and float(value) >= 0:
                self.anchor_scale = float(value)
            elif tokens[2] == "Mode" and value in MODES:
                self.mode = value
            elif tokens[2] == "ExtraFraction" and _is_number(value) and float(value) < 1.0:
                self.extra_fraction = float(value)
            elif tokens[2] == "ExtraTopK" and value.isdigit() and int(value) >= 1:
                self.extra_topk = int(value)
            elif tokens[2] == "RiskLambda" and _is_number(value):
                self.risk_lambda = float(value)
            elif tokens[2] == "Policy" and value in POLICIES:
                self.policy = value
            elif tokens[2] == "TraceFile":
                if self.trace:
                    self.trace.close()
                self.trace = open(value, "a", encoding="utf-8")
            return
        if len(tokens) >= 5 and tokens[1] == "name" and tokens[2] == "Depth" and tokens[4].isdigit():
            self.depth = int(tokens[4])
        self.child.send(" ".join(tokens))

    # {
    #   "責務": {"go": "子へ go を渡して候補手を受け取り、分布と方針で 1 手を選んで bestmove を出す"},
    #   "処理": ["子の応答から info multipv 行を集める", "候補が無い（詰み・投了）時は子の bestmove をそのまま返す", "選択に失敗した時は子の bestmove へ戻る（理由を info string に出す）"],
    #   "引数": {"tokens": "go の語の列"},
    #   "副作用": "標準出力へ info string と bestmove を出す"
    # }
    def go(self, tokens: Sequence[str]) -> None:
        if self.mode == "backup":
            self.go_backup(tokens)
            return
        # 追加探索を使う時は、最初の探索に nodes の (1 - 割合) だけ使い、残りを追加探索に回す（総量は同じ）。
        budget = go_budget(tokens)
        first_tokens = list(tokens)
        extra_nodes = 0
        if self.extra_fraction > 0 and budget is not None:
            extra_nodes = int(budget[1] * self.extra_fraction)
            first_tokens = with_budget(tokens, budget[1] - extra_nodes)
        self.child.send(" ".join(first_tokens))
        lines = self.child.read_until("bestmove")
        child_best = lines[-1].split()[1] if len(lines[-1].split()) > 1 else "resign"
        candidates: list[CandidateLine] = []
        try:
            for line in lines[:-1]:
                parsed = parse_candidate_line(line)
                if parsed is not None:
                    candidates.append(parsed)
            # 開始局面の生成のため、MultiPV が 2 以上なら上位の候補を標準の info multipv 行として出す。
            if self.multipv > 1:
                for line in lines[:-1]:
                    parsed = parse_candidate_line(line)
                    if parsed is not None and parsed.rank <= self.multipv:
                        print(line, flush=True)
            if not candidates:
                print(lines[-1], flush=True)
                return
            # 自分の局面の追跡が子と食い違っている時は、分布を使わず子の最善手を返す。
            if not self.position_ok:
                raise IntegrationError("局面の追跡が子エンジンと一致していません")
            remaining = remaining_ms_from_go(tokens, self.tracker.mover)
            result = choose_with_distributions(
                self.model, self.tracker, candidates, remaining, self.margin, self.policy, self.anchor_scale
            )
            refined_count = 0
            if extra_nodes > 0:
                targets = extra_search_targets(result.details, self.extra_topk, EXTRA_SEARCH_VARIANCE)
                if targets:
                    refined = self.extra_search(targets, candidates, extra_nodes // len(targets), budget[0])
                    refined_count = len(refined)
                    if refined:
                        candidates = apply_refined_scores(candidates, refined)
                        result = choose_with_distributions(
                            self.model, self.tracker, candidates, remaining, self.margin, self.policy, self.anchor_scale
                        )
        except (IntegrationError, ReplayError) as exc:
            print(f"info string hirumae fallback: {exc}", flush=True)
            print(f"bestmove {child_best}", flush=True)
            return
        if self.trace:
            record = result.to_record()
            record["ply"] = self.tracker.ply
            record["extra_refined"] = refined_count
            record["child_nodes"] = next(
                (int(l.split()[l.split().index("nodes") + 1]) for l in lines if l.startswith("info depth ") and " nodes " in l), None
            )
            self.trace.write(json.dumps(record, ensure_ascii=False) + "\n")
            self.trace.flush()
        print(
            f"info string hirumae policy={result.policy} considered={result.considered}/{result.total} "
            f"deviated={int(result.deviated)}",
            flush=True,
        )
        print(f"bestmove {result.move}", flush=True)

    # {
    #   "責務": {"extra_search": "分散の大きい候補だけを、1 手深く追加探索して評価値を更新する"},
    #   "処理": ["候補を指した後の局面を子へ送る", "Depth を 1 つ上げ、通常探索の評価値を ScoreReport で受け取る", "子の視点の評価値を符号反転して、根の手番側の評価値にする", "候補の完了した深さ以上まで終わった時だけ採用する", "設定と局面を元に戻す"],
    #   "引数": {"targets": "追加探索する手", "candidates": "最初の探索の候補", "nodes_each": "1 手あたりの予算（nodes か時間）", "key": "予算の語（nodes・movetime・byoyomi）"},
    #   "戻り値": {"refined": "手から更新後の評価値（根の手番側の視点）への辞書"},
    #   "副作用": "子エンジンの設定と局面を一時的に変え、元に戻す"
    # }
    def extra_search(self, targets: Sequence[str], candidates: Sequence[CandidateLine], nodes_each: int, key: str = "nodes") -> dict[str, int]:
        if nodes_each < 1:
            return {}
        by_move = {c.pv[0]: c for c in candidates}
        refined: dict[str, int] = {}
        self.child.send("setoption name CandidateReport value false")
        self.child.send("setoption name ScoreReport value true")
        self.child.send(f"setoption name Depth value {self.depth + 1}")
        try:
            base = list(self.last_position)
            for move in targets:
                if "moves" not in base:
                    probe = base + ["moves", move]
                else:
                    probe = base + [move]
                self.child.send(" ".join(probe))
                self.child.send(f"go {key} {nodes_each}")
                lines = self.child.read_until("bestmove")
                found = next((l for l in lines if l.startswith("info depth ") and " score cp " in l), None)
                if found is None:
                    continue  # 相手に合法手が無い（詰み）などで評価値が無い手は、元の評価値を保つ。
                parts = found.split()
                reached = int(parts[parts.index("depth") + 1])
                if reached >= by_move[move].depth:
                    refined[move] = -int(parts[parts.index("cp") + 1])
        finally:
            self.child.send(f"setoption name Depth value {self.depth}")
            self.child.send("setoption name ScoreReport value false")
            self.child.send("setoption name CandidateReport value true")
            self.child.send(" ".join(self.last_position))
        return refined

    # {
    #   "責務": {"go_backup": "局面の文脈からリスク係数を決め、子のリスク感応の backup 探索で着手を選ぶ"},
    #   "処理": ["根の分布の期待値から方針（ev・safe・upside）を決める", "方針をリスク係数（0・+λ・-λ）にして子へ設定する", "子の最善手をそのまま返す", "設定を元に戻す"],
    #   "引数": {"tokens": "go の語の列"},
    #   "副作用": "標準出力へ bestmove を出す。子の設定を一時的に変える"
    # }
    def go_backup(self, tokens: Sequence[str]) -> None:
        policy_name = "ev"
        try:
            if self.position_ok:
                root = state_features(self.tracker.board, self.tracker.mover, self.tracker.ply)
                probs = self.model.predict_probs(root.reshape(1, -1))[0]
                advantage = float(np.dot(np.asarray(SUPPORT), probs))
                policy_name = select_policy_name(
                    GameContext(advantage=min(1.0, max(-1.0, advantage)), phase=phase_of(self.tracker.ply), remaining_ms=remaining_ms_from_go(tokens, self.tracker.mover))
                )
        except (RiskPolicyError, ReplayError):
            policy_name = "ev"
        lam = {"ev": 0.0, "safe": self.risk_lambda, "upside": -self.risk_lambda}[policy_name]
        self.child.send(f"setoption name RiskBackup value {lam}")
        self.child.send("setoption name CandidateReport value false")
        self.child.send(f"setoption name MultiPV value {self.multipv}")
        self.child.send(" ".join(tokens))
        lines = self.child.read_until("bestmove")
        self.child.send("setoption name RiskBackup value off")
        self.child.send("setoption name CandidateReport value true")
        self.child.send("setoption name MultiPV value 1")
        if self.multipv > 1:
            for line in lines[:-1]:
                if line.startswith("info multipv "):
                    print(line, flush=True)
        if self.trace:
            self.trace.write(json.dumps({"mode": "backup", "policy": policy_name, "lambda": lam, "ply": self.tracker.ply, "deviated": False, "considered": 0, "child_nodes": None}) + "\n")
            self.trace.flush()
        print(f"info string hirumae backup policy={policy_name} lambda={lam}", flush=True)
        print(lines[-1], flush=True)

    # {
    #   "責務": {"run": "標準入力の USI 命令を処理する"},
    #   "戻り値": {"exit_code": "正常終了は 0"},
    #   "副作用": "標準入出力を使い、終了時に子エンジンを閉じる"
    # }
    def run(self) -> int:
        try:
            for raw in sys.stdin:
                tokens = raw.split()
                if not tokens:
                    continue
                command = tokens[0]
                if command == "usi":
                    print("id name Hirumae-Houkiboshi\nid author Tomiya\nusiok", flush=True)
                elif command == "isready":
                    self.child.send("isready")
                    self.child.read_until("readyok")
                    print("readyok", flush=True)
                elif command == "setoption":
                    self.set_option(tokens)
                elif command == "position":
                    # 局面を子へ渡し、自分の追跡も更新する（不正なら子と同じく無視する）。
                    self.last_position = list(tokens)
                    try:
                        self.tracker.set_position(tokens)
                        self.position_ok = True
                    except (ReplayError, ValueError) as exc:
                        self.position_ok = False
                        print(f"info string hirumae position error: {exc}", flush=True)
                    self.child.send(" ".join(tokens))
                elif command == "go":
                    self.go(tokens)
                elif command == "quit":
                    break
                elif command in ("usinewgame", "stop"):
                    continue
        finally:
            if self.trace:
                self.trace.close()
            self.child.close()
        return 0


# {
#   "責務": {"main": "引数を読み、エンジンを起動して USI の命令を処理する"},
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "正常終了は 0"}
# }
def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="真昼のほうき星の USI エンジン")
    parser.add_argument("--engine", required=True, help="kadoka_usi_engine の実行ファイル")
    parser.add_argument("--checkpoint", default=None, help="チェックポイント（省略時は manifest の先頭）")
    parser.add_argument("--margin", type=int, default=DEFAULT_MARGIN_CP)
    parser.add_argument("--policy", choices=POLICIES, default=POLICY_ADAPTIVE)
    parser.add_argument("--mode", choices=MODES, default="rerank")
    parser.add_argument("--extra-fraction", type=float, default=0.0, help="追加探索に回す nodes の割合（0 は無し）")
    parser.add_argument("--extra-topk", type=int, default=DEFAULT_EXTRA_TOPK)
    parser.add_argument("--risk-lambda", type=float, default=DEFAULT_RISK_LAMBDA)
    parser.add_argument("--anchor-scale", type=float, default=0.0, help="0 より大きければ期待値を探索の評価値に合わせる（cp の尺度）")
    args = parser.parse_args(argv)
    path = Path(args.checkpoint) if args.checkpoint else default_checkpoint_path()
    model, _ = load_checkpoint(path)
    engine = HirumaeEngine(ChildEngine(args.engine), model, args.margin, args.policy, args.anchor_scale)
    engine.mode, engine.extra_fraction, engine.extra_topk, engine.risk_lambda = args.mode, args.extra_fraction, args.extra_topk, args.risk_lambda
    return engine.run()


if __name__ == "__main__":
    sys.exit(main())
