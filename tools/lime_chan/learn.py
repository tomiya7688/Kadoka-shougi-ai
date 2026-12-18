#!/usr/bin/env python3
"""失敗の採掘から、学習・再テスト・League の A/B・昇格の判定までを複数周期まわす CLI（Issue #310 の focused retraining）。"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Any, Mapping

from core_adapter import CoreAdapter, mirror_sfen, sfen_position_id
from curriculum import CurriculumState, normalize_mix
from gate import promotion_decision
from generation import legal_neighbors
from learner import (
    DEFAULT_WEIGHTS,
    Example,
    accuracy,
    build_example,
    make_device,
    recurrence,
    split_of_state,
    train_weights,
    weights_to_spec,
)
from loop import run_focused_cycle
from manifest import DEFAULT_SETTINGS
from measure import START_SFEN, UNSEEN_OPPONENT
from pipeline import (
    DEEP_DEPTH,
    PROBE_NODES,
    SHALLOW_DEPTH,
    EngineSetting,
    ab_from_summary,
    build_match_config,
    generate_adversarial,
    league_win_rate,
    random_positions,
    run_match,
    set_results,
)
from versioning import CheckpointLedger

# 基準の評価関数（既定）。
BASE_SPEC = "material=1,king_safety=1"
# 変種を作る数の上限（親 1 件あたり）。仮の値: #310
VARIANTS_PER_PARENT = 3
# 敵対的な探索の評価回数と幅（失敗 1 件あたり）。仮の値: #310
ADVERSARIAL_BUDGET = 12
ADVERSARIAL_BEAM = 3


# {
#   "責務": {"parse_args": "学習 CLI の引数を読む"},
#   "戻り値": {"args": "argparse の結果"}
# }
def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="ライムちゃんの focused retraining（Issue #310）")
    parser.add_argument("--core", required=True)
    parser.add_argument("--engine", required=True)
    parser.add_argument("--usi-match", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--positions", type=int, default=600, help="乱数で作る局面の数")
    parser.add_argument("--audit", type=int, default=100, help="random_audit 用の追加の局面の数")
    parser.add_argument("--cycles", type=int, default=2)
    parser.add_argument("--steps", type=int, default=300)
    parser.add_argument("--games", type=int, default=20, help="League の A/B の対局数")
    parser.add_argument("--unseen-games", type=int, default=10)
    parser.add_argument("--nodes", type=int, default=PROBE_NODES)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--device", default="auto", help="auto / cpu / gpu")
    parser.add_argument("--threads", type=int, default=1)
    parser.add_argument("--memory-mb", type=int, default=3072)
    return parser.parse_args(argv)


# {
#   "責務": {"label_variants": "親の局面の変種（合法手の近傍と左右反転）を作り、深い探索で教師付けする"},
#   "引数": {"core": "CoreAdapter", "parent": "親の局面", "limit": "変種の上限", "seed": "近傍を選ぶ seed", "nodes": "ノード上限"},
#   "戻り値": {"examples": "Example の一覧（親と同じ局面は含まない）"}
# }
def label_variants(core: CoreAdapter, parent: str, limit: int, seed: int, nodes: int) -> list[Example]:
    variants = legal_neighbors(
        parent, parent, core.legal_moves, core.apply, sfen_position_id, is_terminal=core.is_terminal, limit=limit, seed=seed
    )
    states = [variant.state for variant in variants]
    mirrored = mirror_sfen(parent)
    if sfen_position_id(mirrored) != sfen_position_id(parent) and core.check(mirrored):
        states.append(mirrored)
    examples = [build_example(core, state, DEEP_DEPTH, nodes) for state in states]
    return [example for example in examples if example is not None]


# {
#   "責務": {"run": "採掘・学習の周期・exploiter・League の A/B・昇格の判定を行い、結果を辞書にする"},
#   "処理": [
#     "乱数の局面を深い探索で教師付けし、親の局面ごとに training / heldout / regression に分ける",
#     "基準の評価関数が教師と違う手を選ぶ局面を失敗とする",
#     "held-out は、held-out の親の失敗の変種（学習に使わない）とする",
#     "周期ごとに、5 区分のバッチ（通常再生・直近の失敗・過去の難問・生成した敵対例・無作為の監査）で重みを学習する",
#     "再テストの失敗率と League の勝率で採否を決め、次の周期の難易度と比率を成功率で調整する",
#     "exploiter（直近の失敗だけを学習した敵対者）が候補に勝つ局面を、過去の難問へ足す",
#     "最後に 5 集合と A/B から昇格を判定する"
#   ],
#   "引数": {"args": "parse_args の結果"},
#   "戻り値": {"report": "結果の辞書"},
#   "副作用": ["out に learn.json を作る", "usi_match を子プロセスで実行する", "PyTorch で学習する"]
# }
def run(args: argparse.Namespace) -> dict[str, Any]:
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    device = make_device(args.device, args.threads, args.memory_mb, out / "work")
    nodes = args.nodes
    usi_match = Path(args.usi_match)
    ledger = CheckpointLedger()
    with CoreAdapter(args.core) as core:
        # 局面を作る（手数を散らす）。
        raw: list[str] = []
        for index in range(args.positions + args.audit):
            _, sfen = random_positions(core, START_SFEN, 1, 6 + (index * 7) % 35, args.seed * 100000 + index)[0]
            raw.append(sfen)
        seen: set[str] = set()
        examples: list[Example] = []
        for sfen in raw:
            key = sfen_position_id(sfen)
            if key in seen:
                continue
            seen.add(key)
            example = build_example(core, sfen, DEEP_DEPTH, nodes)
            if example is not None:
                examples.append(example)
        audit_pool = examples[-args.audit :] if args.audit else []
        main_examples = examples[: len(examples) - len(audit_pool)]
        audit_pool = [e for e in audit_pool if split_of_state(e.sfen) == "training"]
        by_split: dict[str, list[Example]] = {"training": [], "heldout": [], "regression": []}
        for example in main_examples:
            by_split[split_of_state(example.sfen)].append(example)

        base_bad = {e.sfen: core.search(e.sfen, SHALLOW_DEPTH, nodes, BASE_SPEC).bestmove for e in main_examples}
        base_fail = {name: [(e, base_bad[e.sfen]) for e in items if base_bad[e.sfen] != e.label] for name, items in by_split.items()}

        # held-out の変種は、held-out の親の失敗から作る（学習の親とは別）。
        heldout_variants: list[Example] = []
        for example, _ in base_fail["heldout"]:
            heldout_variants += label_variants(core, example.sfen, VARIANTS_PER_PARENT, args.seed, nodes)
        # 学習の敵対例は、training の親の失敗から探索で作る。
        adversarial: list[Example] = []
        for number, (example, _) in enumerate(base_fail["training"]):
            result = generate_adversarial(core, f"f{number}", example.sfen, ADVERSARIAL_BUDGET, ADVERSARIAL_BEAM, args.seed, nodes)
            for _, variant in result.items[:VARIANTS_PER_PARENT]:
                built = build_example(core, variant.state, DEEP_DEPTH, nodes)
                if built is not None and split_of_state(built.sfen) == "training":
                    adversarial.append(built)

        def measure_sets(spec: str) -> dict[str, float | None]:
            return {
                "training_adversarial": accuracy(core, adversarial, spec, SHALLOW_DEPTH, nodes),
                "heldout_mutation": accuracy(core, heldout_variants, spec, SHALLOW_DEPTH, nodes),
                "old_regression": accuracy(core, by_split["regression"], spec, SHALLOW_DEPTH, nodes),
            }

        before_sets = measure_sets(BASE_SPEC)
        before_extra = {
            "training_failure_recurrence": recurrence(core, base_fail["training"], BASE_SPEC, SHALLOW_DEPTH, nodes),
            "heldout_failure_recurrence": recurrence(core, base_fail["heldout"], BASE_SPEC, SHALLOW_DEPTH, nodes),
            "training_accuracy": accuracy(core, by_split["training"], BASE_SPEC, SHALLOW_DEPTH, nodes),
            "heldout_accuracy": accuracy(core, by_split["heldout"], BASE_SPEC, SHALLOW_DEPTH, nodes),
        }

        state = CurriculumState(difficulty=0, mix=normalize_mix(DEFAULT_SETTINGS["curriculum_mix"]))
        current_weights = tuple(DEFAULT_WEIGHTS)
        current_spec = BASE_SPEC
        historical: list[Example] = []
        evidence: list[dict[str, Any]] = []
        exploiters: list[dict[str, Any]] = []
        last_accepted_version: int | None = None
        league_summary: dict[str, Any] | None = None
        training_all = by_split["training"]

        for cycle in range(args.cycles):
            # 今の採用版が失敗する training の局面が、この周期の直近の失敗。
            recent = [
                (e, core.search(e.sfen, SHALLOW_DEPTH, nodes, current_spec).bestmove)
                for e in training_all
            ]
            recent_fail = [(e, bad) for e, bad in recent if bad != e.label]
            rate_before = len(recent_fail) / max(1, len(recent))
            failed_before = recurrence(core, recent_fail, current_spec, SHALLOW_DEPTH, nodes)
            pools = {
                "general_replay": [e for e, bad in recent if bad == e.label],
                "recent_failures": [e for e, _ in recent_fail],
                "historical_hard": list(historical),
                "generated_adversarial": list(adversarial),
                "random_audit": list(audit_pool),
            }
            holder: dict[str, Any] = {}

            def train(counts: Mapping[str, int]) -> tuple[str, float]:
                mix = {name: float(value) for name, value in counts.items()}
                result = train_weights(device, pools, mix, steps=args.steps, init=current_weights, seed=args.seed + cycle)
                spec = weights_to_spec(result.weights)
                holder.update(result=result, spec=spec, counts=dict(counts))
                return spec, float(args.steps)

            def retest(spec: str) -> float:
                # 今の採用版の失敗した局面で、新しい版がなお失敗する割合（局面ごとに、採用版が選んだ手を再び選ぶ割合）。
                rate = recurrence(core, recent_fail, spec, SHALLOW_DEPTH, nodes)
                return 1.0 if rate is None else rate

            def league(spec: str) -> float:
                nonlocal league_summary
                candidate = EngineSetting(name="lime_learned", depth=SHALLOW_DEPTH, spec=spec)
                baseline = EngineSetting(name="baseline", depth=SHALLOW_DEPTH, spec=BASE_SPEC)
                summary = run_match(
                    build_match_config(args.engine, candidate, baseline, args.games, nodes, args.seed + cycle, 1),
                    out / f"ab_cycle{cycle}",
                    usi_match,
                )
                holder["summary"] = summary
                return league_win_rate(summary)

            result = run_focused_cycle(
                cycle,
                state,
                min(1.0, max(0.0, failed_before if failed_before is not None else 0.0)),
                f"浅い 1 手読みが深い探索と割れた局面の評価項目の重みに偏りがある（失敗 {len(recent_fail)} 件）",
                f"評価項目 6 つの重みを PyTorch（{device.name}）で学習し直す",
                train,
                retest,
                league,
            )
            entry = result.evidence
            learned = holder["result"]
            record = {
                "cycle": cycle,
                "decision": entry.decision,
                "reason": entry.reason,
                "failure_rate_before": entry.failure_rate_before,
                "failure_rate_after": entry.failure_rate_after,
                "league_score": entry.league_win_rate,
                "league_summary": {k: holder["summary"][k] for k in ("games", "a_win", "b_win", "draw", "score")},
                "candidate_spec": holder["spec"],
                "weights": list(learned.weights),
                "batch_counts": holder["counts"],
                "pool_draws": dict(learned.pool_draws),
                "pool_sizes": {name: len(items) for name, items in pools.items()},
                "loss_first": learned.losses[0],
                "loss_last": learned.losses[-1],
                "device": dict(learned.device),
                "difficulty_after": result.next_state.difficulty,
                "mix_after": dict(result.next_state.mix),
            }
            if entry.decision == "accept":
                version = ledger.append(
                    {"spec": holder["spec"], "steps": args.steps, "seed": args.seed + cycle},
                    [entry.hypothesis, entry.change],
                    last_accepted_version,
                )
                last_accepted_version = version.version
                record["checkpoint_version"] = version.version
                record["config_hash"] = version.config_hash
                current_weights = tuple(learned.weights)
                current_spec = holder["spec"]
                league_summary = holder["summary"]
            evidence.append(record)
            state = result.next_state

            # exploiter: 採用版の失敗だけを、正則化なしで学習した敵対者。採用版が外し、exploiter が当てる局面を過去の難問へ足す。
            fails_now = [
                e for e in training_all if core.search(e.sfen, SHALLOW_DEPTH, nodes, current_spec).bestmove != e.label
            ]
            if fails_now:
                expl = train_weights(
                    device,
                    {"recent_failures": fails_now},
                    {"general_replay": 0.0, "recent_failures": 1.0, "historical_hard": 0.0, "generated_adversarial": 0.0, "random_audit": 0.0},
                    steps=args.steps,
                    l2=0.0,
                    init=current_weights,
                    center=current_weights,
                    seed=args.seed + 1000 + cycle,
                )
                expl_spec = weights_to_spec(expl.weights)
                found = [
                    e
                    for e in training_all
                    if core.search(e.sfen, SHALLOW_DEPTH, nodes, current_spec).bestmove != e.label
                    and core.search(e.sfen, SHALLOW_DEPTH, nodes, expl_spec).bestmove == e.label
                ]
                known = {e.sfen for e in historical}
                historical += [e for e in found if e.sfen not in known]
                exploiters.append(
                    {
                        "cycle": cycle,
                        "spec": expl_spec,
                        "trained_on": len(fails_now),
                        "solves_candidate_failures": len(found),
                        "training_accuracy_exploiter": accuracy(core, training_all, expl_spec, SHALLOW_DEPTH, nodes),
                        "training_accuracy_candidate": accuracy(core, training_all, current_spec, SHALLOW_DEPTH, nodes),
                    }
                )
            # 克服できなかった周期は、historical へ直近の失敗を足す（克服済みの失敗も捨てない）。
            known = {e.sfen for e in historical}
            historical += [e for e, _ in recent_fail if e.sfen not in known][:200]

        after_sets = measure_sets(current_spec)
        after_extra = {
            "training_failure_recurrence": recurrence(core, base_fail["training"], current_spec, SHALLOW_DEPTH, nodes),
            "heldout_failure_recurrence": recurrence(core, base_fail["heldout"], current_spec, SHALLOW_DEPTH, nodes),
            "training_accuracy": accuracy(core, by_split["training"], current_spec, SHALLOW_DEPTH, nodes),
            "heldout_accuracy": accuracy(core, by_split["heldout"], current_spec, SHALLOW_DEPTH, nodes),
        }

    # League の A/B と未見の相手は、最終の版で行う（採用された版が無ければ基準と同じなので A/B は行わない）。
    candidate = EngineSetting(name="lime_final", depth=SHALLOW_DEPTH, spec=current_spec)
    baseline = EngineSetting(name="baseline", depth=SHALLOW_DEPTH, spec=BASE_SPEC)
    candidate_values = dict(after_sets)
    baseline_values = dict(before_sets)
    ab_report: dict[str, Any] | None = None
    ab = None
    if current_spec != BASE_SPEC and league_summary is not None:
        candidate_values["normal_league"] = league_win_rate(league_summary)
        baseline_values["normal_league"] = 0.5
        ab = ab_from_summary(league_summary, nodes)
        ab_report = {k: league_summary[k] for k in ("games", "a_win", "b_win", "draw", "score")}
        cand_opp = run_match(
            build_match_config(args.engine, candidate, UNSEEN_OPPONENT, args.unseen_games, nodes, args.seed + 7, 1),
            out / "unseen_candidate",
            usi_match,
        )
        base_opp = run_match(
            build_match_config(args.engine, baseline, UNSEEN_OPPONENT, args.unseen_games, nodes, args.seed + 8, 1),
            out / "unseen_baseline",
            usi_match,
        )
        candidate_values["unseen_opponent"] = league_win_rate(cand_opp)
        baseline_values["unseen_opponent"] = league_win_rate(base_opp)
    decision = promotion_decision(set_results(candidate_values, baseline_values), ab)
    return {
        "settings": {
            "positions": args.positions,
            "audit": args.audit,
            "cycles": args.cycles,
            "steps": args.steps,
            "games": args.games,
            "unseen_games": args.unseen_games,
            "nodes": nodes,
            "seed": args.seed,
            "device_requested": args.device,
            "threads": args.threads,
            "memory_mb": args.memory_mb,
        },
        "data": {
            "examples": len(examples),
            "split": {name: len(items) for name, items in by_split.items()},
            "base_failures": {name: len(items) for name, items in base_fail.items()},
            "heldout_variants": len(heldout_variants),
            "training_adversarial": len(adversarial),
            "random_audit": len(audit_pool),
            "historical_hard_final": len(historical),
        },
        "before": {"sets": before_sets, **before_extra, "spec": BASE_SPEC},
        "after": {"sets": after_sets, **after_extra, "spec": current_spec},
        "cycles": evidence,
        "exploiters": exploiters,
        "gate_values": {"candidate": candidate_values, "baseline": baseline_values},
        "ab": ab_report,
        "decision": decision,
        "device": device.describe(),
    }


# {
#   "責務": {"main": "学習 CLI を実行し、learn.json を書いて概要を表示する"},
#   "引数": {"argv": "コマンドラインの引数"},
#   "戻り値": {"exit_code": "0"}
# }
def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    report = run(args)
    path = Path(args.out) / "learn.json"
    path.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps({"before": report["before"], "after": report["after"], "decision": report["decision"]}, ensure_ascii=False, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
