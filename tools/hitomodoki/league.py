"""自分の対局（リーグ）で学習を繰り返す（Issue #315 の League 学習）。

各周回は、自分の AI が参加した対局だけで学習する。他 AI の棋譜は与えない。
学習の後に、同じ未学習の保留データで前後を比べ、採用するか戻すかを決める。
"""

from __future__ import annotations

from typing import Any, Dict, List, Optional, Sequence

from learning_core.device import Device, resolve_device
from learning_core.sequence import SequenceSpec, build_sequence_model

from .game_record import own_league_records
from .train import Condition, evaluate, train

HOLDOUT_EVERY = 5  # 保留データの割合（5 局に 1 局）。初期値、Issue #315
ADOPT_MARGIN = 0.01  # 保留の NLL がこの値（nat）より多く下がったら採用（一致率が下がらないことも必要）。事前に定めた閾値、Issue #315

# {
#   "責務": {"split_own": "自分の対局を学習用と保留用に分ける（順番で決める）"},
#   "処理": ["対局の番号が HOLDOUT_EVERY の倍数なら保留に入れる", "保留が空なら、学習用から 1 局を移す"],
#   "引数": {"own": "自分の対局の記録の列"},
#   "戻り値": {"train": "学習用の列", "holdout": "保留の列"},
#   "エラー": {"ValueError": "2 局未満で分けられない"}
# }
def split_own(own: Sequence[Dict[str, Any]]) -> tuple:
    if len(own) < 2:
        raise ValueError("学習と保留に分けるには、自分の対局が 2 局以上必要です")
    train_rows = [r for i, r in enumerate(own) if i % HOLDOUT_EVERY != 0]
    holdout = [r for i, r in enumerate(own) if i % HOLDOUT_EVERY == 0]
    if not holdout:
        holdout = [train_rows.pop()]
    return train_rows, holdout

# {
#   "責務": {"decide_adoption": "候補の更新を採用するか戻すかを決める"},
#   "処理": ["候補の NLL が基準より margin 以上小さく、一致率が下がっていなければ採用する", "それ以外は戻す"],
#   "引数": {"baseline": "基準の評価（evaluate の結果）", "candidate": "候補の評価", "margin": "NLL の改善の下限。初期値、Issue #315"},
#   "戻り値": {"decision": "adopt か keep"}
# }
def decide_adoption(baseline: Dict[str, float], candidate: Dict[str, float], margin: float = ADOPT_MARGIN) -> str:
    improved = baseline["nll"] - candidate["nll"] > margin
    not_worse = candidate["top1"] >= baseline["top1"]
    return "adopt" if improved and not_worse else "keep"

# {
#   "責務": {"run_league_cycle": "自分の対局で 1 周回だけ学習し、保留で採用を決める"},
#   "処理": [
#     "自分の対局だけを選ぶ（他 AI の棋譜は使わない）",
#     "学習用と保留用に分ける",
#     "基準（元の重み）と候補（学習後）を保留で評価する",
#     "decide_adoption で採用か戻すかを決め、次の周回に渡す重みを返す"
#   ],
#   "引数": {
#     "self_id": "自分の AI ID",
#     "rows": "validate_record 済みの対局記録の列",
#     "cond": "Condition",
#     "spec": "SequenceSpec",
#     "base_state": "基準の state_dict。None なら初期化した重み",
#     "epochs": "エポック数",
#     "seed": "乱数 seed",
#     "device": "Device。None なら auto"
#   },
#   "戻り値": {"report": "自分の対局数・保留数・基準と候補の評価・decision・device を含む辞書", "state": "次の周回に渡す state_dict"},
#   "エラー": {"ValueError": "自分の対局が無い、または 2 局未満"}
# }
def run_league_cycle(
    self_id: str,
    rows: Sequence[Dict[str, Any]],
    cond: Condition,
    spec: SequenceSpec,
    base_state: Optional[Dict[str, Any]] = None,
    *,
    epochs: int = 2,
    seed: int = 0,
    device: Optional[Device] = None,
) -> Dict[str, Any]:
    dev = device if device is not None else resolve_device()
    own = own_league_records(list(rows), self_id)
    if not own:
        raise ValueError("自分の対局が無いため、学習できません")
    train_rows, holdout = split_own(own)
    base_model = build_sequence_model(spec).to(dev.torch_device)
    if base_state is not None:
        base_model.load_state_dict(base_state)
    baseline = evaluate(base_model, holdout, cond, dev)
    cand_model, history, device_name = train(
        train_rows, cond, spec, epochs=epochs, seed=seed, device=dev, init_state=base_state
    )
    candidate = evaluate(cand_model, holdout, cond, dev)
    decision = decide_adoption(baseline, candidate)
    chosen = cand_model if decision == "adopt" else base_model
    state = {k: v.detach().cpu() for k, v in chosen.state_dict().items()}
    report = {
        "self_id": self_id,
        "own_games": len(own),
        "train_games": len(train_rows),
        "holdout_games": len(holdout),
        "baseline": baseline,
        "candidate": candidate,
        "decision": decision,
        "device": device_name,
        "history": history,
    }
    return {"report": report, "state": state}

# {
#   "責務": {"run_fresh_cycle": "前の周回の重みで作った新しい自分の対局を保留にし、過去の対局と残りで学習して採否を決める"},
#   "処理": [
#     "新しい対局のうち HOLDOUT_EVERY の倍数番目を保留にする（学習に一度も使わない）",
#     "学習用は、過去の自分の対局（pool）と新しい対局の残りにする",
#     "基の重みと学習後の重みを保留で比べ、decide_adoption で採否を決める"
#   ],
#   "引数": {
#     "self_id": "自分の AI ID",
#     "pool": "過去の自分の対局の列（学習に使う）",
#     "fresh": "新しい自分の対局の列（保留を含む）",
#     "cond": "Condition",
#     "spec": "SequenceSpec",
#     "base_state": "基の重み（None なら初期化）",
#     "epochs": "エポック数",
#     "seed": "乱数 seed",
#     "device": "Device。None なら auto"
#   },
#   "戻り値": {"report": "周回の報告（保留・採否・NLL・一致率）", "state": "採用された重み（採用しなければ基の重み）"},
#   "エラー": {"ValueError": "自分の対局が無い、または保留が作れない"}
# }
def run_fresh_cycle(
    self_id: str,
    pool: Sequence[Dict[str, Any]],
    fresh: Sequence[Dict[str, Any]],
    cond: Condition,
    spec: SequenceSpec,
    base_state: Optional[Dict[str, Any]] = None,
    *,
    epochs: int = 2,
    seed: int = 0,
    device: Optional[Device] = None,
    batch_size: int = 16,
) -> Dict[str, Any]:
    dev = device if device is not None else resolve_device()
    fresh_own = own_league_records(list(fresh), self_id)
    pool_own = own_league_records(list(pool), self_id) if pool else []
    if not fresh_own:
        raise ValueError("自分の新しい対局が無いため、学習できません")
    holdout = [r for i, r in enumerate(fresh_own) if i % HOLDOUT_EVERY == 0]
    if not holdout:
        raise ValueError("保留が作れません")
    fresh_train = [r for i, r in enumerate(fresh_own) if i % HOLDOUT_EVERY != 0]
    train_rows = pool_own + fresh_train
    base_model = build_sequence_model(spec).to(dev.torch_device)
    if base_state is not None:
        base_model.load_state_dict(base_state)
    baseline = evaluate(base_model, holdout, cond, dev)
    cand_model, history, device_name = train(
        train_rows, cond, spec, epochs=epochs, seed=seed, device=dev, init_state=base_state, batch_size=batch_size
    )
    candidate = evaluate(cand_model, holdout, cond, dev)
    decision = decide_adoption(baseline, candidate)
    chosen = cand_model if decision == "adopt" else base_model
    state = {k: v.detach().cpu() for k, v in chosen.state_dict().items()}
    report = {
        "self_id": self_id,
        "pool_games": len(pool_own),
        "fresh_games": len(fresh_own),
        "train_games": len(train_rows),
        "holdout_games": len(holdout),
        "baseline": baseline,
        "candidate": candidate,
        "decision": decision,
        "device": device_name,
        "history": history,
    }
    return {"report": report, "state": state}

# {
#   "責務": {"run_league_loop": "自分の対局の周回を順に回し、採用した重みを次へ渡す"},
#   "処理": ["周回ごとに対局の列を受け取り、run_league_cycle を呼ぶ", "採用・保留の結果を並べる", "最後の重みを返す"],
#   "引数": {
#     "self_id": "自分の AI ID",
#     "cycles": "周回ごとの対局記録の列の列",
#     "cond": "Condition",
#     "spec": "SequenceSpec",
#     "epochs": "周回ごとのエポック数",
#     "device": "Device"
#   },
#   "戻り値": {"reports": "周回ごとの report の列", "state": "最後の state_dict"},
#   "エラー": {"ValueError": "周回が空"}
# }
def run_league_loop(
    self_id: str,
    cycles: Sequence[Sequence[Dict[str, Any]]],
    cond: Condition,
    spec: SequenceSpec,
    *,
    epochs: int = 2,
    device: Optional[Device] = None,
) -> Dict[str, Any]:
    if not cycles:
        raise ValueError("周回がありません")
    state: Optional[Dict[str, Any]] = None
    reports: List[Dict[str, Any]] = []
    for index, rows in enumerate(cycles):
        result = run_league_cycle(self_id, rows, cond, spec, state, epochs=epochs, seed=index, device=device)
        reports.append(result["report"])
        state = result["state"]
    return {"reports": reports, "state": state}

