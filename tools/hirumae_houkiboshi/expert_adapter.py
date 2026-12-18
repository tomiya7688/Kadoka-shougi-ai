#!/usr/bin/env python3
"""真昼のほうき星を、賢者メリースライムの Risk-aware Expert として呼べる形にする（#308、#16、#443）。

#443 の Expert 契約（capability・version・対応規則・入出力の尺度・費用・取消・資源・出自、
root evidence の各項目）に沿って、仕様（EXPERT_SPEC）と、1 局面の評価（HirumaeExpert.evaluate）を提供する。
評価は子の探索エンジン（kadoka_usi_engine）と分布 Value を使い、候補手ごとの root evidence を返す。

メリースライム本体（MerrySlimeEngine）はリポジトリに未実装のため、本モジュールは呼ばれる側の接続口である。
標準ライブラリと numpy だけを使う。
"""

from __future__ import annotations

import time
from pathlib import Path
from typing import Any, Callable, Optional, Sequence

from learner import DistValueModel, load_checkpoint
from manifest import load_manifest
from search_integration import (
    DEFAULT_MARGIN_CP,
    MATE_SCORE_THRESHOLD,
    POLICY_ADAPTIVE,
    CandidateLine,
    IntegrationError,
    PositionTracker,
    choose_with_distributions,
    parse_candidate_line,
    remaining_ms_from_go,
)
from usi_engine import ChildEngine

# 報告の形式の版。項目を変えたら上げる。
ROOT_EVIDENCE_FORMAT = "risk-root-evidence-v1"


class ExpertCancelled(Exception):
    pass


# {
#   "責務": {"build_expert_spec": "#443 の ExpertSpec に当たる、能力・費用・取消・資源・出自の宣言を作る"},
#   "引数": {"model_version": "予測モデルの版", "calibration_version": "校正の版"},
#   "戻り値": {"spec": "JSON に変換できる辞書"}
# }
def build_expert_spec(model_version: str, calibration_version: str) -> dict[str, Any]:
    return {
        "id": "hirumae-houkiboshi",
        "role": "risk-aware-expert",
        "issue": 308,
        "capability": {
            "outputs": ["candidate_scores", "candidate_distributions", "risk_metrics", "selected_move"],
            "perspective": "side_to_move",
            "supported_rules": "Kadoka 将棋の通常規則（局面は USI の position で渡す）",
            "supported_history": "startpos または sfen からの指し手列。千日手などの履歴規則は子エンジン（Core）の対応に従う",
        },
        "scale": {
            "input": "USI の position と go（nodes・movetime・btime・wtime・byoyomi）",
            "score_cp": "手番側の視点の整数（cp）。詰みは約 ±1,000,000 から手数を引いた値",
            "distribution_value": "[-1, 1]（+1 が勝ち、0 が引き分け、-1 が負け）。手番側の視点",
        },
        "cost_profile": {
            "search": "根の全候補を全幅の窓で探索する（通常探索より根で約 2〜3 倍のノード）",
            "distribution_inference": "候補 1 件あたり約 0.03 ミリ秒以下（numpy・CPU）",
            "bounded_by": "go の nodes・時間",
        },
        "cancel_contract": "探索の開始前と終了後に cancel_check を確認する。探索の途中では中断せず、go の nodes・時間の上限で有界",
        "resources": {"device": "cpu", "memory": "分布モデルの重み 594 個（約 4.7 キロバイト）と子エンジン 1 つ"},
        "provenance": {"model_version": model_version, "calibration_version": calibration_version},
    }


# {
#   "責務": {"evidence_from_detail": "候補 1 件の記録を、root evidence の 1 項目にする"},
#   "処理": ["評価値の種類を決める（詰みは mate_score、それ以外は exact_at_depth）", "分布の指標を不確実性と合わせて載せる"],
#   "引数": {"detail": "IntegrationResult.details の 1 件", "nodes": "子エンジンの探索ノード数", "elapsed_ms": "経過ミリ秒"},
#   "戻り値": {"evidence": "JSON に変換できる辞書"}
# }
def evidence_from_detail(detail: dict[str, Any], nodes: Optional[int], elapsed_ms: float) -> dict[str, Any]:
    score = detail["score_cp"]
    is_mate = abs(score) >= MATE_SCORE_THRESHOLD
    metrics = detail["metrics"]
    return {
        "move": detail["move"],
        "pv": detail["pv"],
        "perspective": "side_to_move",
        "score_cp": score,
        "score_type": "mate_score" if is_mate else "exact_at_depth",
        "bound": "exact",
        "completed_depth": detail["depth"],
        "nodes": nodes,
        "elapsed_ms": round(elapsed_ms, 3),
        "proof_certificate": None,
        "proven": detail["proven"],
        "distribution_metrics": metrics,
        "uncertainty": {"variance": metrics["variance"], "entropy": metrics["entropy"]},
    }


# {
#   "責務": {"HirumaeExpert": "局面と予算を受け取り、候補手ごとの root evidence を返す Expert"},
#   "フィールド": {"child": "子の探索エンジン", "model": "分布 Value", "versions": "model_version と calibration_version"},
#   "副作用": "子エンジンのプロセスを保持する。close で終了する",
#   "エラー": {"ExpertCancelled": "取消が確認された時に送出される"}
# }
class HirumaeExpert:
    # {
    #   "責務": {"__init__": "子エンジンを起動し、モデルを読む"},
    #   "引数": {"engine_command": "kadoka_usi_engine の実行ファイル", "checkpoint": "チェックポイントのパス", "options": "子へ渡す setoption（例 Depth）"}
    # }
    def __init__(self, engine_command: str, checkpoint: Path, options: Optional[dict[str, Any]] = None) -> None:
        self.model: DistValueModel
        self.model, record = load_checkpoint(checkpoint)
        self.model_version = record["model_version"]
        # 校正の版は manifest のチェックポイント記録から引く（予測の版と別に管理するため）。
        matches = [c for c in load_manifest()["checkpoints"] if c["model_version"] == self.model_version]
        if not matches:
            raise IntegrationError(f"manifest に無いチェックポイントです: {self.model_version}")
        self.calibration_version = matches[0]["calibration_version"]
        self.child = ChildEngine(engine_command)
        for key, value in (options or {}).items():
            self.child.send(f"setoption name {key} value {value}")

    # {
    #   "責務": {"spec": "この Expert の宣言を返す"},
    #   "戻り値": {"spec": "build_expert_spec の辞書"}
    # }
    def spec(self) -> dict[str, Any]:
        return build_expert_spec(self.model_version, self.calibration_version)

    # {
    #   "責務": {"evaluate": "局面と go の予算で探索し、候補手ごとの evidence と、方針が選んだ手を返す"},
    #   "処理": ["探索の前に取消を確認する", "position と go を子へ送り、候補手の行を集める", "分布と方針で選ぶ", "探索の後にも取消を確認する"],
    #   "引数": {
    #     "position_tokens": "position コマンドの語の列", "go_tokens": "go コマンドの語の列（例 ['go','nodes','4000']）",
    #     "margin_cp": "採点にかける評価値の幅", "policy": "方針の指定", "cancel_check": "取消の有無を返す関数（省略可）"
    #   },
    #   "戻り値": {"report": "format・versions・selected・moves（root evidence の列）を持つ辞書"},
    #   "エラー": {"ExpertCancelled": "取消が確認された時", "IntegrationError": "候補が無い時（終局・詰み）"}
    # }
    def evaluate(
        self,
        position_tokens: Sequence[str],
        go_tokens: Sequence[str],
        margin_cp: int = DEFAULT_MARGIN_CP,
        policy: str = POLICY_ADAPTIVE,
        cancel_check: Optional[Callable[[], bool]] = None,
    ) -> dict[str, Any]:
        if cancel_check is not None and cancel_check():
            raise ExpertCancelled("探索の開始前に取消されました")
        tracker = PositionTracker()
        tracker.set_position(position_tokens)
        self.child.send(f"setoption name CandidateMargin value {margin_cp}")
        started = time.monotonic()
        self.child.send(" ".join(position_tokens))
        self.child.send(" ".join(go_tokens))
        lines = self.child.read_until("bestmove")
        elapsed_ms = (time.monotonic() - started) * 1000.0
        if cancel_check is not None and cancel_check():
            raise ExpertCancelled("探索の終了後に取消されました")
        candidates: list[CandidateLine] = [c for c in (parse_candidate_line(l) for l in lines[:-1]) if c is not None]
        if not candidates:
            raise IntegrationError("候補が無いため評価できません（終局または詰み）")
        nodes = next((int(l.split()[l.split().index("nodes") + 1]) for l in lines if l.startswith("info depth ") and " nodes " in l), None)
        result = choose_with_distributions(
            self.model, tracker, candidates, remaining_ms_from_go(go_tokens, tracker.mover), margin_cp, policy
        )
        return {
            "format": ROOT_EVIDENCE_FORMAT,
            "versions": {"model_version": self.model_version, "calibration_version": self.calibration_version},
            "selected": {
                "move": result.move,
                "policy": result.policy,
                "reason": result.selection.reason,
                "deviated_from_scalar_best": result.deviated,
            },
            "root": {"expected_value": result.root_advantage, "candidates_total": result.total, "candidates_considered": result.considered},
            "moves": [evidence_from_detail(d, nodes, elapsed_ms) for d in result.details],
        }

    # {
    #   "責務": {"close": "子エンジンを終了する"},
    #   "副作用": "子プロセスを終了させる"
    # }
    def close(self) -> None:
        self.child.close()
