#!/usr/bin/env python3
"""「まだない世界」の計測（同一 compute の勝率、推論遅延、探索効率、校正、相手群ごとの最低勝率）を純粋関数で求める。"""

from __future__ import annotations

import math

# 校正（ECE）の区間数。仮の値 #301（本文に値が無い）。
ECE_BINS = 10  # 仮の値 #301


# {
#   "責務": {"BenchmarkError": "計測入力の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"BenchmarkError": "入力が空、数でない、範囲外のとき送出される"}
# }
class BenchmarkError(ValueError):
    pass


# {
#   "責務": {"win_rate": "対局結果から勝率を求める（引き分けは 0.5 勝として数える）"},
#   "処理": ["結果が win・loss・draw のいずれかか検査する", "勝ち・引き分けの重みを集計する", "局数で割る"],
#   "引数": {"results": "\"win\"・\"loss\"・\"draw\" の配列"},
#   "戻り値": {"rate": "0 以上 1 以下の勝率"},
#   "エラー": {"BenchmarkError": "結果が空、または未知の結果を含むとき送出される"}
# }
def win_rate(results) -> float:
    if not isinstance(results, list) or not results:
        raise BenchmarkError("対局結果が空でない配列ではありません")
    score = 0.0
    for result in results:
        if result == "win":
            score += 1.0
        elif result == "draw":
            score += 0.5
        elif result != "loss":
            raise BenchmarkError(f"未知の対局結果です: {result}")
    return score / len(results)


# {
#   "責務": {"latency_stats": "推論遅延（ms）の平均・p50・p95 を求める"},
#   "処理": ["値が空でなく、有限の 0 以上の数か検査する", "平均を求める", "最近順位法で p50・p95 を求める"],
#   "引数": {"latencies_ms": "推論 1 回ごとの遅延（ms）の配列"},
#   "戻り値": {"stats": "mean・p50・p95 を持つ辞書"},
#   "エラー": {"BenchmarkError": "空、数でない、負の値を含むとき送出される"}
# }
def latency_stats(latencies_ms) -> dict:
    if not isinstance(latencies_ms, list) or not latencies_ms:
        raise BenchmarkError("遅延の値が空でない配列ではありません")
    for value in latencies_ms:
        if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value) or value < 0:
            raise BenchmarkError(f"遅延が 0 以上の有限な数ではありません: {value}")
    ordered = sorted(latencies_ms)

    def nearest_rank(q: float) -> float:
        rank = max(1, math.ceil(q * len(ordered)))
        return float(ordered[rank - 1])

    return {
        "mean": sum(ordered) / len(ordered),
        "p50": nearest_rank(0.50),
        "p95": nearest_rank(0.95),
    }


# {
#   "責務": {"search_efficiency": "探索量 1000 ノードあたりの勝率を求める（同一 compute で比べるための指標）"},
#   "処理": ["勝率を求める", "探索ノード数の平均が正か検査する", "勝率を平均ノード数の千分の一で割る"],
#   "引数": {"results": "対局結果の配列", "mean_nodes": "1 手あたりの平均探索ノード数"},
#   "戻り値": {"efficiency": "1000 ノードあたりの勝率"},
#   "エラー": {"BenchmarkError": "結果が不正、または平均ノード数が正の有限数でないとき送出される"}
# }
def search_efficiency(results, mean_nodes) -> float:
    rate = win_rate(results)
    if isinstance(mean_nodes, bool) or not isinstance(mean_nodes, (int, float)) or not math.isfinite(mean_nodes) or mean_nodes <= 0:
        raise BenchmarkError("平均探索ノード数が正の有限数ではありません")
    return rate / (mean_nodes / 1000.0)


# {
#   "責務": {"calibration_ece": "予測勝率と実際の結果の差（期待校正誤差）を求める"},
#   "処理": ["予測値が 0 以上 1 以下の有限数か検査する", "結果が 0 か 1 か検査する", "予測値を等間隔の区間に分ける", "区間ごとに|平均予測 - 実勝率|を局数で重みづけして足す"],
#   "引数": {"pairs": "(予測勝率, 結果 0 または 1) の配列"},
#   "戻り値": {"ece": "0 以上 1 以下の期待校正誤差"},
#   "エラー": {"BenchmarkError": "空、または予測・結果が不正なとき送出される"}
# }
def calibration_ece(pairs) -> float:
    if not isinstance(pairs, list) or not pairs:
        raise BenchmarkError("校正の入力が空でない配列ではありません")
    bins: list[list[tuple[float, int]]] = [[] for _ in range(ECE_BINS)]
    for pair in pairs:
        if not isinstance(pair, (list, tuple)) or len(pair) != 2:
            raise BenchmarkError("校正の入力は (予測, 結果) の組ではありません")
        predicted, outcome = pair
        if isinstance(predicted, bool) or not isinstance(predicted, (int, float)) or not math.isfinite(predicted) or not 0 <= predicted <= 1:
            raise BenchmarkError(f"予測勝率が 0 以上 1 以下の数ではありません: {predicted}")
        if outcome not in (0, 1) or isinstance(outcome, bool):
            raise BenchmarkError(f"結果は 0 か 1 でなければなりません: {outcome}")
        index = min(int(predicted * ECE_BINS), ECE_BINS - 1)
        bins[index].append((float(predicted), int(outcome)))
    total = len(pairs)
    error = 0.0
    for items in bins:
        if not items:
            continue
        mean_pred = sum(p for p, _ in items) / len(items)
        mean_out = sum(o for _, o in items) / len(items)
        error += (len(items) / total) * abs(mean_pred - mean_out)
    return error


# {
#   "責務": {"worst_group_win_rate": "相手群ごとの勝率のうち最低のものを求める（held-out への頑健性の指標）"},
#   "処理": ["群ごとに勝率を求める", "最低の勝率と、その群の名前を選ぶ"],
#   "引数": {"groups": "群名から対局結果の配列への辞書"},
#   "戻り値": {"worst": "最低の勝率と群名を持つ辞書"},
#   "エラー": {"BenchmarkError": "群が空、または群の結果が不正なとき送出される"}
# }
def worst_group_win_rate(groups) -> dict:
    if not isinstance(groups, dict) or not groups:
        raise BenchmarkError("相手群の結果が空でない辞書ではありません")
    rates = {name: win_rate(results) for name, results in groups.items()}
    name = min(sorted(rates), key=lambda key: rates[key])
    return {"group": name, "win_rate": rates[name]}
