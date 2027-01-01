"""泉のクリスタルスライムの学習データ混合（dataset mixture manifest、#397）。

強い品質・局面の広さ・戦術の広さ・希少な局面の 4 種の母集団を、混合比どおりに決まった種で抜き出し、
混合の記録（manifest）を残す。混合の件数が足りない場合は重複で埋めず ValueError にする。
実行: PYTHONPATH=tools python3 -m crystal_slime.mixture --pool strong_quality=A.jsonl --out-data M.jsonl --out-manifest M.json
"""

from __future__ import annotations

import argparse
import json
import math
from pathlib import Path
from typing import Any, Dict, List, Mapping, Optional, Sequence, Tuple

import numpy as np

from .train import dataset_digest, load_samples, validate_sample

MIXTURE_SCHEMA = "crystal_dataset_mixture_v1"
# 混合の種類。順番は件数の割り当てと並べ替えの正本（変えると系譜が変わる）。
MIXTURE_KINDS: Tuple[str, ...] = ("strong_quality", "state_coverage", "tactical_coverage", "rare_state")
# 既定の混合比（仮の値、#397）。実測とリーグの結果で調整する（自動調整は未実装、#397）。
DEFAULT_RATIOS: Dict[str, float] = {
    "strong_quality": 0.5,
    "state_coverage": 0.2,
    "tactical_coverage": 0.2,
    "rare_state": 0.1,
}


# {
#   "責務": {"validate_ratios": "混合比が全ての種類を持ち、非負で合計 1 かを確かめる"},
#   "処理": [
#     "種類の集合が MIXTURE_KINDS と一致するか確かめる",
#     "各比が 0 以上か確かめる",
#     "合計が 1（誤差 1e-9 以内）か確かめる"
#   ],
#   "引数": {"ratios": "種類から混合比への辞書"},
#   "戻り値": {"ratios": "正規化せずに検査を通った混合比の辞書（float）"}
# }
def validate_ratios(ratios: Mapping[str, float]) -> Dict[str, float]:
    if set(ratios) != set(MIXTURE_KINDS):
        raise ValueError(f"混合比は全ての種類を持つ必要があります: {sorted(MIXTURE_KINDS)}")
    if any(float(v) < 0 for v in ratios.values()):
        raise ValueError("混合比は 0 以上にします")
    if abs(sum(float(v) for v in ratios.values()) - 1.0) > 1e-9:
        raise ValueError("混合比の合計は 1 にします")
    return {k: float(ratios[k]) for k in MIXTURE_KINDS}


# {
#   "責務": {"allocate_counts": "総件数を混合比に従って種類ごとの件数に割り振る（最大剰余法）"},
#   "処理": [
#     "各種類の比 × 総件数の床を取る",
#     "足りない件数を小数部の大きい順（同じ時は MIXTURE_KINDS の順）に 1 件ずつ足す"
#   ],
#   "引数": {"ratios": "検査済みの混合比", "total": "総件数（1 以上）"},
#   "戻り値": {"counts": "種類から件数への辞書（合計は total）"}
# }
def allocate_counts(ratios: Mapping[str, float], total: int) -> Dict[str, int]:
    raw = {k: total * ratios[k] for k in MIXTURE_KINDS}
    counts = {k: int(math.floor(raw[k])) for k in MIXTURE_KINDS}
    remain = total - sum(counts.values())
    order = sorted(MIXTURE_KINDS, key=lambda k: (-(raw[k] - counts[k]), MIXTURE_KINDS.index(k)))
    for kind in order[:remain]:
        counts[kind] += 1
    return counts


# {
#   "責務": {"build_mixture": "種類ごとの母集団から混合比どおりに抜き出し、並べ替えて manifest を作る"},
#   "処理": [
#     "混合比と総件数を検査し、母集団の各件を validate_sample で検査する",
#     "種類ごとに件数を割り振り、母集団が足りなければ ValueError にする（重複で埋めない）",
#     "種類ごとに種に従って重複なしで抜き出し、全体を種に従って並べ替える",
#     "母集団の SHA-256・件数・出典の内訳・混合全体の SHA-256 を manifest にする"
#   ],
#   "引数": {
#     "pools": "種類から母集団（学習データの辞書の列）への辞書",
#     "ratios": "混合比（DEFAULT_RATIOS など）",
#     "total": "総件数（1 以上）",
#     "seed": "乱数の種"
#   },
#   "戻り値": {"samples": "混合後の学習データの列", "manifest": "混合の記録の辞書"}
# }
def build_mixture(
    pools: Mapping[str, Sequence[Dict[str, Any]]],
    ratios: Mapping[str, float],
    total: int,
    seed: int,
) -> Tuple[List[Dict[str, Any]], Dict[str, Any]]:
    if total <= 0:
        raise ValueError("混合の総件数は 1 以上にします")
    unknown = set(pools) - set(MIXTURE_KINDS)
    if unknown:
        raise ValueError(f"未知の種類です: {sorted(unknown)}")
    checked = validate_ratios(ratios)
    counts = allocate_counts(checked, total)
    rng = np.random.default_rng(seed)
    picked: List[Dict[str, Any]] = []
    kinds: Dict[str, Dict[str, Any]] = {}
    for kind in MIXTURE_KINDS:
        pool = list(pools.get(kind, []))
        for sample in pool:
            validate_sample(sample)
        need = counts[kind]
        if need > len(pool):
            raise ValueError(f"{kind} の件数が足りません: 必要 {need}、実際 {len(pool)}")
        idx = rng.choice(len(pool), size=need, replace=False) if need > 0 else []
        picked.extend(pool[int(i)] for i in idx)
        kinds[kind] = {
            "ratio": checked[kind],
            "count": need,
            "pool_size": len(pool),
            "pool_sha256": dataset_digest(pool) if pool else None,
        }
    order = rng.permutation(len(picked))
    mixed = [picked[int(i)] for i in order]
    provenance: Dict[str, int] = {}
    for sample in mixed:
        provenance[sample["provenance"]] = provenance.get(sample["provenance"], 0) + 1
    manifest: Dict[str, Any] = {
        "schema": MIXTURE_SCHEMA,
        "seed": seed,
        "total": total,
        "kinds": kinds,
        "provenance_counts": provenance,
        "mixture_sha256": dataset_digest(mixed),
    }
    return mixed, manifest


# {
#   "責務": {"verify_mixture": "学習データが混合の記録と一致するかを確かめる"},
#   "処理": [
#     "スキーマが MIXTURE_SCHEMA か確かめる",
#     "件数が total と一致し、種類ごとの件数の合計とも一致するか確かめる",
#     "学習データの SHA-256 が mixture_sha256 と一致するか確かめる"
#   ],
#   "引数": {"manifest": "混合の記録の辞書", "samples": "学習データの辞書の列"},
#   "戻り値": {"ok": "一致したら True（不一致なら ValueError）"}
# }
def verify_mixture(manifest: Mapping[str, Any], samples: Sequence[Dict[str, Any]]) -> bool:
    if manifest.get("schema") != MIXTURE_SCHEMA:
        raise ValueError(f"混合の版が一致しません: {manifest.get('schema')!r}")
    if len(samples) != manifest.get("total"):
        raise ValueError("学習データの件数が混合の記録と一致しません")
    if sum(info["count"] for info in manifest["kinds"].values()) != len(samples):
        raise ValueError("種類ごとの件数の合計が学習データの件数と一致しません")
    if dataset_digest(samples) != manifest.get("mixture_sha256"):
        raise ValueError("学習データの SHA-256 が混合の記録と一致しません")
    return True


# {
#   "責務": {"write_mixture": "学習データ（JSON Lines）と混合の記録（JSON）を書き出す"},
#   "処理": ["学習データを 1 件 1 行の JSON Lines で書く", "manifest を整形して JSON で書く"],
#   "引数": {"samples": "混合後の学習データ", "manifest": "混合の記録", "data_path": "学習データの保存先", "manifest_path": "記録の保存先"},
#   "戻り値": {"manifest": "書き出した混合の記録"}
# }
def write_mixture(
    samples: Sequence[Dict[str, Any]],
    manifest: Dict[str, Any],
    data_path: Path,
    manifest_path: Path,
) -> Dict[str, Any]:
    Path(data_path).parent.mkdir(parents=True, exist_ok=True)
    with Path(data_path).open("w", encoding="utf-8") as f:
        for sample in samples:
            f.write(json.dumps(sample, ensure_ascii=False, sort_keys=True) + "\n")
    Path(manifest_path).write_text(json.dumps(manifest, ensure_ascii=False, indent=2, sort_keys=True), encoding="utf-8")
    return manifest


# {
#   "責務": {"main": "コマンドラインから種類ごとの母集団を混合して書き出す"},
#   "処理": ["--pool KIND=PATH を読み、母集団を読み込む", "build_mixture で混合し、write_mixture で書き出す"],
#   "引数": {"argv": "コマンドライン引数（省略時は実際の引数）"},
#   "戻り値": {"code": "終了コード（成功なら 0）"}
# }
def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="泉のクリスタルスライムの学習データ混合")
    parser.add_argument("--pool", action="append", default=[], metavar="KIND=PATH", help="種類ごとの母集団（JSON Lines）")
    parser.add_argument("--total", type=int, required=True)
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--out-data", required=True, type=Path)
    parser.add_argument("--out-manifest", required=True, type=Path)
    args = parser.parse_args(argv)
    pools: Dict[str, List[Dict[str, Any]]] = {}
    for item in args.pool:
        kind, _, path = item.partition("=")
        if not path:
            raise SystemExit(f"--pool は KIND=PATH の形にします: {item!r}")
        pools[kind] = load_samples(Path(path))
    samples, manifest = build_mixture(pools, DEFAULT_RATIOS, args.total, args.seed)
    write_mixture(samples, manifest, args.out_data, args.out_manifest)
    print(json.dumps({"mixture_sha256": manifest["mixture_sha256"], "total": manifest["total"]}, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
