"""山の上のプロペラスライム（Issue #399）の共有契約と Raw / Integrated / Full の選択規則の純粋関数。

盤面 81 マスの入力チャネル数、合法手を索引する行動次元、Raw / Integrated / Full の既定の構成、
既定の合成式と着手選択を提供する。torch・探索（#217）・評価器の実体に依存しない。
共有契約（#397 泉 / #398 ウィード と共有する feature schema と action encoding）は、この枝だけで使う最小の版である。
"""

from __future__ import annotations

import math
from typing import Dict, Mapping, Optional, Sequence, Tuple

# {
#   "責務": {"盤面の寸法": "9x9 の盤面の筋・段・マス数を固定値で持つ（解像度は縮小しない）"},
#   "補足": ["9x9 は Board-EfficientNet の解像度固定（Issue #399 の設計）"]
# }
BOARD_FILES = 9
BOARD_RANKS = 9
BOARD_SQUARES = BOARD_FILES * BOARD_RANKS

# 盤上の駒種 14（歩 香 桂 銀 金 角 飛 玉 と 成香 成桂 成銀 馬 龍）× 先後 2。
BOARD_PIECE_KINDS = 14
# 持ち駒にできる駒種 7（歩 香 桂 銀 金 角 飛）× 先後 2。
HAND_PIECE_KINDS = 7
COLORS = 2

# 入力チャネル数 = 盤上の駒の面 14 × 2 × 先後 + 持ち駒の面 7 × 2。
FEATURE_CHANNELS = BOARD_PIECE_KINDS * COLORS + HAND_PIECE_KINDS * COLORS  # 仮の値、#397 #398 と合わせる（Issue #399）

# 行動の索引。盤上の手は 出発マス × 到達マス × 成り の 2 通り、打つ手は 持ち駒の種類 × 打つマス で索引する。
BOARD_ACTION_COUNT = BOARD_SQUARES * BOARD_SQUARES * 2
DROP_ACTION_COUNT = HAND_PIECE_KINDS * BOARD_SQUARES
ACTION_DIM = BOARD_ACTION_COUNT + DROP_ACTION_COUNT  # 行動次元の上限（この値未満の整数が索引）。仮の値、#397 #398 と合わせる（Issue #399）

# Raw / Integrated / Full の名前と、それぞれが使う構成要素。
# 仮の値、既定の構成（Issue #399）。Full は探索の値を外から受け取り、探索（#217）には依存しない。
MODE_COMPONENTS: Dict[str, Tuple[str, ...]] = {
    "raw": ("network",),
    "integrated": ("network", "evaluator"),
    "full": ("network", "evaluator", "search"),
}

# Integrated の合成で、推論の値に掛ける重み。残りを既存評価器の値に掛ける。仮の値、Issue #399
INTEGRATED_NETWORK_WEIGHT = 0.5
# Full で、Integrated の値と探索の値を合わせる重み。仮の値、Issue #399
FULL_SEARCH_WEIGHT = 0.5


# {
#   "責務": {"encode_board_action": "盤上の手（出発マス・到達マス・成り）を行動の索引に写す"},
#   "処理": ["マスの範囲と出発と到達の不一致を検査する", "出発 × 到達 × 成りの 2 通りの番号を作る"],
#   "引数": {"from_sq": "出発マス 0〜80", "to_sq": "到達マス 0〜80（出発と異なる）", "promote": "成るなら True"},
#   "戻り値": {"index": "行動の索引 0〜BOARD_ACTION_COUNT-1"},
#   "エラー": {"ValueError": "マスが範囲外、または出発と到達が同じ"}
# }
def encode_board_action(from_sq: int, to_sq: int, promote: bool) -> int:
    if not (0 <= from_sq < BOARD_SQUARES and 0 <= to_sq < BOARD_SQUARES):
        raise ValueError(f"マスは 0〜{BOARD_SQUARES - 1} の範囲です: {from_sq}, {to_sq}")
    if from_sq == to_sq:
        raise ValueError(f"出発と到達が同じです: {from_sq}")
    return (from_sq * BOARD_SQUARES + to_sq) * 2 + (1 if promote else 0)


# {
#   "責務": {"encode_drop_action": "打つ手（持ち駒の種類・打つマス）を行動の索引に写す"},
#   "処理": ["持ち駒の種類とマスの範囲を検査する", "盤上の手の索引の後ろに、種類 × マスの番号を続ける"],
#   "引数": {"hand_index": "持ち駒の種類 0〜6（歩 香 桂 銀 金 角 飛 の順）", "to_sq": "打つマス 0〜80"},
#   "戻り値": {"index": "行動の索引 BOARD_ACTION_COUNT 以上 ACTION_DIM 未満"},
#   "エラー": {"ValueError": "持ち駒の種類かマスが範囲外"}
# }
def encode_drop_action(hand_index: int, to_sq: int) -> int:
    if not (0 <= hand_index < HAND_PIECE_KINDS):
        raise ValueError(f"持ち駒の種類は 0〜{HAND_PIECE_KINDS - 1} の範囲です: {hand_index}")
    if not (0 <= to_sq < BOARD_SQUARES):
        raise ValueError(f"マスは 0〜{BOARD_SQUARES - 1} の範囲です: {to_sq}")
    return BOARD_ACTION_COUNT + hand_index * BOARD_SQUARES + to_sq


# {
#   "責務": {"feature_shape": "入力の面 (C, H, W) を返す。Board-EfficientNet の入力形状（Issue #399）"},
#   "処理": ["入力チャネル数と 9x9 を並べる"],
#   "引数": {},
#   "戻り値": {"shape": "(FEATURE_CHANNELS, 9, 9)"}
# }
def feature_shape() -> Tuple[int, int, int]:
    return (FEATURE_CHANNELS, BOARD_FILES, BOARD_RANKS)


# {
#   "責務": {"mode_components": "Raw / Integrated / Full の構成要素を返す"},
#   "処理": ["名前を小文字にして既定表から引く", "未知の名前は拒否する"],
#   "引数": {"mode": "raw / integrated / full"},
#   "戻り値": {"components": "構成要素の名前の組（network / evaluator / search）"},
#   "エラー": {"ValueError": "未知の名前"}
# }
def mode_components(mode: str) -> Tuple[str, ...]:
    key = mode.lower()
    if key not in MODE_COMPONENTS:
        raise ValueError(f"未知のモードです: {mode}（{tuple(MODE_COMPONENTS)}）")
    return MODE_COMPONENTS[key]


# {
#   "責務": {"integrated_score": "推論の値と既存評価器の値を重み付きで合成する（Integrated の式）"},
#   "処理": ["両方が有限の数か検査する", "重みで二つを按分する"],
#   "引数": {"network_value": "推論の価値（呼び出し側で評価器と同じ尺度に正規化済み）", "evaluator_score": "既存評価器の値（同じ尺度）", "weight": "推論に掛ける重み 0〜1"},
#   "戻り値": {"score": "合成値"},
#   "エラー": {"ValueError": "値が有限でない、または重みが 0〜1 の外"},
#   "補足": ["両者の尺度が違うと合成は意味を失うため、正規化は呼び出し側の責務"]
# }
def integrated_score(network_value: float, evaluator_score: float, weight: float = INTEGRATED_NETWORK_WEIGHT) -> float:
    if not (math.isfinite(network_value) and math.isfinite(evaluator_score)):
        raise ValueError("推論の値と評価器の値は有限である必要があります")
    if not (0.0 <= weight <= 1.0):
        raise ValueError(f"重みは 0〜1 の範囲です: {weight}")
    return weight * network_value + (1.0 - weight) * evaluator_score


# {
#   "責務": {"select_action": "モードの規則で合法手から一手を選ぶ（同点は行動の索引が小さい手）"},
#   "処理": ["候補が空・索引の重複を拒否する", "Raw は推論の値、Integrated は合成値、Full は合成値と探索の値の合成で点を付ける", "点が最大の手を選び、同点は索引が小さい手にする"],
#   "引数": {
#     "mode": "raw / integrated / full",
#     "candidates": "(行動の索引, 推論の値, 評価器の値) の列。合法手だけを渡す",
#     "search_scores": "Full の時だけ必須。行動の索引から探索の値への写像"
#   },
#   "戻り値": {"index": "選んだ手の行動の索引"},
#   "エラー": {"ValueError": "候補が空、索引が重複、探索の値が無い（Full）、未知のモード"}
# }
def select_action(
    mode: str,
    candidates: Sequence[Tuple[int, float, float]],
    search_scores: Optional[Mapping[int, float]] = None,
) -> int:
    components = mode_components(mode)
    if not candidates:
        raise ValueError("合法手の候補が空です")
    indices = [c[0] for c in candidates]
    if len(set(indices)) != len(indices):
        raise ValueError("行動の索引が重複しています")
    if "search" in components and search_scores is None:
        raise ValueError("Full には探索の値が必要です")

    best_index = None
    best_score = -math.inf
    for index, network_value, evaluator_score in candidates:
        if components == ("network",):
            score = network_value
        elif "search" not in components:
            score = integrated_score(network_value, evaluator_score)
        else:
            if index not in search_scores:
                raise ValueError(f"探索の値がありません: {index}")
            blended = integrated_score(network_value, evaluator_score)
            score = (1.0 - FULL_SEARCH_WEIGHT) * blended + FULL_SEARCH_WEIGHT * float(search_scores[index])
        if best_index is None or score > best_score or (score == best_score and index < best_index):
            best_index = index
            best_score = score
    return int(best_index)
