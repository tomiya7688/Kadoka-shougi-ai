#!/usr/bin/env python3
"""スタイル発見の純粋部分 v1（標準ライブラリのみ、Issue #275）。

ラベル（正解）を使わずに、行動の記録から戦略の違い（スタイル）を区別するための規則をまとめる。
1. 行動の記録（行動ラベルの list）から頻度の分布（スタイルの特徴）を作る
2. 2つの分布の差（Jensen-Shannon 距離）を測る
3. 各記録を最も近い代表の分布へ割り当てる

使い方:
  from unsupervised_style import build_frequency_profile, style_distance, assign_styles
  vocab = ["attack", "defend", "trade"]
  profile = build_frequency_profile(["attack", "attack", "defend", "trade"], vocab)
  result = assign_styles([profile], [[1.0, 0.0, 0.0], [0.0, 1.0, 0.0]])

学習（代表の発見）、対局評価、Core への接続は含まない（依存: 学習基盤 / 対局評価 / Core。未実装）。
不正な入力は ValueError を送出する。
"""

# {
#   "責務": "行動の記録から頻度の分布を作り、分布の差を測り、最も近い代表へ割り当てる（モジュール全体）",
#   "処理": ["語彙と行動の記録を検査して頻度の分布を作る", "Jensen-Shannon 距離で分布の差を測る", "最も近い代表の番号を選ぶ"],
#   "引数": "なし（公開関数 build_frequency_profile / style_distance / assign_styles に引数を渡す）",
#   "戻り値": "なし（モジュールとして import して使う）",
#   "エラー": "不正な入力は ValueError",
#   "補足": ["標準ライブラリのみを使う", "乱数と時刻に依存しない（同じ入力なら同じ出力）", "既存ファイルは変更しない"]
# }
from __future__ import annotations

import math
from typing import Any

# 分布の合計が 1 からこの誤差以内なら有効とみなす（浮動小数の計算誤差だけを許す）。
DISTRIBUTION_TOLERANCE = 1e-9


# {
#   "責務": "語彙の形式を検査して、行動ラベルの順序付きの list として返す",
#   "処理": ["語彙が list か tuple であることを確認する", "空でないことを確認する", "各要素が空でない文字列であることを確認する", "重複が無いことを確認する"],
#   "引数": {"vocabulary": "行動ラベルの語彙（分布の並び順になる）"},
#   "戻り値": "検査済みの語彙の list",
#   "エラー": "語彙が list / tuple でない、空、非文字列・空文字の要素、重複がある場合 ValueError",
#   "補足": ["語彙の順序は分布の並び順として保持する"]
# }
def _check_vocabulary(vocabulary: Any) -> list[str]:
    # 語彙が list か tuple であることを確認する
    if not isinstance(vocabulary, (list, tuple)):
        raise ValueError(
            f"vocabulary は list である必要があります: {type(vocabulary).__name__}"
        )
    # 空の語彙は分布を作れないので拒否する
    if len(vocabulary) == 0:
        raise ValueError("vocabulary は 1 件以上必要です")
    # 各ラベルが空でない文字列で、重複しないことを確認する
    seen: set[str] = set()
    checked: list[str] = []
    for index, label in enumerate(vocabulary):
        if not isinstance(label, str) or label == "":
            raise ValueError(
                f"vocabulary[{index}] は空でない文字列である必要があります: {label!r}"
            )
        if label in seen:
            raise ValueError(f"vocabulary に重複があります: {label!r}")
        seen.add(label)
        checked.append(label)
    return checked


# {
#   "責務": "行動の記録から、語彙の順に行動ラベルの出現頻度の分布（スタイルの特徴）を作る",
#   "処理": ["語彙を検査する", "行動の記録が空でなく、全ラベルが語彙に含まれることを確認する", "語彙の順に出現数を数える", "記録の件数で割って分布にする"],
#   "引数": {"actions": "行動ラベルの list（1局や1区間の記録）", "vocabulary": "行動ラベルの語彙（分布の並び順になる）"},
#   "戻り値": "語彙と同じ長さの頻度の list（合計 1.0。出現しない行動は 0.0）",
#   "エラー": "語彙が不正、記録が list / tuple でない・空、語彙外のラベルがある場合 ValueError",
#   "補足": ["平滑化はしない（出現しない行動は 0.0 のまま）", "同じ記録と語彙なら常に同じ分布を返す"]
# }
def build_frequency_profile(actions: Any, vocabulary: Any) -> list[float]:
    # 語彙を検査し、ラベルから並び順の番号へ写す表を作る
    labels = _check_vocabulary(vocabulary)
    position = {label: i for i, label in enumerate(labels)}
    # 行動の記録が空でない list か tuple であることを確認する
    if not isinstance(actions, (list, tuple)):
        raise ValueError(
            f"actions は list である必要があります: {type(actions).__name__}"
        )
    if len(actions) == 0:
        raise ValueError(
            "actions は 1 件以上必要です（空の記録からは分布を作れません）"
        )
    # 語彙の順に出現数を数え、語彙外のラベルは拒否する
    counts = [0] * len(labels)
    for index, label in enumerate(actions):
        if not isinstance(label, str) or label not in position:
            raise ValueError(
                f"actions[{index}] は vocabulary に含まれる必要があります: {label!r}"
            )
        counts[position[label]] += 1
    # 記録の件数で割って頻度の分布にする
    total = len(actions)
    return [count / total for count in counts]


# {
#   "責務": "分布 1 つの形式を検査して、要素を float の list として返す",
#   "処理": ["list か tuple であることを確認する", "長さが期待と一致することを確認する", "各要素が有限な 0 以上の数であることを確認する", "合計が 1 に許容誤差内で一致することを確認する"],
#   "引数": {"distribution": "検査する分布", "size": "期待する要素数", "name": "エラー文に使う引数名"},
#   "戻り値": "検査済みの float の list",
#   "エラー": "形式・長さ・値・合計が不正な場合 ValueError",
#   "補足": ["bool は数として扱わない", "許容誤差は DISTRIBUTION_TOLERANCE（Issue #275 の計算誤差の吸収だけに使う）"]
# }
def _check_distribution(distribution: Any, size: int, name: str) -> list[float]:
    # list か tuple であることを確認する
    if not isinstance(distribution, (list, tuple)):
        raise ValueError(
            f"{name} は list である必要があります: {type(distribution).__name__}"
        )
    # 長さが期待と一致することを確認する
    if len(distribution) != size:
        raise ValueError(
            f"{name} の長さは {size} である必要があります: {len(distribution)}"
        )
    # 各要素が有限な 0 以上の数であることを確認する（bool は除外）
    values: list[float] = []
    for index, value in enumerate(distribution):
        if isinstance(value, bool) or not isinstance(value, (int, float)):
            raise ValueError(f"{name}[{index}] は数である必要があります: {value!r}")
        number = float(value)
        if not math.isfinite(number) or number < 0.0:
            raise ValueError(
                f"{name}[{index}] は有限な 0 以上の数である必要があります: {value!r}"
            )
        values.append(number)
    # 合計が 1 に許容誤差内で一致することを確認する
    if abs(sum(values) - 1.0) > DISTRIBUTION_TOLERANCE:
        raise ValueError(f"{name} の合計は 1 である必要があります: {sum(values)!r}")
    return values


# {
#   "責務": "分布 p から混合分布 m へのカルバック・ライブラー情報量（底 2）を求める",
#   "処理": ["p_i が 0 の要素を除外する", "p_i * log2(p_i / m_i) を足し合わせる"],
#   "引数": {"p": "検査済みの分布", "m": "検査済みの混合分布（p_i > 0 の箇所で m_i > 0）"},
#   "戻り値": "情報量（0 以上の float）",
#   "副作用": "なし",
#   "エラー": "なし（呼び出し元が検査済みの分布を渡す）",
#   "補足": ["p_i = 0 の要素は 0 に寄与する（定義どおり）"]
# }
def _kl_to_mixture(p: list[float], m: list[float]) -> float:
    # 出現しない要素は寄与 0 なので飛ばす
    total = 0.0
    for p_i, m_i in zip(p, m):
        if p_i > 0.0:
            total += p_i * math.log2(p_i / m_i)
    return total


# {
#   "責務": "2つのスタイルの特徴（頻度の分布）の差を Jensen-Shannon 距離（底 2、0 以上 1 以下）で測る",
#   "処理": ["2つの分布を検査する", "混合分布 m = (p + q) / 2 を作る", "JS ダイバージェンスを 2 つの情報量の平均として求める", "平方根を取って距離にする"],
#   "引数": {"p": "1つ目の分布", "q": "2つ目の分布（p と同じ要素数）"},
#   "戻り値": "Jensen-Shannon 距離（float、0 以上 1 以下。同一の分布なら 0.0）",
#   "副作用": "なし",
#   "エラー": "分布の形式が不正、または要素数が一致しない場合 ValueError",
#   "補足": ["対称（距離(p, q) = 距離(q, p)）", "平方根を取った値は三角不等式を満たす距離になる", "出力は丸めない（丸めると同率が増えて割り当てが変わるため）"]
# }
def style_distance(p: Any, q: Any) -> float:
    # 2つの分布を検査し、要素数が一致することを確認する
    if not isinstance(p, (list, tuple)):
        raise ValueError(f"p は list である必要があります: {type(p).__name__}")
    left = _check_distribution(p, len(p), "p")
    right = _check_distribution(q, len(left), "q")
    # 混合分布を作り、両側の情報量の平均を求める
    mixture = [(a + b) / 2.0 for a, b in zip(left, right)]
    divergence = 0.5 * _kl_to_mixture(left, mixture) + 0.5 * _kl_to_mixture(
        right, mixture
    )
    # 計算誤差で範囲から外れた値を 0 以上 1 以下に収める
    divergence = min(1.0, max(0.0, divergence))
    return math.sqrt(divergence)


# {
#   "責務": "特徴（分布）の集合の多様性を、全組の Jensen-Shannon 距離の平均として測る",
#   "処理": ["各特徴を検査して要素数をそろえる", "全ての 2 件の組（i < j）について距離を求める", "距離の平均を取る"],
#   "引数": {"profiles": "多様性を測る特徴（分布）の list"},
#   "戻り値": "平均距離（float、0 以上 1 以下）。特徴が 2 件未満なら 0.0（組が無いため）",
#   "副作用": "なし",
#   "エラー": "profiles が list / tuple でない、または特徴の形式が不正・要素数が揃わない場合 ValueError",
#   "補足": ["値は style_distance と同じ規則に従う", "同じ特徴だけなら 0.0、台が重ならない特徴同士なら 1.0 に近づく", "学習（代表の発見）には使わない純粋な指標（依存: 学習基盤は未実装）"]
# }
def trajectory_diversity(profiles: Any) -> float:
    # 特徴の list であることを確認する
    if not isinstance(profiles, (list, tuple)):
        raise ValueError(
            f"profiles は list である必要があります: {type(profiles).__name__}"
        )
    # 各特徴を検査し、要素数をそろえる（空の list は 0 件として扱う）
    checked: list[list[float]] = []
    if profiles:
        # 最初の特徴の要素数を基準にし、全件をその長さに合わせて検査する
        size = len(profiles[0]) if isinstance(profiles[0], (list, tuple)) else 0
        checked = [
            _check_distribution(p, size, f"profiles[{i}]")
            for i, p in enumerate(profiles)
        ]
    # 2 件未満は組が無いので 0.0 を返す
    if len(checked) < 2:
        return 0.0
    # 全ての組（i < j）の距離を足し、組の数で割って平均にする
    total = 0.0
    pairs = 0
    for i in range(len(checked)):
        for j in range(i + 1, len(checked)):
            total += style_distance(checked[i], checked[j])
            pairs += 1
    return total / pairs


# {
#   "責務": "各スタイルの特徴を、最も近い代表の分布へ割り当てる",
#   "処理": ["代表の分布を検査して要素数を決める", "各特徴について全代表との距離を求める", "距離が最も小さい代表の番号を選ぶ（同率は番号の小さい方）"],
#   "引数": {"profiles": "割り当てる特徴（分布）の list", "representatives": "代表の分布の list（1件以上）"},
#   "戻り値": "特徴と同じ順の list。各要素は {\"style\": 代表の番号（0 始まり）, \"distance\": 代表との距離}",
#   "副作用": "なし",
#   "エラー": "代表が空、代表や特徴の形式が不正、要素数が一致しない場合 ValueError",
#   "補足": ["特徴が空の list なら空の list を返す", "代表の番号は representatives の並び順"]
# }
def assign_styles(profiles: Any, representatives: Any) -> list[dict[str, Any]]:
    # 代表が 1 件以上の list であることを確認する
    if not isinstance(representatives, (list, tuple)) or len(representatives) == 0:
        raise ValueError("representatives は 1 件以上の list である必要があります")
    # 代表の要素数を最初の代表に合わせ、全代表を検査する
    size = (
        len(representatives[0]) if isinstance(representatives[0], (list, tuple)) else 0
    )
    reps = [
        _check_distribution(rep, size, f"representatives[{k}]")
        for k, rep in enumerate(representatives)
    ]
    # 特徴の list であることを確認する
    if not isinstance(profiles, (list, tuple)):
        raise ValueError(
            f"profiles は list である必要があります: {type(profiles).__name__}"
        )
    # 各特徴について、距離が最も小さい代表を選ぶ（同率は先に出た番号を残す）
    assigned: list[dict[str, Any]] = []
    for profile in profiles:
        best_style = 0
        best_distance = style_distance(profile, reps[0])
        for k in range(1, len(reps)):
            distance = style_distance(profile, reps[k])
            if distance < best_distance:
                best_style = k
                best_distance = distance
        assigned.append({"style": best_style, "distance": best_distance})
    return assigned


# 強さの下限（勝率）。これ未満のスタイルは保存しない（仮の値 #275。基準の対局評価の結果から後で決める）
STYLE_STRENGTH_MIN = 0.45
# 固有の対戦の割合の下限。既存の AI Pool と対戦の偏りが違うと言える最小の割合（仮の値 #275）
STYLE_UNIQUE_MATCHUP_MIN = 0.10
# データ多様性（既存の代表との分布の距離）の下限。これ未満は既存と同じ扱いとみなす（仮の値 #275）
STYLE_DATA_DIVERSITY_MIN = 0.10


# {
#   "責務": "数値 1 つが 0 以上 1 以下の有限な数であることを確かめる（判定の入力の検査）",
#   "処理": ["bool を除外し、int / float であることを確認する", "有限であることを確認する", "0 以上 1 以下であることを確認する"],
#   "引数": {"value": "検査する値", "name": "エラー文に使う引数名"},
#   "戻り値": "検査済みの float",
#   "副作用": "なし",
#   "エラー": "数でない、有限でない、範囲外の場合 ValueError",
#   "補足": ["bool は数として扱わない"]
# }
def _check_rate(value: Any, name: str) -> float:
    # bool を除外して、数であることを確認する
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ValueError(f"{name} は数である必要があります: {value!r}")
    number = float(value)
    # 有限で 0 以上 1 以下であることを確認する
    if not math.isfinite(number) or number < 0.0 or number > 1.0:
        raise ValueError(
            f"{name} は 0 以上 1 以下の有限な数である必要があります: {value!r}"
        )
    return number


# {
#   "責務": "発見したスタイルを保存する価値があるかを、3 つの指標の閾値で決める（保存の判定だけを行う純粋な規則）",
#   "処理": ["3 つの入力を検査する", "強さが STYLE_STRENGTH_MIN 以上か確かめる", "固有の対戦の割合が STYLE_UNIQUE_MATCHUP_MIN 以上か確かめる", "データ多様性が STYLE_DATA_DIVERSITY_MIN 以上か確かめる", "全て満たす時だけ保存する"],
#   "引数": {
#     "strength_rate": "対局評価で得た勝率（0 以上 1 以下）",
#     "unique_matchup_rate": "既存の AI Pool と比べて偏りが違う対戦の割合（0 以上 1 以下）",
#     "data_diversity": "既存の代表の分布との距離（style_distance の値。0 以上 1 以下）"
#   },
#   "戻り値": "{\"keep\": 保存するなら True, \"reasons\": 満たさなかった指標名の list（判定の順に並ぶ。保存する時は空）}",
#   "副作用": "なし",
#   "エラー": "いずれかの入力が数でない、有限でない、0 から 1 の範囲外の場合 ValueError",
#   "補足": ["閾値は仮の値（Issue #275）で、対局評価の結果が入るまでの既定値", "学習や対局は行わず、渡された数だけで判定する（依存: 対局評価は未実装）", "退けた案: 重み付き合計の点数（重みの根拠が無いため）、閾値を学習で決める案（依存: 学習基盤は未実装）"]
# }
def judge_style_keep(
    strength_rate: Any, unique_matchup_rate: Any, data_diversity: Any
) -> dict[str, Any]:
    # 3 つの入力を検査する
    strength = _check_rate(strength_rate, "strength_rate")
    unique = _check_rate(unique_matchup_rate, "unique_matchup_rate")
    diversity = _check_rate(data_diversity, "data_diversity")
    # 満たさなかった指標を、判定の順に集める
    reasons: list[str] = []
    if strength < STYLE_STRENGTH_MIN:
        reasons.append("strength")
    if unique < STYLE_UNIQUE_MATCHUP_MIN:
        reasons.append("unique_matchup")
    if diversity < STYLE_DATA_DIVERSITY_MIN:
        reasons.append("data_diversity")
    # 1 つも欠けていなければ保存する
    return {"keep": len(reasons) == 0, "reasons": reasons}
