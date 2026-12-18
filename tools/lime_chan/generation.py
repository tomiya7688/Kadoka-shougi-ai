"""合法手による近傍、対称変換、敗率最大化の探索、exploiter の仕様を作る（Issue #310）。"""

from __future__ import annotations

import math
import random
from dataclasses import dataclass
from typing import Any, Callable, Mapping, Sequence

from manifest import DEFAULT_SETTINGS
from schema import AI_ID


# {
#   "責務": {"GenerationError": "局面生成の入力に不備があることを示す例外"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"GenerationError": "件数や予算が負、スコアが有限でない、重みが不正なとき送出される"}
# }
class GenerationError(ValueError):
    pass


# {
#   "責務": {"Variant": "親の局面から作った変種 1 件（親、手、局面、由来）を保持する"},
#   "フィールド": {
#     "parent_id": "親の局面の ID",
#     "move": "親から指した合法手（対称変換では None）",
#     "state": "変種の局面（呼び出し側の型のまま）",
#     "state_key": "局面の同一判定に使う文字列",
#     "provenance": "由来（legal_neighbor:<手> または symmetry:<名前>）"
#   }
# }
@dataclass(frozen=True)
class Variant:
    parent_id: str
    move: str | None
    state: Any
    state_key: str
    provenance: str


# {
#   "責務": {"legal_neighbors": "親の局面から、合法手で 1 手進めた近傍の変種を作る"},
#   "処理": [
#     "終局の局面なら変種を作らない",
#     "合法手を整列し、上限を超えるときは seed で決まる部分集合を選ぶ",
#     "各手を適用し、親と同じ局面・既出の局面を捨てる"
#   ],
#   "引数": {
#     "parent_id": "親の ID",
#     "state": "親の局面",
#     "legal_moves": "局面から合法手の一覧を返す関数（Core adapter）",
#     "apply": "局面と手から次の局面を返す関数（Core adapter）",
#     "key": "局面の同一判定の文字列を返す関数",
#     "is_terminal": "終局かどうかを返す関数",
#     "limit": "作る変種の上限（省略時は DEFAULT_SETTINGS の neighbor_limit）",
#     "seed": "部分集合を選ぶ乱数の seed"
#   },
#   "戻り値": {"variants": "Variant の一覧（合法手の順、決定的）"},
#   "エラー": {"GenerationError": "limit が負のとき"},
#   "補足": ["合法手が無い局面（手詰みなど）は、変種を作らず空の一覧を返す"]
# }
def legal_neighbors(
    parent_id: str,
    state: Any,
    legal_moves: Callable[[Any], Sequence[str]],
    apply: Callable[[Any, str], Any],
    key: Callable[[Any], str],
    is_terminal: Callable[[Any], bool] = lambda _state: False,
    limit: int | None = None,
    seed: int = 0,
) -> list[Variant]:
    cap = DEFAULT_SETTINGS["neighbor_limit"] if limit is None else limit
    if cap < 0:
        raise GenerationError("limit は 0 以上で指定してください")
    if is_terminal(state):
        return []
    moves = sorted(legal_moves(state))
    if not moves or cap == 0:
        return []
    if len(moves) > cap:
        # 同じ seed なら同じ部分集合になるように、整列した後で選ぶ。
        rng = random.Random(seed)
        moves = sorted(rng.sample(moves, cap))
    parent_key = key(state)
    seen = {parent_key}
    variants: list[Variant] = []
    for move in moves:
        child = apply(state, move)
        child_key = key(child)
        if child_key in seen:
            continue
        seen.add(child_key)
        variants.append(Variant(parent_id, move, child, child_key, f"legal_neighbor:{move}"))
    return variants


# {
#   "責務": {"symmetry_variants": "親の局面に対称変換を当て、合法な新しい局面だけを変種として返す"},
#   "処理": [
#     "変換名を整列して順に適用する",
#     "合法でない局面と、親と同じ局面は捨てる",
#     "既出の局面は 1 回だけ残す"
#   ],
#   "引数": {
#     "parent_id": "親の ID",
#     "state": "親の局面",
#     "transforms": "変換名から変換関数への対応（例: 左右反転、先後反転）",
#     "is_legal": "局面が合法かを返す関数（Core adapter）",
#     "key": "局面の同一判定の文字列を返す関数"
#   },
#   "戻り値": {"variants": "Variant の一覧（変換名の順）"},
#   "補足": ["先後反転の結果は、手番の視点を揃えるかどうかを呼び出し側が決める"]
# }
def symmetry_variants(
    parent_id: str,
    state: Any,
    transforms: Mapping[str, Callable[[Any], Any]],
    is_legal: Callable[[Any], bool],
    key: Callable[[Any], str],
) -> list[Variant]:
    parent_key = key(state)
    seen = {parent_key}
    variants: list[Variant] = []
    for name in sorted(transforms):
        transformed = transforms[name](state)
        if not is_legal(transformed):
            continue
        transformed_key = key(transformed)
        if transformed_key in seen:
            continue
        seen.add(transformed_key)
        variants.append(Variant(parent_id, None, transformed, transformed_key, f"symmetry:{name}"))
    return variants


# {
#   "責務": {"adversarial_score": "後悔・不確実性・敗率を重み付きで 0 から 1 の敵対度にまとめる"},
#   "処理": ["3 つの値が有限で範囲内か検査する", "後悔は上限で割って 0 から 1 にする", "重みを正規化して和を取る"],
#   "引数": {
#     "regret_cp": "最善手との評価差（センチポーン、0 以上）",
#     "uncertainty": "不確実性 0 から 1",
#     "loss_probability": "敗率 0 から 1",
#     "weights": "重みの辞書（regret, uncertainty, loss_probability）。省略時は DEFAULT_SETTINGS"
#   },
#   "戻り値": {"score": "0 から 1 の敵対度"},
#   "エラー": {"GenerationError": "値が範囲外・有限でない、または重みが負・全て 0 のとき"}
# }
def adversarial_score(
    regret_cp: float,
    uncertainty: float,
    loss_probability: float,
    weights: Mapping[str, float] | None = None,
) -> float:
    cfg = dict(DEFAULT_SETTINGS["adversarial_weights"] if weights is None else weights)
    if not all(math.isfinite(value) for value in (regret_cp, uncertainty, loss_probability)):
        raise GenerationError("入力は有限な数で指定してください")
    if regret_cp < 0 or not 0 <= uncertainty <= 1 or not 0 <= loss_probability <= 1:
        raise GenerationError("後悔は 0 以上、不確実性と敗率は 0 から 1 で指定してください")
    if any(not math.isfinite(value) or value < 0 for value in cfg.values()) or sum(cfg.values()) <= 0:
        raise GenerationError("重みは 0 以上の有限な数で、和が正である必要があります")
    total = sum(cfg.values())
    regret_part = min(1.0, regret_cp / DEFAULT_SETTINGS["regret_cap_cp"])
    score = (
        cfg.get("regret", 0.0) * regret_part
        + cfg.get("uncertainty", 0.0) * uncertainty
        + cfg.get("loss_probability", 0.0) * loss_probability
    ) / total
    return min(1.0, max(0.0, score))


# {
#   "責務": {"AdversarialResult": "敵対的な探索の結果（局面と得点の一覧、使った評価回数）を保持する"},
#   "フィールド": {"items": "(得点, Variant) の一覧（得点の高い順）", "evaluations": "使った評価回数"}
# }
@dataclass(frozen=True)
class AdversarialResult:
    items: tuple[tuple[float, Variant], ...]
    evaluations: int


# {
#   "責務": {"adversarial_search": "予算の中で、敵対度の高い局面を幅つきの貪欲探索で集める"},
#   "処理": [
#     "種の局面を評価し、各段で得点の高い beam 件だけ次の段に広げる",
#     "評価回数が予算に達したら止める",
#     "同じ局面は 1 回だけ評価する",
#     "結果を得点の高い順に並べる"
#   ],
#   "引数": {
#     "seeds": "種の Variant の一覧",
#     "expand": "Variant から次の候補（Variant の一覧）を作る関数",
#     "score": "Variant の敵対度（0 から 1）を返す関数",
#     "budget": "評価回数の上限（0 以上）",
#     "beam": "各段で残す件数（1 以上。仮の値: #310）"
#   },
#   "戻り値": {"result": "AdversarialResult"},
#   "エラー": {"GenerationError": "予算や beam が不正、または得点が 0 から 1 の有限な数でないとき"},
#   "補足": ["予算が 0 なら評価しない。探索の結果は同じ入力なら同じになる"]
# }
def adversarial_search(
    seeds: Sequence[Variant],
    expand: Callable[[Variant], Sequence[Variant]],
    score: Callable[[Variant], float],
    budget: int,
    beam: int = 4,
) -> AdversarialResult:
    if budget < 0 or beam < 1:
        raise GenerationError("budget は 0 以上、beam は 1 以上で指定してください")
    used = 0
    seen: set[str] = set()
    scored: list[tuple[float, Variant]] = []

    # 1 局面を評価し、予算と得点の範囲を守る。同じ局面は 1 回だけ評価する。
    def evaluate(variant: Variant) -> tuple[float, Variant] | None:
        nonlocal used
        if used >= budget or variant.state_key in seen:
            return None
        seen.add(variant.state_key)
        value = score(variant)
        used += 1
        if not math.isfinite(value) or not 0 <= value <= 1:
            raise GenerationError("得点は 0 から 1 の有限な数で返してください")
        item = (value, variant)
        scored.append(item)
        return item

    # 種の局面も評価対象にし、得点の高い beam 件だけを広げる。
    seed_items = [item for item in (evaluate(seed) for seed in seeds) if item is not None]
    seed_items.sort(key=lambda item: (-item[0], item[1].state_key))
    frontier = [variant for _value, variant in seed_items[:beam]]
    while frontier and used < budget:
        children: list[tuple[float, Variant]] = []
        for variant in frontier:
            for child in expand(variant):
                item = evaluate(child)
                if item is not None:
                    children.append(item)
                if used >= budget:
                    break
            if used >= budget:
                break
        # 次の段へ広げるのは、得点の高い beam 件だけにする（同点は局面の ID 順）。
        children.sort(key=lambda item: (-item[0], item[1].state_key))
        frontier = [variant for _value, variant in children[:beam]]
    scored.sort(key=lambda item: (-item[0], item[1].state_key))
    return AdversarialResult(items=tuple(scored), evaluations=used)


# {
#   "責務": {"ExploiterSpec": "ライムちゃんを倒すことだけを目的にした一時的な相手の仕様を保持する"},
#   "フィールド": {
#     "exploiter_id": "相手の ID",
#     "target": "狙う対象（ライムちゃんの版）",
#     "objective": "目的（常に defeat_target）",
#     "source_cluster_id": "元になった失敗クラスタの ID",
#     "created_cycle": "作られた周期",
#     "expires_after_cycle": "この周期を過ぎたら使わない",
#     "temporary": "一時的な相手か（常に True）",
#     "official_entry": "公式リーグへ入るか（常に False）"
#   },
#   "補足": ["exploiter は学習した重みを公式 AI として登録しない（official_entry が False）"]
# }
@dataclass(frozen=True)
class ExploiterSpec:
    exploiter_id: str
    target: str
    objective: str
    source_cluster_id: str
    created_cycle: int
    expires_after_cycle: int
    temporary: bool = True
    official_entry: bool = False


# {
#   "責務": {"make_exploiters": "未解決の失敗クラスタから、一時的な exploiter の仕様を作る"},
#   "処理": [
#     "未解決の件数が 1 以上のクラスタだけを選ぶ",
#     "深刻度の高い順、同点はクラスタ ID 順に並べる",
#     "上限件数まで、寿命つきの仕様を作る"
#   ],
#   "引数": {
#     "target_version": "狙うライムちゃんの版番号",
#     "clusters": "{cluster_id, severity, unresolved} の辞書の一覧",
#     "cycle": "今の周期",
#     "max_count": "作る件数の上限（省略時は DEFAULT_SETTINGS）",
#     "lifetime": "寿命（周期の数。省略時は DEFAULT_SETTINGS）"
#   },
#   "戻り値": {"specs": "ExploiterSpec の一覧"},
#   "エラー": {"GenerationError": "件数や寿命が負、または周期が負のとき"}
# }
def make_exploiters(
    target_version: int,
    clusters: Sequence[Mapping[str, Any]],
    cycle: int,
    max_count: int | None = None,
    lifetime: int | None = None,
) -> list[ExploiterSpec]:
    cap = DEFAULT_SETTINGS["exploiter_max_count"] if max_count is None else max_count
    life = DEFAULT_SETTINGS["exploiter_lifetime_cycles"] if lifetime is None else lifetime
    if cap < 0 or life < 0 or cycle < 0:
        raise GenerationError("件数、寿命、周期は 0 以上で指定してください")
    open_clusters = [item for item in clusters if item.get("unresolved", 0) >= 1]
    open_clusters.sort(key=lambda item: (-float(item["severity"]), str(item["cluster_id"])))
    specs: list[ExploiterSpec] = []
    for item in open_clusters[:cap]:
        cluster_id = str(item["cluster_id"])
        specs.append(
            ExploiterSpec(
                exploiter_id=f"exploiter-v{target_version}-{cluster_id}",
                target=f"{AI_ID}@v{target_version}",
                objective="defeat_target",
                source_cluster_id=cluster_id,
                created_cycle=cycle,
                expires_after_cycle=cycle + life,
            )
        )
    return specs


# {
#   "責務": {"is_expired": "exploiter の寿命が、今の周期で切れたかを返す"},
#   "処理": ["今の周期が寿命の周期を超えたか比べる"],
#   "引数": {"spec": "ExploiterSpec", "cycle": "今の周期"},
#   "戻り値": {"expired": "切れていれば True"}
# }
def is_expired(spec: ExploiterSpec, cycle: int) -> bool:
    return cycle > spec.expires_after_cycle
