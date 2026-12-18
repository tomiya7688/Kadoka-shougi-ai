"""Core と USI 対局に接続した、ライムちゃんの 1 回の測定（失敗の採掘、敵対的な変種、保持集合の判定、League の A/B）を行う（Issue #310）。"""

from __future__ import annotations

import hashlib
import json
import math
import random
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Mapping, Sequence

from core_adapter import CoreAdapter, SearchProbe, mirror_sfen, sfen_position_id
from gate import ABResult, SetResult
from generation import AdversarialResult, Variant, adversarial_score, adversarial_search, legal_neighbors, symmetry_variants
from manifest import DEFAULT_SETTINGS
from schema import FailureRecord

# 浅い探索と深い探索の深さ。仮の値: #310（手法の比較に使う最小の組）
SHALLOW_DEPTH = 1
DEEP_DEPTH = 3
# 評価関数の差を見る相手の spec（既定の評価関数と、駒の価値だけの評価関数）。
ALT_EVAL_SPEC = "material=1"
# 1 回の探索のノード上限。仮の値: #310
PROBE_NODES = 20000
# 勝率へ換算する評価値の尺度（センチポーン）。仮の値: #310
CP_SCALE = 400.0
# 失敗の採掘で使う局面の手数（開始局面から乱数で進める）。仮の値: #310
MINE_PLIES = 12
# split の境界（ハッシュの割合）。親単位で分ける。仮の値: #310
SPLIT_TRAINING_END = 0.7
SPLIT_HELDOUT_END = 0.85
# 対局の既定の手数上限と、定跡の手数。仮の値: #310
MATCH_MAX_PLIES = 320
MATCH_OPENING_PLIES = 8
# 学習が接続されていないことを示す例外の文言。
TRAINING_NOT_CONNECTED = "学習の実体は未接続です（Issue #310）。本環境には学習に使える将棋モデルと GPU が無いため、train は実行できません"


# {
#   "責務": {"PipelineError": "測定の入力に不備があること、または接続されていない処理を呼んだことを示す例外"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"PipelineError": "入力の不備、対局の失敗、学習の未接続のとき送出される"}
# }
class PipelineError(RuntimeError):
    pass


# {
#   "責務": {"EngineSetting": "比較する探索の設定（深さと評価関数の spec）を保持する"},
#   "フィールド": {"name": "設定の名前", "depth": "探索の深さ（1 以上）", "spec": "評価関数の spec"}
# }
@dataclass(frozen=True)
class EngineSetting:
    name: str
    depth: int
    spec: str


# {
#   "責務": {"loss_probability": "評価値（手番側の視点）から敗率（0 から 1）を求める"},
#   "処理": ["評価値を CP_SCALE で割り、ロジスティックに換算して敗率にする", "指数の溢れを防ぐ"],
#   "引数": {"score_cp": "評価値（手番側の視点、センチポーン）"},
#   "戻り値": {"probability": "手番側の敗率（0 から 1）"}
# }
def loss_probability(score_cp: float) -> float:
    exponent = score_cp / CP_SCALE
    if exponent > 700:
        return 0.0
    if exponent < -700:
        return 1.0
    return 1.0 / (1.0 + math.exp(exponent))


# {
#   "責務": {"probe_adversarial": "局面の後悔・不確実性・敗率を Core の探索から求める"},
#   "処理": [
#     "浅い探索と深い探索の評価値の差を後悔とする（探索の不安定さ）",
#     "既定の評価関数と駒の価値だけの評価関数の差を不確実性とする（評価器の割れ）",
#     "深い探索の評価値から敗率を求める"
#   ],
#   "引数": {"core": "CoreAdapter", "sfen": "局面", "nodes": "1 回の探索のノード上限"},
#   "戻り値": {"values": "(後悔 cp, 不確実性 0 から 1, 敗率 0 から 1) の tuple"}
# }
def probe_adversarial(core: CoreAdapter, sfen: str, nodes: int = PROBE_NODES) -> tuple[float, float, float]:
    shallow = core.search(sfen, SHALLOW_DEPTH, nodes)
    deep = core.search(sfen, DEEP_DEPTH, nodes)
    alternative = core.search(sfen, DEEP_DEPTH, nodes, ALT_EVAL_SPEC)
    regret_cp = float(abs(deep.score - shallow.score))
    uncertainty = min(1.0, abs(deep.score - alternative.score) / DEFAULT_SETTINGS["regret_cap_cp"])
    return regret_cp, uncertainty, loss_probability(deep.score)


# {
#   "責務": {"generate_adversarial": "失敗の局面から、合法手の近傍と左右反転を広げ、敵対度の高い変種を探索で集める"},
#   "処理": [
#     "失敗の局面を種にする",
#     "各段で、合法手の近傍（上限つき）と左右反転（合法なもの）を子にする",
#     "子を Core の探索で採点し、予算の範囲で beam 件だけ広げる"
#   ],
#   "引数": {
#     "core": "CoreAdapter",
#     "parent_id": "失敗の ID",
#     "sfen": "失敗の局面",
#     "budget": "評価（探索）の回数の上限（0 以上）",
#     "beam": "各段で広げる件数（1 以上）",
#     "seed": "近傍の部分集合を決める seed",
#     "nodes": "1 回の探索のノード上限"
#   },
#   "戻り値": {"result": "AdversarialResult（得点の高い順の変種と評価回数）"},
#   "エラー": {"GenerationError": "予算や beam が不正なとき（generation 側で送出）"}
# }
def generate_adversarial(
    core: CoreAdapter,
    parent_id: str,
    sfen: str,
    budget: int,
    beam: int = 4,
    seed: int = 0,
    nodes: int = PROBE_NODES,
) -> AdversarialResult:
    seeds = [Variant(parent_id, None, sfen, sfen_position_id(sfen), "failure_seed")]

    # 子の候補は、合法手の近傍と左右反転。
    def expand(variant: Variant) -> list[Variant]:
        children = legal_neighbors(
            parent_id,
            variant.state,
            core.legal_moves,
            core.apply,
            sfen_position_id,
            is_terminal=core.is_terminal,
            seed=seed,
        )
        children += symmetry_variants(parent_id, variant.state, {"mirror_lr": mirror_sfen}, core.check, sfen_position_id)
        return children

    # 得点は、Core の探索から求めた敵対度（重み付きの和）。
    def score(variant: Variant) -> float:
        regret, uncertainty, loss = probe_adversarial(core, variant.state, nodes)
        return adversarial_score(regret, uncertainty, loss)

    return adversarial_search(seeds, expand, score, budget, beam)


# {
#   "責務": {"random_positions": "開始局面から乱数で合法手を進め、評価する局面の一覧を作る"},
#   "処理": ["開始局面から、各手で合法手を 1 つ選んで適用する", "終局になったら止める", "各手数の局面を一覧にする"],
#   "引数": {"core": "CoreAdapter", "root": "開始局面の SFEN", "count": "局面の数", "plies": "1 局面あたりの手数", "seed": "乱数の seed"},
#   "戻り値": {"positions": "(手数, SFEN) の一覧"}
# }
def random_positions(core: CoreAdapter, root: str, count: int, plies: int, seed: int) -> list[tuple[int, str]]:
    rng = random.Random(seed)
    positions: list[tuple[int, str]] = []
    for _ in range(count):
        sfen = root
        played = 0
        while played < plies and not core.is_terminal(sfen):
            moves = core.legal_moves(sfen)
            if not moves:
                break
            sfen = core.apply(sfen, rng.choice(sorted(moves)))
            played += 1
        positions.append((played, sfen))
    return positions


# {
#   "責務": {"split_of": "失敗の ID から split（training、heldout、regression）を決める（同じ親は同じ split になる）"},
#   "処理": ["ID の sha256 から 0 から 1 の値を作る", "値の範囲で split を決める"],
#   "引数": {"failure_id": "失敗の ID"},
#   "戻り値": {"split": "training、heldout、regression のいずれか"}
# }
def split_of(failure_id: str) -> str:
    digest = hashlib.sha256(failure_id.encode("utf-8")).digest()
    value = int.from_bytes(digest[:8], "big") / float(1 << 64)
    if value < SPLIT_TRAINING_END:
        return "training"
    if value < SPLIT_HELDOUT_END:
        return "heldout"
    return "regression"


# {
#   "責務": {"mine_failures": "乱数の局面で浅い探索と深い探索の最善手が割れた局面を、失敗の記録として採掘する"},
#   "処理": [
#     "局面ごとに浅い探索と深い探索の最善手を求める",
#     "最善手が同じなら失敗にしない",
#     "割れた局面は、浅い探索の手を actual_move、深い探索の手を stronger_alternatives として記録する",
#     "確信度は浅い探索の評価から、深刻度は評価の差から求める",
#     "split は失敗の ID から決める（親単位）"
#   ],
#   "引数": {"core": "CoreAdapter", "positions": "(手数, SFEN) の一覧", "nodes": "探索のノード上限"},
#   "戻り値": {"records": "FailureRecord の一覧"}
# }
def mine_failures(core: CoreAdapter, positions: Sequence[tuple[int, str]], nodes: int = PROBE_NODES) -> list[FailureRecord]:
    records: list[FailureRecord] = []
    cap = DEFAULT_SETTINGS["regret_cap_cp"]
    for ply, sfen in positions:
        if core.is_terminal(sfen):
            continue
        shallow = core.search(sfen, SHALLOW_DEPTH, nodes)
        deep = core.search(sfen, DEEP_DEPTH, nodes)
        if shallow.bestmove == deep.bestmove or shallow.bestmove == "resign":
            continue
        digest = hashlib.sha256(f"{sfen}|{shallow.bestmove}|{deep.bestmove}".encode("utf-8")).hexdigest()[:16]
        failure_id = f"mined-{digest}"
        records.append(
            FailureRecord(
                failure_id=failure_id,
                game="shogi",
                ply=ply,
                state=sfen,
                actual_move=shallow.bestmove,
                result="unknown",
                severity=min(1.0, abs(deep.score - shallow.score) / cap),
                confidence_at_failure=1.0 - loss_probability(shallow.score),
                root_cause_tags=("horizon_search",),
                source="generated",
                source_model=f"shallow_depth{SHALLOW_DEPTH}",
                split=split_of(failure_id),
                status="unresolved",
                stronger_alternatives=(deep.bestmove,),
                disagreement=min(1.0, abs(deep.score - shallow.score) / cap),
                reproduction={"nodes": nodes, "shallow_depth": SHALLOW_DEPTH, "deep_depth": DEEP_DEPTH},
                provenance={"method": "mine_failures", "shallow_score": shallow.score, "deep_score": deep.score},
            )
        )
    return records


# {
#   "責務": {"failure_rate": "局面の一覧で、設定の探索が失敗の手（actual_move）を再び選ぶ割合を求める"},
#   "処理": ["各記録の局面を、設定の深さと評価関数で探索する", "最善手が actual_move と同じなら失敗とする", "失敗の割合を返す"],
#   "引数": {"core": "CoreAdapter", "records": "FailureRecord の一覧", "setting": "EngineSetting", "nodes": "探索のノード上限"},
#   "戻り値": {"rate": "失敗の割合（0 から 1）。記録が無いときは None"}
# }
def failure_rate(core: CoreAdapter, records: Sequence[FailureRecord], setting: EngineSetting, nodes: int = PROBE_NODES) -> float | None:
    if not records:
        return None
    failed = 0
    for record in records:
        probe: SearchProbe = core.search(record.state, setting.depth, nodes, setting.spec)
        if probe.bestmove == record.actual_move:
            failed += 1
    return failed / len(records)


# {
#   "責務": {"build_match_config": "2 つの探索設定を、usi_match の設定（同一計算量の対局）にする"},
#   "処理": [
#     "両エンジンに同じ go nodes を与える（同一計算量）",
#     "探索の深さと評価関数は setoption で渡す",
#     "候補を a、基準を b にする"
#   ],
#   "引数": {
#     "engine_command": "USI エンジンの実行ファイル（kadoka_usi_engine）",
#     "candidate": "候補の EngineSetting",
#     "baseline": "基準の EngineSetting",
#     "games": "対局数（1 以上）",
#     "nodes": "1 手あたりのノード上限（両者で同じ）",
#     "seed": "開始局面の seed",
#     "jobs": "並列数"
#   },
#   "戻り値": {"config": "usi_match の設定の辞書"}
# }
def build_match_config(
    engine_command: str,
    candidate: EngineSetting,
    baseline: EngineSetting,
    games: int,
    nodes: int,
    seed: int,
    jobs: int = 1,
) -> dict[str, Any]:
    def engine(setting: EngineSetting) -> dict[str, Any]:
        return {
            "name": setting.name,
            "command": engine_command,
            "options": {"Depth": setting.depth, "EvalTerms": setting.spec},
        }

    return {
        "engines": {"a": engine(candidate), "b": engine(baseline)},
        "match": {
            "games": games,
            "seed": seed,
            "go": {"nodes": nodes},
            "max_plies": MATCH_MAX_PLIES,
            "opening_plies": MATCH_OPENING_PLIES,
            "jobs": jobs,
            "timeout_margin_ms": 5000,
            "pass_threshold": DEFAULT_SETTINGS["ab_min_win_rate"],
        },
    }


# {
#   "責務": {"run_match": "usi_match で対局を行い、summary.json の内容を返す"},
#   "処理": ["設定を一時ファイルに書く", "usi_match を子プロセスで実行する", "summary.json を読む"],
#   "引数": {"config": "usi_match の設定の辞書", "out_dir": "出力先のディレクトリ", "usi_match": "usi_match.py の場所"},
#   "戻り値": {"summary": "summary.json の辞書（a_win・b_win・draw・games・score を含む）"},
#   "副作用": ["out_dir に games.jsonl と summary.json を作る", "子プロセスで対局を実行する"],
#   "エラー": {"PipelineError": "usi_match が失敗したとき（標準エラーの末尾を含む）"}
# }
def run_match(config: Mapping[str, Any], out_dir: Path, usi_match: Path) -> dict[str, Any]:
    out_dir.mkdir(parents=True, exist_ok=True)
    config_path = out_dir / "match_config.json"
    config_path.write_text(json.dumps(config, ensure_ascii=False, indent=2), encoding="utf-8")
    completed = subprocess.run(
        [sys.executable, str(usi_match), "--config", str(config_path), "--out", str(out_dir / "match")],
        capture_output=True,
        text=True,
        check=False,
    )
    if completed.returncode != 0:
        raise PipelineError("usi_match が失敗しました: " + completed.stderr[-2000:])
    summary_path = out_dir / "match" / "summary.json"
    return json.loads(summary_path.read_text(encoding="utf-8"))


# {
#   "責務": {"ab_from_summary": "usi_match の summary を、同一計算量の A/B の入力（ABResult）にする"},
#   "処理": ["候補の勝ち、引き分け、対局数を取る", "両者の計算量は同じ 1 手のノード上限にする"],
#   "引数": {"summary": "usi_match の summary の辞書", "nodes": "1 手あたりのノード上限（両者で同じ）"},
#   "戻り値": {"ab": "ABResult"}
# }
def ab_from_summary(summary: Mapping[str, Any], nodes: int) -> ABResult:
    return ABResult(
        candidate_wins=int(summary["a_win"]),
        draws=int(summary["draw"]),
        games=int(summary["games"]),
        candidate_compute=float(nodes),
        baseline_compute=float(nodes),
    )


# {
#   "責務": {"league_win_rate": "usi_match の summary から、候補の得点率（勝ち + 引き分けの半分を対局数で割った値）を返す"},
#   "引数": {"summary": "usi_match の summary の辞書"},
#   "戻り値": {"rate": "得点率（0 から 1）"}
# }
def league_win_rate(summary: Mapping[str, Any]) -> float:
    return float(summary["score"])


# {
#   "責務": {"train_not_connected": "学習が接続されていないことを示す。学習の結果を偽って返さない"},
#   "引数": {"counts": "区分ごとのバッチの件数（使わない）"},
#   "エラー": {"PipelineError": "常に送出される（TRAINING_NOT_CONNECTED）"}
# }
def train_not_connected(counts: Mapping[str, int]) -> tuple[str, float]:
    raise PipelineError(TRAINING_NOT_CONNECTED)


# {
#   "責務": {"set_results": "5 つの集合の測定値から、昇格の判定に渡す SetResult の一覧を作る（測れない集合は含めない）"},
#   "処理": ["値が None の集合は一覧に入れない（判定は判定不能として不採用になる）", "値は高いほど良いものとして渡す（失敗の集合は呼び出し側が 1 から失敗率を引く）"],
#   "引数": {"candidate": "集合名から候補の値への対応（None は測れていない）", "baseline": "集合名から基準の値への対応"},
#   "戻り値": {"results": "SetResult の一覧"}
# }
def set_results(candidate: Mapping[str, float | None], baseline: Mapping[str, float | None]) -> list[SetResult]:
    results: list[SetResult] = []
    for name in candidate:
        cand = candidate[name]
        base = baseline.get(name)
        if cand is None or base is None:
            continue
        results.append(SetResult(name=name, candidate=cand, baseline=base, higher_is_better=True))
    return results
