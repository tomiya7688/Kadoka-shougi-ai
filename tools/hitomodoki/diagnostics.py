"""履歴の診断とベンチマーク（Issue #315 の diagnostics・benchmark）。

- 履歴のシャッフル感度・切り詰め感度: 履歴を使っているかを確かめる（使っていなければ強さは変わらない）。
- 長い文脈のベンチマーク、KV キャッシュと全再計算の一致、探索の葉あたりの遅さ。
- 自己教師あり事前学習の実験（自分の対局だけ）。
"""

from __future__ import annotations

import random
import statistics
import time
from typing import Any, Dict, List, Sequence

import numpy as np
import torch

from learning_core.device import Device

from .game_record import own_league_records, encode_positions, truncate_record
from .league import split_own
from .search import SequenceSession
from .train import Condition, collate, evaluate, forward_batch, pretrain_own, train


# {
#   "責務": {"shuffle_history": "位置列の履歴の着手を並べ替える（最後の着手は残す）"},
#   "処理": ["着手トークンの 1 番目から最後の手の一つ前までをシャッフルする", "盤面・時間・教師は変えない"],
#   "引数": {"encoded": "encode_positions の結果", "rng": "乱数"},
#   "戻り値": {"encoded": "並べ替えた位置列（元は変えない）"}
# }
def shuffle_history(encoded: Dict[str, Any], rng: random.Random) -> Dict[str, Any]:
    out = dict(encoded)
    tokens = np.array(encoded["tokens"], copy=True)
    n = len(tokens) - 1
    history = list(tokens[1:n])
    rng.shuffle(history)
    if history:
        tokens[1:n] = history
    out["tokens"] = tokens
    return out


# {
#   "責務": {"_top1_and_nll": "位置列の一致率と負の対数尤度を出す（診断用の内部関数）"},
#   "処理": ["バッチにして通す", "教師のある位置だけで一致率と平均の NLL を出す"],
#   "引数": {"model": "学習済みモデル", "samples": "encode_positions の結果の列", "cond": "Condition", "device": "Device"},
#   "戻り値": {"top1": "一致率", "nll": "平均の負の対数尤度"}
# }
def _top1_and_nll(model: Any, samples: Sequence[Dict[str, Any]], cond: Condition, device: Device) -> Dict[str, float]:
    batch = collate(list(samples), cond, device.torch_device)
    model.eval()
    with torch.no_grad():
        logits, _ = forward_batch(model, batch, cond)
        target = batch["policy_target"]
        mask = target >= 0
        top1 = (logits.argmax(dim=-1) == target)[mask].float().mean()
        nll = torch.nn.functional.cross_entropy(logits[mask], target[mask])
    return {"top1": float(top1), "nll": float(nll)}


# {
#   "責務": {"history_shuffle_test": "履歴をシャッフルすると一致率が落ちるかを測る"},
#   "処理": ["対局記録を位置列にし、元の履歴と履歴を並べ替えたものを同じモデルで評価する", "差（元 − 並べ替え）を返す"],
#   "引数": {"model": "学習済みモデル", "records": "validate_record 済みの対局記録", "cond": "Condition", "device": "Device", "seed": "乱数 seed"},
#   "戻り値": {"original": "元の評価", "shuffled": "並べ替えた評価", "delta_top1": "一致率の差"}
# }
def history_shuffle_test(model: Any, records: Sequence[Dict[str, Any]], cond: Condition, device: Device, seed: int = 0) -> Dict[str, Any]:
    rng = random.Random(seed)
    samples = [encode_positions(r, cond.use_clock, cond.use_trace) for r in records]
    shuffled = [shuffle_history(s, rng) for s in samples]
    original = _top1_and_nll(model, samples, cond, device)
    other = _top1_and_nll(model, shuffled, cond, device)
    return {"original": original, "shuffled": other, "delta_top1": original["top1"] - other["top1"]}


# {
#   "責務": {"truncation_curve": "直近 k 手だけ残した時の一致率を、k ごとに返す"},
#   "処理": ["各 k（1 以上）について、末尾 k 手だけの局面から始まる記録に切り詰める", "次の着手が無い k は評価できないので例外にする", "その記録を評価する"],
#   "引数": {"model": "学習済みモデル", "records": "validate_record 済みの対局記録", "cond": "Condition", "device": "Device", "keep": "残す手数の列（1 以上）"},
#   "戻り値": {"curve": "k をキーにした一致率の辞書"}
# }
def truncation_curve(model: Any, records: Sequence[Dict[str, Any]], cond: Condition, device: Device, keep: Sequence[int]) -> Dict[int, float]:
    curve: Dict[int, float] = {}
    for k in keep:
        if k < 1:
            raise ValueError("残す手数は 1 以上が必要です（次の着手が無いと評価できない）")
        cut = []
        for record in records:
            n = len(record["moves"])
            start = max(0, n - k)
            cut.append(truncate_record(record, start))
        curve[int(k)] = evaluate(model, cut, cond, device)["top1"]
    return curve


# {
#   "責務": {"long_context_benchmark": "文脈の長さごとに一致率と 1 回あたりの推論時間を測る"},
#   "処理": ["各長さに切り詰めた記録を評価する", "推論時間は同じ入力を数回通した中央値（ミリ秒）"],
#   "引数": {"model": "学習済みモデル", "records": "validate_record 済みの対局記録", "cond": "Condition", "device": "Device", "lengths": "文脈の長さ（手数）の列", "repeat": "計測の繰り返し回数"},
#   "戻り値": {"rows": "長さ・一致率・推論時間（ms）の辞書の列"}
# }
def long_context_benchmark(model: Any, records: Sequence[Dict[str, Any]], cond: Condition, device: Device, lengths: Sequence[int], repeat: int = 3) -> List[Dict[str, float]]:
    rows = []
    for length in lengths:
        cut = [truncate_record(r, max(0, len(r["moves"]) - length)) for r in records]
        samples = [encode_positions(r, cond.use_clock, cond.use_trace) for r in cut]
        batch = collate(samples, cond, device.torch_device)
        times = []
        for _ in range(repeat):
            start = time.perf_counter()
            model.eval()
            with torch.no_grad():
                forward_batch(model, batch, cond)
            times.append((time.perf_counter() - start) * 1000.0)
        metrics = evaluate(model, cut, cond, device)
        rows.append({"length": float(length), "top1": metrics["top1"], "ms_per_forward": statistics.median(times)})
    return rows


# {
#   "責務": {"incremental_matches_full": "KV キャッシュの逐次推論が、全系列の一括推論と一致するかを調べる"},
#   "処理": ["対局を 1 手ずつ session に入れて、各位置の方策を得る", "同じ系列を一括で通した各位置の方策と比べ、最大の差を返す"],
#   "引数": {"model": "学習済みモデル", "record": "validate_record 済みの対局記録", "cond": "Condition", "device": "Device"},
#   "戻り値": {"max_abs_diff": "各位置の方策ロジットの最大差", "positions": "比べた位置数"}
# }
def incremental_matches_full(model: Any, record: Dict[str, Any], cond: Condition, device: Device) -> Dict[str, float]:
    session = SequenceSession(model, cond, device)
    logits_inc = []
    row_logits, _ = session.reset(record["boards"][0], record["start_side"], record["eval_cp"][0])
    logits_inc.append(row_logits)
    for i, usi in enumerate(record["moves"], start=1):
        row_logits, _ = session.push(usi, record["boards"][i], record["clock_ms"][i - 1], record["eval_cp"][i])
        logits_inc.append(row_logits)
    encoded = encode_positions(record, cond.use_clock, cond.use_trace)
    batch = collate([encoded], cond, device.torch_device)
    model.eval()
    with torch.no_grad():
        logits_full, _ = forward_batch(model, batch, cond)
    full = logits_full[0].cpu().numpy()
    diff = 0.0
    for i, row in enumerate(logits_inc):
        diff = max(diff, float(np.max(np.abs(row - full[i]))))
    return {"max_abs_diff": diff, "positions": float(len(logits_inc))}


# {
#   "責務": {"search_latency": "探索の葉 1 つあたりの評価時間を、KV キャッシュと全再計算で比べる"},
#   "処理": ["途中の局面まで進めたセッションを作る", "最後の手から分岐（fork）して 1 手進めた時間を測る", "同じ局面を全履歴で一括に再計算した時間を測る"],
#   "引数": {"model": "学習済みモデル", "record": "validate_record 済みの対局記録（手数が 1 以上）", "cond": "Condition", "device": "Device", "branches": "葉の数"},
#   "戻り値": {"cache_ms_per_leaf": "キャッシュの 1 葉あたり（ms）", "recompute_ms_per_leaf": "全再計算の 1 葉あたり（ms）", "speedup": "全再計算 ÷ キャッシュ"},
#   "エラー": {"ValueError": "手数が 0"}
# }
def search_latency(model: Any, record: Dict[str, Any], cond: Condition, device: Device, branches: int = 8) -> Dict[str, float]:
    n = len(record["moves"])
    if n == 0:
        raise ValueError("手数が 0 の対局では葉の遅さを測れません")
    session = SequenceSession(model, cond, device)
    session.reset(record["boards"][0], record["start_side"], record["eval_cp"][0])
    for i, usi in enumerate(record["moves"][:-1], start=1):
        session.push(usi, record["boards"][i], record["clock_ms"][i - 1], record["eval_cp"][i])
    last = record["moves"][-1]
    board_after = record["boards"][n]
    start = time.perf_counter()
    for _ in range(branches):
        child = session.fork()
        child.push(last, board_after, record["clock_ms"][n - 1], record["eval_cp"][n])
    cache_ms = (time.perf_counter() - start) * 1000.0 / branches
    start = time.perf_counter()
    encoded = encode_positions(record, cond.use_clock, cond.use_trace)
    for _ in range(branches):
        batch = collate([encoded], cond, device.torch_device)
        model.eval()
        with torch.no_grad():
            forward_batch(model, batch, cond)
    recompute_ms = (time.perf_counter() - start) * 1000.0 / branches
    return {
        "cache_ms_per_leaf": cache_ms,
        "recompute_ms_per_leaf": recompute_ms,
        "speedup": recompute_ms / cache_ms if cache_ms > 0 else float("inf"),
    }


# {
#   "責務": {"pretrain_experiment": "自分の対局だけで事前学習した重みと、最初から学習した重みを同じ条件で比べる"},
#   "処理": ["自分の対局を学習用と保留用に分ける", "最初から学習したモデルを保留で評価する", "事前学習後に追加学習したモデルを保留で評価する"],
#   "引数": {
#     "self_id": "自分の AI ID",
#     "rows": "validate_record 済みの対局記録の列（全 AI 分でもよい。自分の対局だけを使う）",
#     "cond": "Condition",
#     "spec": "SequenceSpec",
#     "epochs": "各段階のエポック数",
#     "device": "Device"
#   },
#   "戻り値": {"scratch": "最初から学習した保留評価", "pretrained": "事前学習後に追加学習した保留評価"}
# }
def pretrain_experiment(self_id: str, rows: Sequence[Dict[str, Any]], cond: Condition, spec: Any, *, epochs: int, device: Device) -> Dict[str, Any]:
    own = own_league_records(list(rows), self_id)
    train_rows, holdout = split_own(own)
    scratch_model, _, _ = train(train_rows, cond, spec, epochs=epochs, seed=0, device=device)
    scratch = evaluate(scratch_model, holdout, cond, device)
    pre_model, _, _ = pretrain_own(self_id, train_rows, cond, spec, epochs=epochs, seed=0, device=device)
    tuned_model, _, _ = train(
        train_rows, cond, spec, epochs=epochs, seed=1, device=device, init_state=pre_model.state_dict()
    )
    pretrained = evaluate(tuned_model, holdout, cond, device)
    return {"scratch": scratch, "pretrained": pretrained}


# {
#   "責務": {"simd_step_benchmark": "1 手ぶんの推論を torch と AVX2 経路で比べ、同じ結果かも確かめる"},
#   "処理": ["同じ記録を両経路で repeat 回ずつ進め、1 手あたりの中央値（ms）を出す", "方策の最大差を出す"],
#   "引数": {"model": "学習済みモデル", "lib": "native.load_simd の結果", "record": "validate_record 済みの対局記録", "cond": "Condition", "device": "Device", "repeat": "繰り返し回数"},
#   "戻り値": {"torch_ms_per_move": "torch の 1 手あたり（ms）", "simd_ms_per_move": "AVX2 経路の 1 手あたり（ms）", "max_abs_diff": "方策の最大差"}
# }
def simd_step_benchmark(model: Any, lib: Any, record: Dict[str, Any], cond: Condition, device: Device, repeat: int = 3) -> Dict[str, float]:
    from .native import SimdStep

    times = {"torch": [], "simd": []}
    worst = 0.0
    for _ in range(repeat):
        torch_session = SequenceSession(model, cond, device)
        simd_session = SequenceSession(model, cond, device, SimdStep(model, lib))
        a, _ = torch_session.reset(record["boards"][0], record["start_side"], record["eval_cp"][0])
        b, _ = simd_session.reset(record["boards"][0], record["start_side"], record["eval_cp"][0])
        worst = max(worst, float(np.max(np.abs(a - b))))
        for name, session in (("torch", torch_session), ("simd", simd_session)):
            start = time.perf_counter()
            for i, usi in enumerate(record["moves"], start=1):
                session.push(usi, record["boards"][i], record["clock_ms"][i - 1], record["eval_cp"][i])
            times[name].append((time.perf_counter() - start) * 1000.0 / len(record["moves"]))
    return {
        "torch_ms_per_move": statistics.median(times["torch"]),
        "simd_ms_per_move": statistics.median(times["simd"]),
        "max_abs_diff": worst,
    }

