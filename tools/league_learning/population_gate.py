#!/usr/bin/env python3
"""相手 population 別の勝率から、最も弱い相手層での退行を判定する純粋ロジック。対局や学習は起動しない。"""

from __future__ import annotations

from fractions import Fraction

# 判定結果の値。退行があれば reject、退行は無いが局数が足りない相手層があれば undetermined、それ以外は pass。
DECISION_PASS = "pass"
DECISION_REJECT = "reject"
DECISION_UNDETERMINED = "undetermined"


# {
#   "責務": {"PopulationGateError": "入力の不備や判定不能を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"PopulationGateError": "配分・統計・判定の入力が不正なとき送出される"}
# }
class PopulationGateError(Exception):
    pass


# {
#   "責務": {"_is_int": "値が bool を除く整数かを判定する"},
#   "処理": ["bool を除外してから int か検査する"],
#   "引数": {"value": "検査する値"},
#   "戻り値": {"is_int": "bool を除く整数なら True"},
#   "補足": ["bool は int の下位型なので、先に除外する"]
# }
def _is_int(value: object) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


# {
#   "責務": {"allocate_quota": "全体の局数を、重みの比に従って整数の配分に分ける（最大剰余法）"},
#   "処理": ["total と重みを検査する", "重みの比で基本配分を切り捨てて求める", "残りを小数部分の大きい順、同じなら名前順に1つずつ配る"],
#   "引数": {"total": "配分する局数（0 以上の整数）", "weights": "配分先の名前から重み（1 以上の整数）への辞書"},
#   "戻り値": {"quota": "重みの辞書と同じ順の、配分先の名前から局数（整数）への辞書。合計は total に一致する"},
#   "副作用": ["なし"],
#   "エラー": {"PopulationGateError": "total が 0 以上の整数でない、重みが空、名前が空文字、重みが 1 以上の整数でないとき"},
#   "補足": ["同じ入力には常に同じ配分を返す。配分先の名前は、データ生成の相手（自己対局・旧世代・異種対戦など）を想定する"]
# }
def allocate_quota(total: int, weights: dict[str, int]) -> dict[str, int]:
    if not _is_int(total) or total < 0:
        raise PopulationGateError("total は 0 以上の整数で指定してください")
    if not weights:
        raise PopulationGateError("weights は 1 件以上指定してください")
    for name, weight in weights.items():
        if not isinstance(name, str) or not name:
            raise PopulationGateError("配分先の名前は空でない文字列で指定してください")
        if not _is_int(weight) or weight < 1:
            raise PopulationGateError(f"重み {name} は 1 以上の整数で指定してください")
    weight_sum = sum(weights.values())
    # 基本配分は切り捨てで求め、足りない分は剰余の大きい順に配る。
    base = {name: total * weight // weight_sum for name, weight in weights.items()}
    rest = total - sum(base.values())
    order = sorted(weights, key=lambda name: (-((total * weights[name]) % weight_sum), name))
    for name in order[:rest]:
        base[name] += 1
    return {name: base[name] for name in weights}


# {
#   "責務": {"population_rate": "1 つの相手層の統計から、勝率を誤差の無い有理数として求める"},
#   "処理": ["games が 1 以上の整数か検査する", "a_win が 0 以上 games 以下の整数か検査する", "a_win / games を返す"],
#   "引数": {"stat": "games（局数）と a_win（勝ち数）を持つ辞書"},
#   "戻り値": {"rate": "勝率（Fraction）"},
#   "副作用": ["なし"],
#   "エラー": {"PopulationGateError": "項目が無い、整数でない、または範囲外のとき"}
# }
def population_rate(stat: dict) -> Fraction:
    if not isinstance(stat, dict) or "games" not in stat or "a_win" not in stat:
        raise PopulationGateError("相手層の統計は games と a_win を持つ辞書で指定してください")
    games = stat["games"]
    a_win = stat["a_win"]
    if not _is_int(games) or games < 1:
        raise PopulationGateError("games は 1 以上の整数で指定してください")
    if not _is_int(a_win) or a_win < 0 or a_win > games:
        raise PopulationGateError("a_win は 0 以上 games 以下の整数で指定してください")
    return Fraction(a_win, games)


# {
#   "責務": {"judge_population_gate": "学習前後の相手層別勝率を比べ、最も弱い相手層で退行が許容幅を超えたかを判定する"},
#   "処理": ["min_games と max_drop を検査する", "before と after の相手層名が一致するか検査する", "両方とも min_games 以上の相手層について、勝率の低下（before - after）を求める", "低下が max_drop を超える相手層を退行とする（超えない場合は退行としない）", "退行があれば reject、局数不足の相手層があれば undetermined、それ以外は pass にする"],
#   "引数": {"min_games": "判定に必要な相手層ごとの最少局数（1 以上の整数）", "max_drop": "許容する勝率の低下の上限（0 以上 1 以下の有理数）", "before": "学習前の、相手層名から統計への辞書", "after": "学習後の、相手層名から統計への辞書"},
#   "戻り値": {"result": "decision（pass・reject・undetermined）、worst_population（低下が最大の相手層、判定できた層が無ければ None）、worst_drop（その低下、無ければ None）、regressed（退行した相手層名の一覧）、undetermined（局数不足の相手層名の一覧）、min_games、max_drop"},
#   "副作用": ["なし"],
#   "エラー": {"PopulationGateError": "min_games・max_drop が不正、相手層名が一致しない、または統計が不正なとき"},
#   "補足": ["退行は勝率の点推定で判定する。採用の改善判定（adoption_gate.py）とは別に、採用を止める拒否権として使う", "max_drop と min_games の値は、既存の判定規模に合わせた提案値であり、実測後に見直す（#304）"]
# }
def judge_population_gate(
    min_games: int,
    max_drop: Fraction,
    before: dict[str, dict],
    after: dict[str, dict],
) -> dict:
    if not _is_int(min_games) or min_games < 1:
        raise PopulationGateError("min_games は 1 以上の整数で指定してください")
    if not isinstance(max_drop, (int, Fraction)) or isinstance(max_drop, bool):
        raise PopulationGateError("max_drop は有理数で指定してください")
    if max_drop < 0 or max_drop > 1:
        raise PopulationGateError("max_drop は 0 以上 1 以下で指定してください")
    if not before or set(before) != set(after):
        raise PopulationGateError("before と after の相手層名は一致し、1 件以上必要です")

    regressed: list[str] = []
    undetermined: list[str] = []
    worst_population = None
    worst_drop = None
    # 名前順に見ることで、同じ低下の相手層があっても結果が入力の順序に依存しないようにする。
    for name in sorted(before):
        before_stat = before[name]
        after_stat = after[name]
        before_rate = population_rate(before_stat)
        after_rate = population_rate(after_stat)
        if before_stat["games"] < min_games or after_stat["games"] < min_games:
            undetermined.append(name)
            continue
        drop = before_rate - after_rate
        if worst_drop is None or drop > worst_drop:
            worst_population = name
            worst_drop = drop
        if drop > max_drop:
            regressed.append(name)

    if regressed:
        decision = DECISION_REJECT
    elif undetermined:
        decision = DECISION_UNDETERMINED
    else:
        decision = DECISION_PASS
    return {
        "decision": decision,
        "worst_population": worst_population,
        "worst_drop": worst_drop,
        "regressed": regressed,
        "undetermined": undetermined,
        "min_games": min_games,
        "max_drop": Fraction(max_drop),
    }
