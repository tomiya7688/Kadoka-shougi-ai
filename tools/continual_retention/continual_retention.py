#!/usr/bin/env python3
"""継続学習の保持評価 v1（標準ライブラリのみ）。

世代ごとの対局結果から、古い戦略の忘却量（forgetting）を測り、保持の合否を判定する。
候補手法の比較表と、保持の結果から replay の混入率を調整する規則を含む。
学習そのもの（蒸留・正則化・アダプタの訓練）は含まない。それらは未実装（依存: 世代 checkpoint の保存・読込）。

使い方:
  from continual_retention import retention_report, passes_retention_gate
  report = retention_report(history)
  ok, reasons = passes_retention_gate(report, max_forgetting=0.05, min_current_score=0.5)

1世代の記録: {"generation": 整数, "measures": [測定, ...]}
1件の測定: {"kind": "current" | "old_generation" | "rare_style" | "specialist",
           "name": 文字列, "wins": 整数, "draws": 整数, "losses": 整数}
不正な入力は ValueError を送出する。
"""

# {
#   "責務": "継続学習の保持評価の定数（測定の種類・候補手法の状態）を定める（モジュール全体）",
#   "処理": ["測定の種類を列挙する", "候補手法と実装状態の対応を定める"],
#   "引数": "なし",
#   "戻り値": "なし（定数として import して使う）",
#   "補足": ["未実装の候補は、依存先を状態に明記する", "既存ファイルは変更しない"]
# }
from __future__ import annotations

import math
from typing import Any, Dict, List, Optional, Sequence, Tuple

MEASURE_KINDS = ("current", "old_generation", "rare_style", "specialist")

CANDIDATE_STATUS = {
    "replay": (
        "評価と混入率の調整規則は実装済み。学習データへの実混入は未実装"
        "（依存: 学習データの供給経路 DATASET_REGISTRY_V1）"
    ),
    "balanced_replay": (
        "塊ごとの等配分は実装済み。学習データへの実混入は未実装" "（依存: 学習データの供給経路 DATASET_REGISTRY_V1）"
    ),
    "distillation": "損失の純粋関数（KL）は実装済み。学習器への組み込みは未実装（依存: 前世代の方策を保存・読込する世代 checkpoint CHECKPOINT_MANAGER_V1）",
    "regularization": "罰則の純粋関数は実装済み。重要度の推定と学習器への組み込みは未実装（依存: 学習器の損失関数とパラメータ構造 TRAINER_V1）",
    "parameter_isolation": "未実装（依存: 学習器のパラメータ構造 TRAINER_V1）",
    "hall_of_fame_rehearsal": "未実装（依存: Hall of Fame の難所局面の保存と再評価。現時点で実装は無い）",
}


# {
#   "責務": "整数の入力を検査する（bool は整数として扱わない）",
#   "処理": ["bool でなく int であることを確認する", "下限未満なら例外にする"],
#   "引数": {"value": "検査する値", "name": "エラー文に出す引数名", "minimum": "許す最小値"},
#   "戻り値": "なし（不正なら例外）",
#   "エラー": "整数でない、または最小値未満なら ValueError"
# }
def _require_int(value: Any, name: str, minimum: int) -> None:
    if isinstance(value, bool) or not isinstance(value, int):
        raise ValueError(f"{name} は整数である必要があります: {value!r}")
    if value < minimum:
        raise ValueError(f"{name} は {minimum} 以上である必要があります: {value}")


# {
#   "責務": "0 以上 1 以下の実数を検査する",
#   "処理": ["数値（bool を除く）であることを確認する", "範囲外なら例外にする"],
#   "引数": {"value": "検査する値", "name": "エラー文に出す引数名"},
#   "戻り値": "なし（不正なら例外）",
#   "エラー": "数値でない、または範囲外なら ValueError"
# }
def _require_unit_float(value: Any, name: str) -> None:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ValueError(f"{name} は数値である必要があります: {value!r}")
    if not 0.0 <= float(value) <= 1.0:
        raise ValueError(f"{name} は 0 以上 1 以下である必要があります: {value}")


# {
#   "責務": "1 件の測定を検査し、(種類, 名前) と得点率に変換する",
#   "処理": [
#     "dict であることと kind の値を確認する",
#     "name が空でない文字列であることを確認する",
#     "wins・draws・losses が 0 以上の整数であることを確認する",
#     "対局数が 1 以上であることを確認する",
#     "得点率（勝ち + 引き分けの半分）÷ 対局数を計算する"
#   ],
#   "引数": {"measure": "測定 1 件", "generation": "世代番号（エラー文に使う）"},
#   "戻り値": "((種類, 名前), 得点率) のタプル",
#   "エラー": "形式が不正な場合 ValueError"
# }
def _normalize_measure(measure: Any, generation: int) -> Tuple[Tuple[str, str], float]:
    if not isinstance(measure, dict):
        raise ValueError(f"世代 {generation} の測定は dict である必要があります: {type(measure).__name__}")
    kind = measure.get("kind")
    if kind not in MEASURE_KINDS:
        raise ValueError(f"kind は {MEASURE_KINDS} のいずれかです: {kind!r}")
    name = measure.get("name")
    if not isinstance(name, str) or name == "":
        raise ValueError(f"name は空でない文字列である必要があります: {name!r}")
    for key in ("wins", "draws", "losses"):
        _require_int(measure.get(key), f"{key}（{kind}:{name}）", 0)
    total = measure["wins"] + measure["draws"] + measure["losses"]
    if total < 1:
        raise ValueError(f"対局数は 1 以上である必要があります（{kind}:{name}）")
    score = (measure["wins"] + 0.5 * measure["draws"]) / total
    return (kind, name), score


# {
#   "責務": "履歴全体を検査し、世代ごとの (種類, 名前) → 得点率の表に変換する",
#   "処理": [
#     "履歴が空でない list であることを確認する",
#     "世代番号が整数で、昇順に並んでいることを確認する",
#     "同じ世代内で (種類, 名前) が重複しないことを確認する",
#     "各測定を _normalize_measure で変換する"
#   ],
#   "引数": {"history": "世代記録の list（世代番号の昇順）"},
#   "戻り値": "[(世代番号, {(種類, 名前): 得点率}), ...] の list",
#   "エラー": "形式が不正な場合 ValueError"
# }
def _normalize_history(history: Any) -> List[Tuple[int, Dict[Tuple[str, str], float]]]:
    if not isinstance(history, list) or not history:
        raise ValueError("history は 1 世代以上の list である必要があります")
    normalized: List[Tuple[int, Dict[Tuple[str, str], float]]] = []
    previous = None
    for entry in history:
        if not isinstance(entry, dict):
            raise ValueError(f"世代記録は dict である必要があります: {type(entry).__name__}")
        generation = entry.get("generation")
        _require_int(generation, "generation", 0)
        if previous is not None and generation <= previous:
            raise ValueError(f"generation は昇順で重複なしである必要があります: {generation}")
        previous = generation
        measures = entry.get("measures")
        if not isinstance(measures, list):
            raise ValueError(f"世代 {generation} の measures は list である必要があります")
        table: Dict[Tuple[str, str], float] = {}
        for measure in measures:
            key, score = _normalize_measure(measure, generation)
            if key in table:
                raise ValueError(f"世代 {generation} に {key} が重複しています")
            table[key] = score
        normalized.append((generation, table))
    return normalized


# {
#   "責務": "最新世代の保持を測り、忘却量と現在の強さをまとめる",
#   "処理": [
#     "履歴を検査して得点率の表にする",
#     "最新世代の各測定について、それより前の世代での最高得点を求める",
#     "忘却量 = max(0, 前の最高得点 - 最新の得点)。前の測定が無ければ None にする",
#     "種類ごとの忘却量の平均と、current の得点率の平均を出す"
#   ],
#   "引数": {"history": "世代記録の list（世代番号の昇順）"},
#   "戻り値": {
#     "generation": "最新の世代番号",
#     "items": "測定ごとの {kind, name, score, best_before, forgetting}",
#     "mean_forgetting_by_kind": "種類ごとの忘却量の平均（測定が無い種類は None）",
#     "max_forgetting": "全測定の忘却量の最大（無ければ None）",
#     "current_score": "current の得点率の平均（無ければ None）"
#   },
#   "エラー": "形式が不正な場合 ValueError",
#   "補足": ["最新世代で測られた項目だけを数える", "前の世代で一度も測られていない項目は忘却量を数えない"]
# }
def retention_report(history: Sequence[Any]) -> Dict[str, Any]:
    normalized = _normalize_history(list(history))
    latest_generation, latest = normalized[-1]
    earlier = [table for _, table in normalized[:-1]]
    items: List[Dict[str, Any]] = []
    for (kind, name), score in latest.items():
        prior = [table[(kind, name)] for table in earlier if (kind, name) in table]
        best_before = max(prior) if prior else None
        forgetting = max(0.0, best_before - score) if best_before is not None else None
        items.append(
            {
                "kind": kind,
                "name": name,
                "score": score,
                "best_before": best_before,
                "forgetting": forgetting,
            }
        )
    mean_by_kind: Dict[str, Optional[float]] = {}
    for kind in MEASURE_KINDS:
        values = [item["forgetting"] for item in items if item["kind"] == kind and item["forgetting"] is not None]
        mean_by_kind[kind] = sum(values) / len(values) if values else None
    forgetting_values = [item["forgetting"] for item in items if item["forgetting"] is not None]
    current_scores = [item["score"] for item in items if item["kind"] == "current"]
    return {
        "generation": latest_generation,
        "items": items,
        "mean_forgetting_by_kind": mean_by_kind,
        "max_forgetting": max(forgetting_values) if forgetting_values else None,
        "current_score": sum(current_scores) / len(current_scores) if current_scores else None,
    }


# {
#   "責務": "保持の報告を合否の規則に当て、不合格の理由を列挙する",
#   "処理": [
#     "上限と下限の範囲を確認する",
#     "current の得点率が無い、または下限未満なら理由を足す",
#     "忘却量が上限を超えた測定ごとに理由を足す",
#     "理由が無ければ合格とする"
#   ],
#   "引数": {
#     "report": "retention_report の戻り値",
#     "max_forgetting": "許す忘却量の上限（0 以上 1 以下）",
#     "min_current_score": "current の得点率の下限（0 以上 1 以下）"
#   },
#   "戻り値": "(合格かどうか, 不合格の理由の list) のタプル",
#   "エラー": "上限・下限が範囲外なら ValueError"
# }
def passes_retention_gate(
    report: Dict[str, Any],
    max_forgetting: float,
    min_current_score: float,
) -> Tuple[bool, List[str]]:
    _require_unit_float(max_forgetting, "max_forgetting")
    _require_unit_float(min_current_score, "min_current_score")
    reasons: List[str] = []
    current = report["current_score"]
    if current is None:
        reasons.append("current の測定がありません")
    elif current < min_current_score:
        reasons.append(f"current の得点率 {current:.3f} が下限 {min_current_score:.3f} を下回ります")
    for item in report["items"]:
        forgetting = item["forgetting"]
        if forgetting is not None and forgetting > max_forgetting:
            reasons.append(
                f"{item['kind']}:{item['name']} の忘却量 {forgetting:.3f} が上限 {max_forgetting:.3f} を超えます"
            )
    return (not reasons, reasons)


# {
#   "責務": "候補手法ごとの保持結果を、合否と忘却量で並べた比較表にする",
#   "処理": [
#     "候補ごとに retention_report と passes_retention_gate を実行する",
#     "平均忘却量（測定が無ければ None）と current の得点率を行にまとめる",
#     "合格を先に、平均忘却量の小さい順、current の強い順に並べる"
#   ],
#   "引数": {
#     "histories": "候補名 → 世代記録の list の dict",
#     "max_forgetting": "許す忘却量の上限",
#     "min_current_score": "current の得点率の下限"
#   },
#   "戻り値": "行（candidate, generation, current_score, mean_forgetting, passed, reasons）の list",
#   "エラー": "候補名が空、または履歴が不正な場合 ValueError"
# }
def compare_candidates(
    histories: Dict[str, Any],
    max_forgetting: float,
    min_current_score: float,
) -> List[Dict[str, Any]]:
    rows: List[Dict[str, Any]] = []
    for candidate, history in histories.items():
        if not isinstance(candidate, str) or candidate == "":
            raise ValueError(f"候補名は空でない文字列である必要があります: {candidate!r}")
        report = retention_report(history)
        passed, reasons = passes_retention_gate(report, max_forgetting, min_current_score)
        values = [item["forgetting"] for item in report["items"] if item["forgetting"] is not None]
        rows.append(
            {
                "candidate": candidate,
                "generation": report["generation"],
                "current_score": report["current_score"],
                "mean_forgetting": sum(values) / len(values) if values else None,
                "passed": passed,
                "reasons": reasons,
            }
        )
    rows.sort(key=_row_sort_key)
    return rows


# {
#   "責務": "比較表の行を並べ替えるための順序の鍵を作る",
#   "処理": ["合格しない行を後ろにする", "平均忘却量が無い行を最後にする", "current の強さを大きい順にする"],
#   "引数": {"row": "compare_candidates の 1 行"},
#   "戻り値": "並べ替えの鍵（タプル）",
#   "補足": ["同じ値の行は候補名の順"]
# }
def _row_sort_key(row: Dict[str, Any]) -> Tuple[Any, ...]:
    mean = row["mean_forgetting"]
    current = row["current_score"]
    return (
        not row["passed"],
        mean is None,
        mean if mean is not None else 0.0,
        -(current if current is not None else 0.0),
        row["candidate"],
    )


# {
#   "責務": "balanced replay で、混ぜる塊（古い世代・稀な戦型など）ごとの配分を等しく決める",
#   "処理": [
#     "total_share が 0 より大きく 1 以下であることを確認する",
#     "行数が 1 以上の塊を数える",
#     "各塊に total_share を塊の数で割った配分を与え、空の塊は 0 にする"
#   ],
#   "引数": {
#     "bucket_sizes": "塊の名前 → 行数（0 以上の整数）の dict（順序を保つ）",
#     "total_share": "replay 全体の配分（0 超 1 以下）"
#   },
#   "戻り値": "塊の名前 → 配分（0 以上 1 以下）の dict。行単位の重みは 配分 ÷ 行数",
#   "エラー": "行数・配分が範囲外、または全ての塊が空なら ValueError"
# }
def balanced_replay_shares(bucket_sizes: Dict[str, int], total_share: float = 1.0) -> Dict[str, float]:
    if isinstance(total_share, bool) or not isinstance(total_share, (int, float)) or not 0.0 < total_share <= 1.0:
        raise ValueError(f"total_share は 0 超 1 以下の数値である必要があります: {total_share!r}")
    for bucket, size in bucket_sizes.items():
        _require_int(size, f"bucket_sizes[{bucket!r}]", 0)
    non_empty = [bucket for bucket, size in bucket_sizes.items() if size > 0]
    if not non_empty:
        raise ValueError("全ての塊が空なので配分を決められません")
    share = float(total_share) / len(non_empty)
    return {bucket: (share if size > 0 else 0.0) for bucket, size in bucket_sizes.items()}


# {
#   "責務": "保持の結果から、replay の混入率を 1 段階だけ調整する（経験による調整の規則）",
#   "処理": [
#     "忘却量が上限を超えたら混入率を step だけ増やす",
#     "忘却量が上限の半分未満なら混入率を step だけ減らす（新しい学習を妨げないため）",
#     "それ以外は据え置く",
#     "結果を [lower, upper] に収める"
#   ],
#   "引数": {
#     "current_share": "現在の混入率",
#     "forgetting": "直近の最大忘却量",
#     "max_forgetting": "許す忘却量の上限",
#     "step": "1 回の調整幅（0 超）",
#     "lower": "混入率の下限",
#     "upper": "混入率の上限"
#   },
#   "戻り値": "調整後の混入率",
#   "エラー": "範囲や値が不正な場合 ValueError",
#   "補足": ["上限の半分未満で減らすので、上限付近では値が振動しない"]
# }
def adjust_replay_share(
    current_share: float,
    forgetting: float,
    max_forgetting: float,
    step: float = 0.05,
    lower: float = 0.0,
    upper: float = 0.5,
) -> float:
    _require_unit_float(lower, "lower")
    _require_unit_float(upper, "upper")
    if lower > upper:
        raise ValueError("lower は upper 以下である必要があります")
    _require_unit_float(current_share, "current_share")
    _require_unit_float(forgetting, "forgetting")
    _require_unit_float(max_forgetting, "max_forgetting")
    if isinstance(step, bool) or not isinstance(step, (int, float)) or not step > 0.0:
        raise ValueError(f"step は 0 超の数値である必要があります: {step!r}")
    if forgetting > max_forgetting:
        adjusted = current_share + step
    elif forgetting < max_forgetting / 2.0:
        adjusted = current_share - step
    else:
        adjusted = current_share
    return min(max(adjusted, lower), upper)


# Issue #270: 確率の合計が 1 からこの値以上ずれた分布を不正とする（検査用の仮の許容誤差）
_PROB_SUM_TOLERANCE = 1e-6  # Issue #270


# {
#   "責務": "有限の数値 1 つを検査する（bool は数値として扱わない）",
#   "処理": ["bool・非数・無限大・NaN を弾く", "minimum が与えられ、下回る場合も弾く"],
#   "引数": {"value": "検査する値", "name": "エラー文に出す引数名", "minimum": "許す最小値（省略可）"},
#   "戻り値": "なし（不正なら例外）",
#   "エラー": "有限の実数でない、または minimum 未満なら ValueError"
# }
def _require_finite_number(value: Any, name: str, minimum: Optional[float] = None) -> None:
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
        raise ValueError(f"{name} は有限の数値である必要があります: {value!r}")
    if minimum is not None and value < minimum:
        raise ValueError(f"{name} は {minimum} 以上である必要があります: {value!r}")


# {
#   "責務": "方策分布を検査し、確率の列として返す（蒸留の損失の入力用）",
#   "処理": ["空でないことを確かめる", "各値が 0 以上の有限数であることを確かめる", "合計が 1 に近いことを確かめる"],
#   "引数": {"probs": "確率の列", "name": "エラー文に出す引数名"},
#   "戻り値": "float に揃えた確率のリスト",
#   "エラー": "空・負・非有限・合計が 1 から外れる時は ValueError"
# }
def _require_distribution(probs: Any, name: str) -> List[float]:
    if isinstance(probs, (str, bytes)) or not isinstance(probs, Sequence) or len(probs) == 0:
        raise ValueError(f"{name} は空でない数値の列である必要があります")
    values: List[float] = []
    for p in probs:
        _require_finite_number(p, name, minimum=0.0)
        values.append(float(p))
    if abs(sum(values) - 1.0) > _PROB_SUM_TOLERANCE:
        raise ValueError(f"{name} の合計は 1 である必要があります: {sum(values)!r}")
    return values


# {
#   "責務": "蒸留の損失として、教師の方策分布から生徒の方策分布への KL ダイバージェンスを計算する",
#   "処理": [
#     "両分布を検査し、長さが同じことを確かめる",
#     "教師の確率が 0 の項は寄与 0 とする",
#     "教師の確率が正で生徒の確率が 0 の項があれば無限大を返す",
#     "残りの項 p * log(p / q) を合計する"
#   ],
#   "引数": {
#     "teacher_probs": "教師（前世代）の方策の確率の列",
#     "student_probs": "生徒（新世代）の方策の確率の列"
#   },
#   "戻り値": "KL(教師 || 生徒) の非負の値（nat 単位）。生徒が 0 の所で教師が正なら math.inf",
#   "エラー": "分布として不正、または長さが違う時は ValueError",
#   "補足": [
#     "学習器への組み込みは未実装（依存: 世代 checkpoint CHECKPOINT_MANAGER_V1）",
#     "温度付き蒸留の温度と重みは仕様不足のため含めない"
#   ]
# }
def distillation_kl(teacher_probs: Sequence[float], student_probs: Sequence[float]) -> float:
    teacher = _require_distribution(teacher_probs, "teacher_probs")
    student = _require_distribution(student_probs, "student_probs")
    if len(teacher) != len(student):
        raise ValueError("teacher_probs と student_probs は同じ長さである必要があります")
    total = 0.0
    for p, q in zip(teacher, student):
        if p == 0.0:
            continue
        if q == 0.0:
            return math.inf
        total += p * math.log(p / q)
    return max(total, 0.0)


# {
#   "責務": "正則化の損失として、重要なパラメータが前世代から動いた量を重み付きの二乗和で求める",
#   "処理": [
#     "パラメータ・基準値・重要度の長さが同じことを確かめる",
#     "重要度と強さが 0 以上の有限数であることを確かめる",
#     "強さ × Σ 重要度_i × (パラメータ_i − 基準値_i)^2 を返す"
#   ],
#   "引数": {
#     "params": "新世代のパラメータ値の列",
#     "anchor": "前世代のパラメータ値の列（基準）",
#     "importance": "各パラメータの重要度（0 以上）",
#     "strength": "損失全体の係数（0 以上）"
#   },
#   "戻り値": "0 以上の罰則の値",
#   "エラー": "長さ違い・空・不正な数値の時は ValueError",
#   "補足": [
#     "重要度の推定方法（Fisher 情報量など）は仕様不足のため含めない",
#     "学習器への組み込みは未実装（依存: 学習器の損失関数とパラメータ構造 TRAINER_V1）"
#   ]
# }
def regularization_penalty(
    params: Sequence[float],
    anchor: Sequence[float],
    importance: Sequence[float],
    strength: float,
) -> float:
    _require_finite_number(strength, "strength", minimum=0.0)
    if len(params) == 0:
        raise ValueError("params は空でない必要があります")
    if not (len(params) == len(anchor) == len(importance)):
        raise ValueError("params・anchor・importance は同じ長さである必要があります")
    total = 0.0
    for p, a, w in zip(params, anchor, importance):
        _require_finite_number(p, "params")
        _require_finite_number(a, "anchor")
        _require_finite_number(w, "importance", minimum=0.0)
        total += w * (p - a) ** 2
    return strength * total


# Issue #270: 温度付き蒸留の既定温度。温度 1 は既存の KL と一致する。温度 2 や 4 は実測の根拠が無いため退けた（#270 仮の既定）
DEFAULT_DISTILL_TEMPERATURE = 1.0  # Issue #270

# Issue #270: 低ランク差分（アダプタ）の既定 rank。学習前で根拠が無いため仮に 8 とし、候補比較で変える（#270 仮の既定）
DEFAULT_ADAPTER_RANK = 8  # Issue #270


# {
#   "責務": "温度付きの softmax で logits を確率の列に変換する（蒸留の教師・生徒の分布を作る）",
#   "処理": ["最大値を引いて指数の桁あふれを防ぐ", "exp(logit / T) を正規化して合計を 1 にする"],
#   "引数": {"logits": "実数の列（有限）", "temperature": "温度（正の有限数）"},
#   "戻り値": "確率の list（合計 1）",
#   "エラー": "空・非有限・温度が 0 以下の時は ValueError"
# }
def _softmax(logits: Sequence[float], temperature: float) -> List[float]:
    if isinstance(logits, (str, bytes)) or not isinstance(logits, Sequence) or len(logits) == 0:
        raise ValueError("logits は空でない数値の列である必要があります")
    for z in logits:
        _require_finite_number(z, "logits")
    scaled = [z / temperature for z in logits]
    top = max(scaled)
    exps = [math.exp(s - top) for s in scaled]
    total = sum(exps)
    return [e / total for e in exps]


# {
#   "責務": "温度付き蒸留の損失を、教師と生徒の logits から求める（温度の二乗で勾配の大きさを揃える）",
#   "処理": [
#     "温度が正の有限数であることを確かめる",
#     "両 logits を温度で割って softmax し、確率にする",
#     "distillation_kl で KL(教師 || 生徒) を求め、温度の二乗を掛ける"
#   ],
#   "引数": {
#     "teacher_logits": "教師（前世代）の logits の列",
#     "student_logits": "生徒（新世代）の logits の列（教師と同じ長さ）",
#     "temperature": "温度。省略時は DEFAULT_DISTILL_TEMPERATURE（1.0）"
#   },
#   "戻り値": "T^2 × KL の非負の値（nat 単位）",
#   "エラー": "温度・logits が不正、または長さが違う時は ValueError",
#   "補足": [
#     "学習器への組み込みは未実装（依存: 世代 checkpoint CHECKPOINT_MANAGER_V1）",
#     "重み（蒸留損失と本来の損失の比）は学習側の設定で決めるため、ここでは含めない"
#   ]
# }
def distillation_kl_with_temperature(
    teacher_logits: Sequence[float],
    student_logits: Sequence[float],
    temperature: float = DEFAULT_DISTILL_TEMPERATURE,
) -> float:
    _require_finite_number(temperature, "temperature", minimum=0.0)
    if temperature == 0.0:
        raise ValueError("temperature は正の値である必要があります")
    if len(teacher_logits) != len(student_logits):
        raise ValueError("teacher_logits と student_logits は同じ長さである必要があります")
    teacher = _softmax(teacher_logits, temperature)
    student = _softmax(student_logits, temperature)
    return temperature * temperature * distillation_kl(teacher, student)


# {
#   "責務": "重要度の列を平均が 1 になるように正規化する（正則化の強さを候補間で比べやすくする）",
#   "処理": [
#     "空でなく、各値が 0 以上の有限数であることを確かめる",
#     "合計が 0 でないことを確かめる（全部 0 は正規化できない）",
#     "各値を平均で割る"
#   ],
#   "引数": {"importance": "各パラメータの重要度（0 以上）"},
#   "戻り値": "平均 1 の重要度の list",
#   "エラー": "空・負・非有限・全部 0 の時は ValueError",
#   "補足": ["重要度の推定方法（Fisher 情報量など）は仕様不足のため含めない"]
# }
def normalize_importance(importance: Sequence[float]) -> List[float]:
    if isinstance(importance, (str, bytes)) or not isinstance(importance, Sequence) or len(importance) == 0:
        raise ValueError("importance は空でない数値の列である必要があります")
    for w in importance:
        _require_finite_number(w, "importance", minimum=0.0)
    total = float(sum(importance))
    if total == 0.0:
        raise ValueError("importance の合計は 0 より大きい必要があります")
    mean = total / len(importance)
    return [float(w) / mean for w in importance]


# {
#   "責務": "重み行列 1 枚を低ランク差分（アダプタ）で持つ時の容量を求め、全体を持つ場合と比べる",
#   "処理": [
#     "入出力の次元が 1 以上の整数であることを確かめる",
#     "rank が 1 以上、かつ min(入力, 出力) 以下の整数であることを確かめる",
#     "全体の要素数 in × out と、アダプタの要素数 rank × (in + out) を求める"
#   ],
#   "引数": {
#     "in_dim": "入力の次元（1 以上の整数）",
#     "out_dim": "出力の次元（1 以上の整数）",
#     "rank": "低ランクの rank。省略時は DEFAULT_ADAPTER_RANK（8）"
#   },
#   "戻り値": "{\"full\": 全体の要素数, \"adapter\": アダプタの要素数, \"ratio\": adapter ÷ full}",
#   "エラー": "次元・rank が整数でない、または範囲外の時は ValueError",
#   "補足": [
#     "アダプタの学習や保存形式は未実装（依存: パラメータ構造 TRAINER_V1）",
#     "rank の既定 8 は仮（#270）。退けた案: 4（表現力が不足しやすい）、16（容量の削減効果が薄い）"
#   ]
# }
def adapter_size(in_dim: int, out_dim: int, rank: int = DEFAULT_ADAPTER_RANK) -> Dict[str, Any]:
    for value, name in ((in_dim, "in_dim"), (out_dim, "out_dim"), (rank, "rank")):
        if isinstance(value, bool) or not isinstance(value, int):
            raise ValueError(f"{name} は整数である必要があります: {value!r}")
    if in_dim < 1 or out_dim < 1:
        raise ValueError("in_dim と out_dim は 1 以上である必要があります")
    if rank < 1 or rank > min(in_dim, out_dim):
        raise ValueError("rank は 1 以上、かつ min(in_dim, out_dim) 以下である必要があります")
    full = in_dim * out_dim
    adapter = rank * (in_dim + out_dim)
    return {"full": full, "adapter": adapter, "ratio": adapter / full}
