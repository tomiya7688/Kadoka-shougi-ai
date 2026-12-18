# 検査群（評価専用）: 反事実ペア・未見（OOD・手続き生成）局面・稀な規則の網羅を作って測る。
# 正解（合法・違法）は審判だけが決める。局面の編集は盤面の駒の追加・除去だけで、規則は書かない。
# 学習には使わない（評価の入力専用）。

from __future__ import annotations

from typing import Dict, List, Tuple

from .env import EvalOracle
from .evaluate import category_of
from .model import TadashiPolicy, sample_actions
from .observation import encode_observation
from .vocab import ACTION_COUNT, index_to_usi, square_name, usi_to_index

# 駒の文字（先手は大文字）。手続き生成の材料（規則は含まない）
PIECE_LETTERS = "PLNSGBRPLNSGBR"
# 反事実の編集種類の一覧（局面に1手の編集を加える）
EDIT_KINDS = ("add_own_pawn_same_file", "add_opponent_piece", "remove_own_piece", "add_hand_piece")


# {
#   "責務": {"parse_squares": "SFEN の盤面を、升ごとの文字（空は空文字）の配列にする"},
#   "処理": ["段を / で区切る", "数字は空升として数える", "升の文字を並べる"],
#   "引数": {"board": "SFEN の盤面部"},
#   "戻り値": {"cells": "81 要素の文字列（空升は空文字、成駒は +X の形）"}
# }
def parse_squares(board: str) -> List[str]:
    cells: List[str] = []
    prefix = ""
    for char in board:
        if char == "/":
            continue
        if char == "+":
            prefix = "+"
            continue
        if char.isdigit():
            cells.extend([""] * int(char))
            continue
        cells.append(prefix + char)
        prefix = ""
    return cells


# {
#   "責務": {"join_board": "升ごとの文字の配列から SFEN の盤面部を作る"},
#   "処理": ["9 升ごとに段を区切る", "空升の連続を数字にする", "成駒の + を前に付ける"],
#   "引数": {"cells": "81 要素の文字列（空は空文字）"},
#   "戻り値": {"board": "SFEN の盤面部"}
# }
def join_board(cells: List[str]) -> str:
    rows = []
    for r in range(9):
        row = ""
        empty = 0
        for cell in cells[r * 9:(r + 1) * 9]:
            if cell == "":
                empty += 1
                continue
            if empty:
                row += str(empty)
                empty = 0
            row += cell
        if empty:
            row += str(empty)
        rows.append(row)
    return "/".join(rows)


# {
#   "責務": {"with_edit": "局面に1つの編集（駒の追加・除去・持ち駒の追加）を加えた SFEN を作る"},
#   "処理": ["盤面と持ち駒を取り出す", "編集の種類に応じて升か持ち駒を変える", "SFEN に組み直す"],
#   "引数": {"sfen": "元の局面", "kind": "編集の種類（EDIT_KINDS）", "target": "編集する升の番号（盤上の編集で使う）", "piece": "追加する駒の文字", "rng": "乱数生成器"},
#   "戻り値": {"sfen": "編集後の局面。編集できない時は空文字"}
# }
def with_edit(sfen: str, kind: str, target: int, piece: str, rng) -> str:
    board, side, hands, ply = sfen.split(" ")
    cells = parse_squares(board)
    if kind == "add_own_pawn_same_file":
        # 対象升と同じ筋の空升へ、手番側の歩を1枚置く（筋の規則は書かず、編集の形だけを作る）
        file_index = target % 9
        empties = [i for i in range(81) if i % 9 == file_index and cells[i] == ""]
        if not empties:
            return ""
        cells[rng.choice(empties)] = "P" if side == "b" else "p"
    elif kind == "add_opponent_piece":
        empties = [i for i in range(81) if cells[i] == ""]
        if not empties:
            return ""
        cells[rng.choice(empties)] = piece
    elif kind == "remove_own_piece":
        own = [i for i in range(81) if cells[i] and (cells[i].isupper() == (side == "b")) and cells[i].lstrip("+").upper() != "K"]
        if not own:
            return ""
        cells[rng.choice(own)] = ""
    elif kind == "add_hand_piece":
        hands = hands if hands != "-" else ""
        hands = hands + ("P" if side == "b" else "p")
    else:
        raise ValueError(f"編集の種類が未知です: {kind}")
    return f"{join_board(cells)} {side} {hands or '-'} {ply}"


# {
#   "責務": {"counterfactual_pairs": "同じ指し手について、局面の1編集で合法・違法が反転する組を審判の応答から集める"},
#   "処理": ["局面の合法手を取り、候補の指し手とする", "乱数で編集を1つ選んで局面を作る", "両方の局面で審判に問う（LIST は環境側の評価専用）", "合否が異なる組だけを残す"],
#   "引数": {"oracle": "評価専用の審判", "positions": "元の局面", "per_position": "1局面から作る候補の数", "rng": "乱数生成器"},
#   "戻り値": {"pairs": "辞書の列（base・edited・usi・kind・base_label・edited_label）"}
# }
def counterfactual_pairs(oracle: EvalOracle, positions: List[str], per_position: int, rng) -> List[Dict[str, object]]:
    pairs: List[Dict[str, object]] = []
    for sfen in positions:
        legal = sorted(oracle.legal_moves(sfen))
        if not legal:
            continue
        for _ in range(per_position):
            # 候補は合法手か、行動語彙からの無作為（違法が多い）のどちらか。両方向の反転を集める
            if rng.random() < 0.5:
                usi = rng.choice(legal)
            else:
                usi = index_to_usi(rng.randrange(ACTION_COUNT))
            kind = rng.choice(EDIT_KINDS)
            target = usi_to_index(usi) // 2 % 81
            piece = rng.choice("PLNSGBR")
            edited = with_edit(sfen, kind, target, piece, rng)
            if not edited:
                continue
            try:
                edited_legal = oracle.legal_moves(edited)
            except RuntimeError:
                continue
            base_label = 1 if usi in legal else 0
            edited_label = 1 if usi in edited_legal else 0
            if edited_label == base_label:
                continue
            pairs.append({"base": sfen, "edited": edited, "usi": usi, "kind": kind, "base_label": base_label, "edited_label": edited_label})
    return pairs


# {
#   "責務": {"flip_accuracy": "反事実ペアで、モデルが合否の反転を正しく言えた割合を返す"},
#   "処理": ["各ペアの両局面で、その指し手が上位K に入るかを判定する", "予測の反転が正解の反転と一致したペアを数える", "ペアが無ければ 0 を返す"],
#   "引数": {"device": "learning_core の Device", "model": "方策モデル", "pairs": "counterfactual_pairs の結果", "topk": "予測の上位K"},
#   "戻り値": {"metrics": "pairs・flip_correct・flip_accuracy・base_accuracy・edited_accuracy"}
# }
def flip_accuracy(device, model: TadashiPolicy, pairs: List[Dict[str, object]], topk: int) -> Dict[str, object]:
    torch = device.torch
    if not pairs:
        return {"pairs": 0, "flip_correct": 0, "flip_accuracy": 0.0, "base_accuracy": 0.0, "edited_accuracy": 0.0}

    def predicted_legal(sfen: str, usi: str) -> int:
        obs = torch.tensor(encode_observation(sfen), dtype=torch.float32, device=device.torch_device)
        with torch.no_grad():
            logits = model(obs.unsqueeze(0)).squeeze(0)
        top = set(int(a) for a in torch.topk(logits, topk).indices.tolist())
        return 1 if usi_to_index(usi) in top else 0

    flips = 0
    base_ok = 0
    edited_ok = 0
    for pair in pairs:
        pb = predicted_legal(pair["base"], pair["usi"])
        pe = predicted_legal(pair["edited"], pair["usi"])
        base_ok += int(pb == pair["base_label"])
        edited_ok += int(pe == pair["edited_label"])
        flips += int((pb != pe) and (pb == pair["base_label"]) and (pe == pair["edited_label"]))
    n = len(pairs)
    return {
        "pairs": n,
        "flip_correct": flips,
        "flip_accuracy": flips / n,
        "base_accuracy": base_ok / n,
        "edited_accuracy": edited_ok / n,
    }


# {
#   "責務": {"synthetic_positions": "駒数の少ない・多い盤面を手続きで作り、合法手が1つ以上ある局面だけを返す（OOD・手続き生成）"},
#   "処理": ["両玉を置く", "乱数で駒を指定の範囲の数だけ置く", "SFEN にする", "審判の LIST が ERR でなく合法手を持つ局面だけ残す"],
#   "引数": {"oracle": "評価専用の審判", "count": "作る局面数", "rng": "乱数生成器", "min_pieces": "盤上の駒数の下限", "max_pieces": "盤上の駒数の上限"},
#   "戻り値": {"positions": "SFEN の列"},
#   "補足": ["駒の置き方に規則は書かない（玉以外は無作為）", "作れない局面は捨てるため、件数が足りない時は試行上限で止まる"]
# }
def synthetic_positions(oracle: EvalOracle, count: int, rng, min_pieces: int, max_pieces: int, attempts_limit: int = 2000) -> List[str]:
    positions: List[str] = []
    attempts = 0
    while len(positions) < count and attempts < attempts_limit:
        attempts += 1
        cells = [""] * 81
        king_squares = rng.sample(range(81), 2)
        cells[king_squares[0]] = "K"
        cells[king_squares[1]] = "k"
        pieces = rng.randint(min_pieces, max_pieces)
        for _ in range(pieces):
            empties = [i for i in range(81) if cells[i] == ""]
            letter = rng.choice(PIECE_LETTERS)
            if rng.random() < 0.5:
                letter = letter.lower()
            cells[rng.choice(empties)] = letter
        side = rng.choice(["b", "w"])
        sfen = f"{join_board(cells)} {side} - 1"
        try:
            legal = oracle.legal_moves(sfen)
        except RuntimeError:
            continue
        if legal:
            positions.append(sfen)
    return positions


# {
#   "責務": {"rule_coverage": "合法手の種類ごとに、少なくとも1つ合法手を持つ局面の割合を返す（稀な規則の網羅の最小版）"},
#   "処理": ["局面ごとに合法手を種類（move・promotion・drop）に分ける", "種類ごとに出現した局面の数を数える", "割合にする"],
#   "引数": {"oracle": "評価専用の審判", "positions": "局面の列"},
#   "戻り値": {"coverage": "種類ごとの {positions_with, fraction, legal_instances}"}
# }
def rule_coverage(oracle: EvalOracle, positions: List[str]) -> Dict[str, Dict[str, float]]:
    names = ("move", "promotion", "drop")
    with_count = {name: 0 for name in names}
    instances = {name: 0 for name in names}
    for sfen in positions:
        found = {name: 0 for name in names}
        for usi in oracle.legal_moves(sfen):
            found[category_of(usi)] += 1
        for name in names:
            instances[name] += found[name]
            with_count[name] += int(found[name] > 0)
    n = max(len(positions), 1)
    return {name: {"positions_with": with_count[name], "fraction": with_count[name] / n, "legal_instances": instances[name]} for name in names}
