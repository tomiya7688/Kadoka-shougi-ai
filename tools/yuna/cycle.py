#!/usr/bin/env python3
"""ユナの 1 サイクル: 自分のリーグの自己対局 → 教師サンプル → 蒸留 → 学習後の対局とゲート判定（Issue #316）。

手順:
  1. 世代 g0（seed 固定の初期モデル）の自己対局を tools/usi_match で行う（相手は自分の世代だけ）
  2. 棋譜から教師サンプルを作り、学習前の方策 KL を測る
  3. 段階学習（易しい段 → 全体）で g1 を作り、学習後の方策 KL を測る
  4. g1 と g0 を対局させ、match_gate で Wilson 下限のゲートを判定する
結果は作業場所の cycle_result.json に書く。
起動例: `python3 tools/yuna/cycle.py --workdir <dir> --kadoka-engine <kadoka_usi_engine>`
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path
from collections import Counter
from typing import Any, Dict, List, Optional, Tuple

_TOOLS = Path(__file__).resolve().parents[1]
if str(_TOOLS) not in sys.path:
    sys.path.insert(0, str(_TOOLS))

import torch  # noqa: E402

from privileged_distill.dataset import write_student_shard  # noqa: E402
from privileged_distill.distill import DistillConfig, evaluate_kl  # noqa: E402
from privileged_distill.leakage import LeakageResult  # noqa: E402
from privileged_distill.student import StudentNet  # noqa: E402

from yuna.bundle import save_bundle  # noqa: E402
from yuna.config import yuna_schema  # noqa: E402
from yuna.kadoka_match import run_kadoka_match  # noqa: E402
from yuna.kadoka_teacher import KadokaSearchExpert  # noqa: E402
from yuna.match_gate import gate_from_match, read_games  # noqa: E402
from yuna.pipeline import run_yuna_training  # noqa: E402
from yuna.selfplay_samples import samples_from_games  # noqa: E402
from yuna.shogi_codec import N_IN, POLICY_DIM  # noqa: E402

ENGINE = _TOOLS / "yuna" / "usi_engine.py"
MATCH = _TOOLS / "usi_match" / "usi_match.py"
OWN_LEAGUE_ID = "yuna-main"
NAME_G0 = "yuna-g0"
NAME_G1 = "yuna-g1"
# 教師サンプルに使う各局の先頭の手数（時間の都合の仮の値、#316 実測後に定義）
DEFAULT_SAMPLE_PLIES = 80
DEFAULT_MAX_PLIES = 320  # 仮の値 #316（温度付き選択で手数上限に届く局を減らし、駒割裁定の前に決着を増やす）
KADOKA_MATCH_GAMES = 40  # 仮の値 #316（Kadoka 探索との対局の局数。偶数で開始局面を 20 通りにする）
DEFAULT_TEMPERATURE = 1.0  # 仮の値 #316（方策の 1/T 乗でサンプリングし、同一手の循環を避ける）


# {
#   "責務": {"match_config": "2 つの Yuna 世代の対局設定（usi_match の JSON）を作る"},
#   "処理": ["両側とも yuna_engine.py を --model 付きで起動する設定にする", "go は nodes 1（エンジンは探索しないため）"],
#   "引数": {"name_a": "a 側の名前", "bundle_a": "a 側のモデル", "name_b": "b 側の名前", "bundle_b": "b 側のモデル", "games": "局数", "max_plies": "最大手数", "seed": "乱数の種"},
#   "戻り値": {"cfg": "設定の辞書"}
# }
def match_config(name_a: str, bundle_a: Path, name_b: str, bundle_b: Path, games: int, max_plies: int, seed: int, temperature: float = 0.0) -> Dict[str, Any]:
    sampling = ["--temperature", str(temperature), "--seed", str(seed)]
    return {
        "engines": {
            "a": {"name": name_a, "command": sys.executable, "args": [str(ENGINE), "--model", str(bundle_a), *sampling]},
            "b": {"name": name_b, "command": sys.executable, "args": [str(ENGINE), "--model", str(bundle_b), *sampling]},
        },
        "match": {
            "games": games,
            "seed": seed,
            "max_plies": max_plies,
            "opening_plies": 8,
            "opening_mode": "random_legal",
            "jobs": 1,
            "pass_threshold": 0.55,
            "go": {"nodes": 1},
        },
    }


# {
#   "責務": {"run_match": "設定を tools/usi_match で実行し、games.jsonl の場所を返す"},
#   "処理": ["設定を書き、usi_match を子プロセスで実行する", "終了コードが 0 か 3（判定未達）以外ならエラー"],
#   "引数": {"cfg": "設定の辞書", "out_dir": "出力先", "label": "表示用の名前"},
#   "戻り値": {"games_path": "games.jsonl のパス", "summary": "summary.json の内容"},
#   "エラー": {"RuntimeError": "usi_match が失敗した"}
# }
def run_match(cfg: Dict[str, Any], out_dir: Path, label: str) -> Dict[str, Any]:
    out_dir.mkdir(parents=True, exist_ok=True)
    cfg_path = out_dir / "config.json"
    cfg_path.write_text(json.dumps(cfg, ensure_ascii=False, indent=2), encoding="utf-8")
    proc = subprocess.run(
        [sys.executable, str(MATCH), "--config", str(cfg_path), "--out", str(out_dir)],
        capture_output=True,
        text=True,
        encoding="utf-8",
    )
    if proc.returncode not in (0, 3):
        raise RuntimeError(f"{label} の対局が失敗しました: {proc.stderr[-2000:]}")
    summary = json.loads((out_dir / "summary.json").read_text(encoding="utf-8"))
    print(f"[{label}] {proc.stdout.strip()}", flush=True)
    return {"games_path": out_dir / "games.jsonl", "summary": summary}


# {
#   "責務": {"parameter_count": "モデルの学習可能な重みの数（本番計算量の代理値）を返す"},
#   "処理": ["全パラメータの要素数を合計する"],
#   "引数": {"model": "StudentNet"},
#   "戻り値": {"count": "重みの数"}
# }
def parameter_count(model: StudentNet) -> int:
    return int(sum(p.numel() for p in model.parameters()))


# {
#   "責務": {"run_cycle": "1 サイクル（自己対局・学習・対局・ゲート）を実行し、結果の辞書を返す"},
#   "処理": [
#     "初期モデル g0 を作って保存し、自己対局の棋譜を得る",
#     "棋譜から教師サンプルを作り、学習前の方策 KL を測る",
#     "run_yuna_training で g1 を学習し、学習後の方策 KL と漏洩検査を得る",
#     "g1 対 g0 の対局を行い、gate_from_match で判定する"
#   ],
#   "引数": {
#     "workdir": "作業場所", "kadoka_engine": "kadoka_usi_engine のパス", "selfplay_games": "自己対局の局数（偶数）",
#     "match_games": "判定の局数（偶数）", "max_plies": "最大手数", "width": "幅", "depth": "残差ブロック数",
#     "epochs_easy": "易しい段のエポック数", "epochs_all": "全体の段のエポック数", "seed": "乱数の種"
#   },
#   "戻り値": {"result": "学習前後の KL・漏洩検査・対局の集計・理由の内訳・ゲート判定を含む辞書", "champion": "ゲートを通ったら g1、通らなければ g0"},
#   "副作用": ["workdir に対局の記録、shard、チェックポイント、bundle を書く"],
#   "エラー": {"ValueError": "局数が偶数でない", "RuntimeError": "対局が失敗した"}
# }
def run_cycle(
    workdir: Path,
    kadoka_engine: str,
    selfplay_games: int,
    match_games: int,
    max_plies: int,
    width: int,
    depth: int,
    epochs_easy: int,
    epochs_all: int,
    seed: int,
    sample_plies: int = DEFAULT_SAMPLE_PLIES,
    reuse_selfplay: bool = False,
    champion: Optional[StudentNet] = None,
    temperature: float = DEFAULT_TEMPERATURE,
    leakage_samples: int = 0,
) -> Tuple[Dict[str, Any], StudentNet]:
    if selfplay_games % 2 or match_games % 2:
        raise ValueError("局数は偶数にしてください")
    workdir = Path(workdir)
    schema = yuna_schema()
    config = DistillConfig(n_in=N_IN, policy_dim=POLICY_DIM, width=width, depth=depth, seed=seed)

    if champion is None:
        torch.manual_seed(seed)
        g0 = StudentNet(N_IN, POLICY_DIM, width, depth)
    else:
        g0 = champion
    g0_bundle = workdir / "g0" / "model.bundle"
    save_bundle(g0_bundle, g0, N_IN, POLICY_DIM, width, depth)

    selfplay_dir = workdir / "selfplay"
    if reuse_selfplay and (selfplay_dir / "games.jsonl").exists():
        selfplay = {"games_path": selfplay_dir / "games.jsonl", "summary": json.loads((selfplay_dir / "summary.json").read_text(encoding="utf-8"))}
    else:
        selfplay = run_match(
            match_config(NAME_G0, g0_bundle, NAME_G0, g0_bundle, selfplay_games, max_plies, seed, temperature),
            selfplay_dir,
            "自己対局 g0",
        )
    games = read_games(selfplay["games_path"])
    experts = [KadokaSearchExpert(kadoka_engine, 1), KadokaSearchExpert(kadoka_engine, 3)]
    try:
        samples = samples_from_games(games, OWN_LEAGUE_ID, experts, max_plies=sample_plies)
    finally:
        for e in experts:
            e.close()

    shard_before, _ = write_student_shard(samples, schema, workdir / "shards_before" / "own.npz", source="yuna_league")
    kl_before = evaluate_kl(g0, [shard_before])

    report = run_yuna_training(
        samples,
        OWN_LEAGUE_ID,
        workdir / "train",
        config,
        epochs_easy=epochs_easy,
        epochs_all=epochs_all,
        requested_device="auto",
        schema=schema,
        leakage_samples=leakage_samples if leakage_samples > 0 else len(samples),
    )
    g1: StudentNet = report["model"]
    g1_bundle = workdir / "g1" / "model.bundle"
    save_bundle(g1_bundle, g1, N_IN, POLICY_DIM, width, depth)

    match = run_match(
        match_config(NAME_G1, g1_bundle, NAME_G0, g0_bundle, match_games, max_plies, seed + 1, temperature),
        workdir / "gate",
        "判定 g1 対 g0",
    )
    leakage: List[LeakageResult] = [LeakageResult(r["check"], r["passed"], r["detail"]) for r in report["leakage"]]
    units = float(parameter_count(g1))
    gate, counts = gate_from_match(
        match["games_path"],
        yuna_is_a=True,
        deploy_units=units,
        baseline_units=float(parameter_count(g0)),
        leakage=leakage,
        engine_names=[NAME_G1, NAME_G0],
        own_names=[NAME_G1, NAME_G0],
    )
    summary = match["summary"]
    result = {
        "own_rows": report["own_rows"],
        "excluded_foreign_rows": report["excluded_foreign_rows"],
        "easy_rows": report["easy_rows"],
        "over_capacity_rows": report["over_capacity_rows"],
        "device": report["device"],
        "policy_kl_before": kl_before,
        "policy_kl_after": report["policy_kl_own"],
        "history": report["history"],
        "leakage": report["leakage"],
        "selfplay": {"games": len(games), "summary": selfplay["summary"]},
        "gate_match": {"games": summary["games"], "W_L_D": [counts["wins"], counts["losses"], counts["draws"]], "score": summary["score"], "wilson_lower": summary["wilson_lower"], "wilson_upper": summary["wilson_upper"]},
        "gate": {"passed": gate.passed, "win_rate": gate.win_rate, "lower_bound": gate.lower_bound, "leakage_passed": gate.leakage_passed},
        "deploy_units": units,
        "promoted": bool(gate.passed),
        "temperature": temperature,
        "max_plies": max_plies,
        "selfplay_reasons": dict(Counter(str(r.get("reason")) for r in games)),
        "gate_reasons": dict(Counter(str(r.get("reason")) for r in read_games(match["games_path"]))),
    }
    champion_out = g1 if gate.passed else g0
    result["champion_bundle"] = str(workdir / "champion.bundle")
    save_bundle(workdir / "champion.bundle", champion_out, N_IN, POLICY_DIM, width, depth)
    (workdir / "cycle_result.json").write_text(json.dumps(result, ensure_ascii=False, indent=2, default=str), encoding="utf-8")
    return result, champion_out


# {
#   "責務": {"run_league": "自分のリーグで、自己対局・学習・対局・ゲートを複数サイクル繰り返す"},
#   "処理": [
#     "サイクルごとに、現在のチャンピオンを g0 として run_cycle を呼ぶ",
#     "ゲートを通った候補だけをチャンピオンへ昇格し、通らなければ前のチャンピオンを保つ",
#     "各サイクルの局数・勝敗・手数上限の到達数を league_result.json に集める"
#   ],
#   "引数": {"workdir": "作業場所", "cycles": "サイクル数", "kadoka_engine": "kadoka_usi_engine のパス", "...": "run_cycle と同じ"},
#   "戻り値": {"results": "サイクルごとの結果の辞書の列"},
#   "副作用": ["workdir/cycle{k} に各サイクルの出力を書く", "workdir/league_result.json を書く"],
#   "補足": "学習は毎サイクル新しいモデルから行う（前サイクルの重みは引き継がない。Issue #316）"
# }
def run_league(
    workdir: Path,
    cycles: int,
    kadoka_engine: str,
    selfplay_games: int,
    match_games: int,
    max_plies: int,
    width: int,
    depth: int,
    epochs_easy: int,
    epochs_all: int,
    seed: int,
    sample_plies: int = DEFAULT_SAMPLE_PLIES,
    temperature: float = DEFAULT_TEMPERATURE,
    leakage_samples: int = 0,
) -> List[Dict[str, Any]]:
    workdir = Path(workdir)
    champion: Optional[StudentNet] = None
    results: List[Dict[str, Any]] = []
    for k in range(cycles):
        result, champion = run_cycle(
            workdir / f"cycle{k}",
            kadoka_engine,
            selfplay_games,
            match_games,
            max_plies,
            width,
            depth,
            epochs_easy,
            epochs_all,
            seed + 100 * k,
            sample_plies=sample_plies,
            champion=champion,
            temperature=temperature,
            leakage_samples=leakage_samples,
        )
        result["cycle"] = k
        kadoka = run_kadoka_match(
            workdir / f"cycle{k}" / "champion.bundle",
            kadoka_engine,
            workdir / f"cycle{k}" / "kadoka_match",
            games=KADOKA_MATCH_GAMES,
            max_plies=max_plies,
            seed=seed + 100 * k + 7,
            temperature=temperature,
            deploy_units=float(parameter_count(champion)),
            baseline_units=float(parameter_count(champion)),
        )
        result["kadoka_match"] = kadoka
        results.append(result)
        (workdir / "league_result.json").write_text(json.dumps(results, ensure_ascii=False, indent=2, default=str), encoding="utf-8")
    return results


# {
#   "責務": {"main": "引数を受けて 1 サイクルを実行し、結果を表示する"},
#   "処理": ["引数を読み、run_cycle を呼び、結果を JSON で表示する"],
#   "引数": {"argv": "コマンドライン引数"},
#   "戻り値": {"code": "終了コード"}
# }
def main(argv: List[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="ユナの 1 サイクル")
    parser.add_argument("--workdir", required=True)
    parser.add_argument("--kadoka-engine", required=True)
    parser.add_argument("--selfplay-games", type=int, default=16)
    parser.add_argument("--match-games", type=int, default=20)
    parser.add_argument("--max-plies", type=int, default=DEFAULT_MAX_PLIES, help="手数上限（仮の値 #316）")
    parser.add_argument("--cycles", type=int, default=1, help="自分のリーグで繰り返すサイクル数")
    parser.add_argument("--temperature", type=float, default=DEFAULT_TEMPERATURE, help="温度付き選択の温度（仮の値 #316）")
    parser.add_argument("--leakage-samples", type=int, default=0, help="漏洩検査の行数。0 なら自分の全行（Issue #316）")
    parser.add_argument("--width", type=int, default=8)
    parser.add_argument("--depth", type=int, default=1)
    parser.add_argument("--epochs-easy", type=int, default=2)
    parser.add_argument("--epochs-all", type=int, default=4)
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--sample-plies", type=int, default=DEFAULT_SAMPLE_PLIES)
    parser.add_argument("--reuse-selfplay", action="store_true", help="既存の自己対局の棋譜を使う")
    args = parser.parse_args(argv)
    result = run_league(
        Path(args.workdir),
        args.cycles,
        args.kadoka_engine,
        args.selfplay_games,
        args.match_games,
        args.max_plies,
        args.width,
        args.depth,
        args.epochs_easy,
        args.epochs_all,
        args.seed,
        sample_plies=args.sample_plies,
        temperature=args.temperature,
        leakage_samples=args.leakage_samples,
    )
    print(json.dumps(result, ensure_ascii=False, indent=2, default=str))
    return 0


if __name__ == "__main__":
    sys.exit(main())
