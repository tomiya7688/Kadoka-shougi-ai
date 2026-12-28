"""検証と昇格の判定（#397）。validation loss の最小だけでは昇格させず、局面スイートと固定相手の対局を見る。"""

from __future__ import annotations

from typing import Any, Dict, Mapping, Sequence

from .ports import Evaluator, MatchRunner

# チェックポイントの役割と、比べる指標（True は大きいほど良い）
ROLE_METRICS: Dict[str, tuple] = {
    "best_validation": ("validation_loss", False),
    "best_raw_rating": ("raw_rating", True),
    "best_integrated_rating": ("integrated_rating", True),
    "best_full_rating": ("full_rating", True),
}
TOP_K = 3  # 方策の上位の数。仮の値、#397
MIN_SCORE = 0.55  # 昇格に必要な固定相手への勝点率。仮の値、#397


# {
#   "責務": {"evaluate_suite": "局面スイートで方策の一致率と価値の較正を測る"},
#   "処理": [
#     "各局面で事前確率の順位を作り、正解手が 1 位・上位 K に入る割合を数える（同点は合法手の順）",
#     "outcome（-1・0・1）がある局面は価値との二乗誤差を平均する"
#   ],
#   "引数": {"evaluator": "Evaluator", "suite": "sfen・legal・best（正解手の列）・outcome（任意）を持つ辞書の列"},
#   "戻り値": {"report": "count・top1・topk・value_mse（対象が無ければ None）"}
# }
def evaluate_suite(evaluator: Evaluator, suite: Sequence[Dict[str, Any]]) -> Dict[str, Any]:
    if not suite:
        raise ValueError("スイートが空です")
    top1, topk, errors = 0, 0, []
    for case in suite:
        legal = list(case["legal"])
        priors, value = evaluator.evaluate(case["sfen"], legal)
        ranked = [legal[i] for i in sorted(range(len(legal)), key=lambda i: -priors[i])]
        best = set(case["best"])
        top1 += ranked[0] in best
        topk += bool(best & set(ranked[:TOP_K]))
        if "outcome" in case:
            errors.append((value - case["outcome"]) ** 2)
    n = len(suite)
    mse = sum(errors) / len(errors) if errors else None
    return {"count": n, "top1": top1 / n, "topk": topk / n, "value_mse": mse}


# {
#   "責務": {"judge_promotion": "候補を昇格させるか決める"},
#   "処理": [
#     "各固定相手と対局し、勝点率（分は 0.5）を求める",
#     "全相手で MIN_SCORE 以上、かつスイートの top1 と topk が現王者より下がらない時だけ昇格",
#     "理由を記録する"
#   ],
#   "引数": {
#     "runner": "MatchRunner",
#     "candidate": "候補の名前",
#     "opponents": "固定相手の名前の列（王者を含めてよい）",
#     "games": "相手ごとの局数（先後同数にするため偶数）",
#     "seed": "乱数の種",
#     "candidate_suite": "候補の evaluate_suite の結果",
#     "champion_suite": "王者の evaluate_suite の結果"
#   },
#   "戻り値": {"decision": "promote・scores・reasons を持つ辞書"}
# }
def judge_promotion(
    runner: MatchRunner,
    candidate: str,
    opponents: Sequence[str],
    games: int,
    seed: int,
    candidate_suite: Mapping[str, Any],
    champion_suite: Mapping[str, Any],
) -> Dict[str, Any]:
    if not opponents or games < 2 or games % 2:
        raise ValueError("固定相手は 1 つ以上、局数は 2 以上の偶数にします")
    scores, reasons = {}, []
    for opponent in opponents:
        win, draw, loss = runner.play(candidate, opponent, games, seed)
        if win + draw + loss != games:
            raise ValueError(f"対局数が指定と違います: {opponent}")
        scores[opponent] = (win + 0.5 * draw) / games
        if scores[opponent] < MIN_SCORE:
            reasons.append(f"score_below_min:{opponent}")
    for key in ("top1", "topk"):
        if candidate_suite[key] < champion_suite[key]:
            reasons.append(f"suite_regression:{key}")
    return {"promote": not reasons, "scores": scores, "reasons": reasons}


# {
#   "責務": {"update_roles": "指標から latest と best_* の指す先を更新する"},
#   "処理": [
#     "latest は常に候補にする",
#     "指標がある役割だけ、未設定または改善した時に置き換える（同点は据え置き）"
#   ],
#   "引数": {"roles": "役割から {sha256, value} への辞書", "sha256": "候補の重みのハッシュ", "metrics": "候補の指標"},
#   "戻り値": {"roles": "更新した新しい辞書"}
# }
def update_roles(roles: Mapping[str, Any], sha256: str, metrics: Mapping[str, float]) -> Dict[str, Any]:
    out = dict(roles)
    out["latest"] = {"sha256": sha256, "value": None}
    for role, (key, higher) in ROLE_METRICS.items():
        value = metrics.get(key)
        if value is None:
            continue
        current = out.get(role)
        if current is None or (value > current["value"] if higher else value < current["value"]):
            out[role] = {"sha256": sha256, "value": value}
    return out
