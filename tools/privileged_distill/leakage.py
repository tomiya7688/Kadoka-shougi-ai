"""Leakage CI: 生徒パイプラインへの特権漏洩を検査する（Issue #316）。

検査は、特権項目・metadata・キャッシュを差し替えても生徒の出力が変わらないことを確かめます。
変わるなら、その経路から特権情報が生徒へ流れています。
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Any, Callable, Dict, List, Mapping, Optional, Sequence

import numpy as np

from .firewall import DeployInput, FirewallViolation, Schema, StudentFn, StudentOutput, Visibility, run_student, split_sample

# 生徒パイプライン: 観測値の辞書（全項目）を受け、生徒の出力を返す
Pipeline = Callable[[Mapping[str, Any]], StudentOutput]

# 出所などの metadata を運ぶ鍵。生徒の入力には決して入らない
METADATA_KEY = "metadata"


# {
#   "責務": {"LeakageResult": "1 つの漏洩検査の結果"},
#   "処理": ["検査名・合否・根拠を保持する"],
#   "引数": {},
#   "戻り値": {},
#   "フィールド": {"check": "検査名", "passed": "合格なら true", "detail": "根拠の説明"}
# }
@dataclass(frozen=True)
class LeakageResult:
    check: str
    passed: bool
    detail: str


# {
#   "責務": {"make_pipeline": "schema の境界を通して生徒関数を呼ぶパイプラインを作る"},
#   "処理": ["観測値を生徒側と特権側に分け、生徒側だけで DeployInput を作る", "生徒関数を呼ぶ"],
#   "引数": {"schema": "schema", "student": "生徒関数"},
#   "戻り値": {"pipeline": "観測値の辞書を受ける関数"}
# }
def make_pipeline(schema: Schema, student: StudentFn) -> Pipeline:
    # {
    #   "責務": {"pipeline": "観測値から生徒の出力を作る（特権は DeployInput へ入らない）"},
    #   "処理": ["メタデータ鍵を除き、生徒側の項目だけで DeployInput を作って生徒を呼ぶ"],
    #   "引数": {"raw": "観測値の辞書"},
    #   "戻り値": {"output": "StudentOutput"}
    # }
    def pipeline(raw: Mapping[str, Any]) -> StudentOutput:
        observed = {k: v for k, v in raw.items() if k != METADATA_KEY}
        deploy, _ = split_sample(schema, observed)
        return run_student(student, DeployInput.from_mapping(schema, deploy))

    return pipeline


# {
#   "責務": {"randomize_values": "指定した項目を同じ形の乱数で差し替えた観測値を作る"},
#   "処理": ["各項目の形を保って標準正規分布の乱数に置換する", "元の辞書は変えない"],
#   "引数": {"raw": "観測値の辞書", "names": "差し替える項目名", "rng": "乱数生成器"},
#   "戻り値": {"changed": "差し替え後の辞書"}
# }
def randomize_values(raw: Mapping[str, Any], names: Sequence[str], rng: np.random.Generator) -> Dict[str, Any]:
    changed = dict(raw)
    for name in names:
        if name in changed:
            shape = np.shape(changed[name])
            changed[name] = rng.standard_normal(size=shape).astype(np.float32) if shape else np.float32(rng.standard_normal())
    return changed


# {
#   "責務": {"invariance_check": "差し替え前後で生徒の出力が変わらないかを検査する"},
#   "処理": ["元の観測値と差し替え後の観測値で方策・価値・不確実性を比べる", "全て一致なら合格"],
#   "引数": {"check": "検査名", "pipeline": "パイプライン", "samples": "観測値の列", "names": "差し替える項目", "rng": "乱数生成器", "tol": "許容誤差"},
#   "戻り値": {"result": "LeakageResult"}
# }
def invariance_check(check: str, pipeline: Pipeline, samples: Sequence[Mapping[str, Any]], names: Sequence[str], rng: np.random.Generator, tol: float = 1e-6) -> LeakageResult:
    if not names:
        return LeakageResult(check, True, "検査対象の項目が無い（静的に漏洩経路が無い）")
    worst = 0.0
    for raw in samples:
        base = pipeline(raw)
        other = pipeline(randomize_values(raw, names, rng))
        worst = max(
            worst,
            float(np.abs(base.policy - other.policy).max()),
            abs(base.value - other.value),
            abs(base.uncertainty - other.uncertainty),
        )
    passed = worst <= tol
    return LeakageResult(check, passed, f"差し替えによる最大の出力差 {worst:.3g}（許容 {tol}）")


# {
#   "責務": {"check_static_visibility": "生徒 schema に非 DEPLOY の項目や局後項目が無いか静的に検査する"},
#   "処理": [
#     "DEPLOY_VISIBLE 以外の項目を生徒入力の候補に入れていないかを確かめる",
#     "POST_GAME_ONLY を生徒の入力に入れていないかを確かめる（局後項目の混入）"
#   ],
#   "引数": {"schema": "schema", "student_inputs": "生徒が入力として使う項目名"},
#   "戻り値": {"results": "LeakageResult の列"}
# }
def check_static_visibility(schema: Schema, student_inputs: Sequence[str]) -> List[LeakageResult]:
    results: List[LeakageResult] = []
    bad = []
    post = []
    for name in student_inputs:
        try:
            visibility = schema.visibility_of(name)
        except FirewallViolation:
            bad.append(name)
            continue
        if visibility is not Visibility.DEPLOY_VISIBLE:
            bad.append(name)
        if visibility is Visibility.POST_GAME_ONLY:
            post.append(name)
    results.append(LeakageResult("visibility_scan", not bad, f"非生徒項目の入力: {bad}" if bad else "生徒入力は全て DEPLOY_VISIBLE"))
    results.append(LeakageResult("post_game_contamination", not post, f"局後項目の混入: {post}" if post else "局後項目の混入なし"))
    return results


# {
#   "責務": {"run_leakage_ci": "全ての漏洩検査を実行し、結果の列を返す（future・hidden・teacher・opponent・metadata・局後・キャッシュ）"},
#   "処理": [
#     "生徒関数から境界付きパイプラインを作る",
#     "項目を可視性と名前の規則で分類する",
#     "項目ごとに差し替えて出力の不変性を検査する",
#     "metadata（出所・教師 ID）を差し替えても不変かを検査する",
#     "キャッシュに特権由来の値が入っても結果が変わらないかを検査する"
#   ],
#   "引数": {"student": "生徒関数", "schema": "schema", "samples": "観測値の列（特権を含む完全な辞書）", "metadata_samples": "metadata の列", "seed": "乱数の種"},
#   "戻り値": {"results": "LeakageResult の列"},
#   "エラー": {"ValueError": "サンプルが空"}
# }
def run_leakage_ci(
    student: StudentFn,
    schema: Schema,
    samples: Sequence[Mapping[str, Any]],
    metadata_samples: Optional[Sequence[Mapping[str, Any]]] = None,
    seed: int = 0,
) -> List[LeakageResult]:
    if not samples:
        raise ValueError("検査するサンプルがありません")
    pipeline = make_pipeline(schema, student)
    rng = np.random.default_rng(seed)
    privileged = list(schema.privileged_names())
    by_vis: Dict[Visibility, List[str]] = {v: [] for v in Visibility}
    for spec in schema.features:
        by_vis[spec.visibility].append(spec.name)
    results: List[LeakageResult] = []
    results.append(invariance_check("hidden_information_leakage", pipeline, samples, by_vis[Visibility.TRAIN_PRIVILEGED], rng))
    results.append(
        invariance_check("opponent_private_leakage", pipeline, samples, [n for n in privileged if n.startswith("opponent_")], rng)
    )
    results.append(invariance_check("teacher_only_leakage", pipeline, samples, by_vis[Visibility.TEACHER_INTERNAL], rng))
    results.append(invariance_check("future_result_leakage", pipeline, samples, [n for n in by_vis[Visibility.POST_GAME_ONLY] if n.startswith("result")] or by_vis[Visibility.POST_GAME_ONLY], rng))
    results.append(invariance_check("teacher_target_leakage", pipeline, samples, by_vis[Visibility.TARGET_ONLY], rng))
    results.extend(check_static_visibility(schema, list(schema.deploy_names())))
    if metadata_samples is not None:
        results.append(metadata_swap_check(pipeline, samples, metadata_samples))
    results.append(_cache_contamination(pipeline, memoized(schema, student), samples, list(privileged), rng))
    return results


# {
#   "責務": {"metadata_swap_check": "各サンプルの出所 metadata を別サンプルのものに入れ替えても生徒の出力が変わらないかを検査する"},
#   "処理": ["i 番目の観測値に (i+1) 番目の metadata を入れて出力を比べる", "全て一致なら合格"],
#   "引数": {"pipeline": "生徒パイプライン", "samples": "観測値の列", "metadata_samples": "metadata の列（samples と同じ長さ）"},
#   "戻り値": {"result": "LeakageResult"},
#   "エラー": {"ValueError": "件数が一致しない、または 2 件未満"}
# }
def metadata_swap_check(pipeline: Pipeline, samples: Sequence[Mapping[str, Any]], metadata_samples: Sequence[Mapping[str, Any]]) -> LeakageResult:
    n = len(samples)
    if n != len(metadata_samples) or n < 2:
        raise ValueError("観測値と metadata は同じ件数で 2 件以上必要です")
    worst = 0.0
    for i, raw in enumerate(samples):
        base = pipeline({**raw, METADATA_KEY: dict(metadata_samples[i])})
        other = pipeline({**raw, METADATA_KEY: dict(metadata_samples[(i + 1) % n])})
        worst = max(worst, float(np.abs(base.policy - other.policy).max()), abs(base.value - other.value))
    return LeakageResult("source_metadata_shortcut", worst <= 1e-6, f"metadata 入れ替えによる最大の出力差 {worst:.3g}")


# {
#   "責務": {"memoized": "生徒出力を deploy 入力だけを鍵にしてキャッシュするパイプラインを作る"},
#   "処理": ["鍵は DeployInput のベクトルの bytes だけにする", "同じ鍵なら保存した出力を返す"],
#   "引数": {"schema": "schema", "student": "生徒関数"},
#   "戻り値": {"pipeline": "キャッシュ付きのパイプライン"}
# }
def memoized(schema: Schema, student: StudentFn) -> Pipeline:
    store: Dict[bytes, StudentOutput] = {}

    # {
    #   "責務": {"pipeline": "観測値から生徒の出力を作る（キャッシュは生徒側の入力だけを鍵にする）"},
    #   "処理": ["生徒側の項目で DeployInput を作り、保存済みならその出力を返す"],
    #   "引数": {"raw": "観測値の辞書"},
    #   "戻り値": {"output": "StudentOutput"}
    # }
    def pipeline(raw: Mapping[str, Any]) -> StudentOutput:
        deploy, _ = split_sample(schema, raw)
        deploy_input = DeployInput.from_mapping(schema, deploy)
        key = deploy_input.vector.tobytes()
        if key not in store:
            store[key] = run_student(student, deploy_input)
        return store[key]

    return pipeline


# {
#   "責務": {"_cache_contamination": "キャッシュ付きと無しの出力が一致するかを、特権だけ違うサンプルで検査する"},
#   "処理": ["同じ deploy で特権だけ差し替えた観測値を、キャッシュ付きと無しで比べる"],
#   "引数": {"pipeline": "無しのパイプライン", "cached": "キャッシュ付きパイプライン", "samples": "観測値の列", "names": "差し替える特権項目", "rng": "乱数生成器"},
#   "戻り値": {"result": "LeakageResult"}
# }
def _cache_contamination(pipeline: Pipeline, cached: Pipeline, samples: Sequence[Mapping[str, Any]], names: Sequence[str], rng: np.random.Generator) -> LeakageResult:
    worst = 0.0
    for raw in samples:
        variant = randomize_values(raw, names, rng)
        for candidate in (raw, variant):
            base = pipeline(candidate)
            got = cached(candidate)
            worst = max(worst, float(np.abs(base.policy - got.policy).max()), abs(base.value - got.value))
    return LeakageResult("cache_contamination", worst <= 1e-6, f"キャッシュ付きと無しの最大差 {worst:.3g}")


# {
#   "責務": {"all_passed": "検査結果が全て合格かを返す"},
#   "処理": ["passed を全て確かめる"],
#   "引数": {"results": "LeakageResult の列"},
#   "戻り値": {"passed": "全て合格なら true"}
# }
def all_passed(results: Sequence[LeakageResult]) -> bool:
    return len(results) > 0 and all(r.passed for r in results)


__all__ = [
    "LeakageResult",
    "Pipeline",
    "METADATA_KEY",
    "make_pipeline",
    "randomize_values",
    "invariance_check",
    "metadata_swap_check",
    "check_static_visibility",
    "run_leakage_ci",
    "all_passed",
]
