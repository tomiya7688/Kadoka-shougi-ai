# 行動語彙（action vocabulary）: 盤上の移動と駒打ちを、モデルが提案する番号へ対応させる。
# 番号の意味（どの移動が合法か）は含まない。番号から USI 文字列への変換だけを行う。

from __future__ import annotations

# 盤面の段の順（SFEN の行順と同じ a→i）と筋の順（SFEN の列順と同じ 9→1）
RANKS = "abcdefghi"
FILES = "987654321"
SQUARES = 81

# 持ち駒として打てる駒種（SFEN の表記）
DROP_PIECES = "PLNSGBR"

# 盤上の移動: (from, to, 成り) の組。from == to の組も含める（合法性は審判が決める）
MOVE_ACTIONS = SQUARES * SQUARES * 2
# 駒打ち: (駒種, to) の組
DROP_ACTIONS = len(DROP_PIECES) * SQUARES
ACTION_COUNT = MOVE_ACTIONS + DROP_ACTIONS


# {
#   "責務": {"square_name": "盤上の番号を USI の升の表記へ変換する"},
#   "処理": ["段の文字を選ぶ", "筋の数字を選ぶ", "連結して返す"],
#   "引数": {"index": "0〜80 の升番号（SFEN の並び順）"},
#   "戻り値": {"name": "USI の升の表記（例: 7g）"},
#   "エラー": {"範囲外": "index が 0〜80 以外なら ValueError"}
# }
def square_name(index: int) -> str:
    # 段は index を9で割った商、筋は余りで決まる
    if not 0 <= index < SQUARES:
        raise ValueError(f"升番号が範囲外です: {index}")
    rank = RANKS[index // 9]
    file = FILES[index % 9]
    return f"{file}{rank}"


# {
#   "責務": {"square_index": "USI の升の表記を盤上の番号へ変換する"},
#   "処理": ["筋の数字を読む", "段の文字を読む", "SFEN の並び順の番号にする"],
#   "引数": {"name": "USI の升の表記（例: 7g）"},
#   "戻り値": {"index": "0〜80 の升番号"},
#   "エラー": {"不正な升": "表記が2文字でない・範囲外なら ValueError"}
# }
def square_index(name: str) -> int:
    # 表記が「筋1字＋段1字」の形で、どちらも盤の範囲内であることを確かめる
    if len(name) != 2 or name[0] not in "123456789" or name[1] not in RANKS:
        raise ValueError(f"升の表記が不正です: {name}")
    return RANKS.index(name[1]) * 9 + FILES.index(name[0])


# {
#   "責務": {"index_to_usi": "行動番号を USI の指し手文字列へ変換する"},
#   "処理": ["駒打ちの範囲か移動の範囲かを判定する", "移動なら from・to・成りを取り出す", "USI の表記にする"],
#   "引数": {"action": "0〜ACTION_COUNT-1 の行動番号"},
#   "戻り値": {"usi": "USI の指し手（例: 7g7f・7g7f+・P*5e）"},
#   "エラー": {"範囲外": "action が範囲外なら ValueError"}
# }
def index_to_usi(action: int) -> str:
    # 駒打ちは移動の番号より後ろに並べる
    if not 0 <= action < ACTION_COUNT:
        raise ValueError(f"行動番号が範囲外です: {action}")
    if action >= MOVE_ACTIONS:
        drop = action - MOVE_ACTIONS
        piece = DROP_PIECES[drop // SQUARES]
        return f"{piece}*{square_name(drop % SQUARES)}"
    # 移動は (from * 81 + to) * 2 + 成りの順に並べてある
    promote = action % 2
    pair = action // 2
    text = square_name(pair // SQUARES) + square_name(pair % SQUARES)
    return text + ("+" if promote else "")


# {
#   "責務": {"usi_to_index": "USI の指し手文字列を行動番号へ変換する"},
#   "処理": ["末尾の成りを取り除く", "駒打ちか移動かを判定する", "語彙の番号へ変換する"],
#   "引数": {"usi": "USI の指し手（例: 7g7f・P*5e）"},
#   "戻り値": {"action": "行動番号"},
#   "エラー": {"不正な指し手": "語彙に無い表記なら ValueError"}
# }
def usi_to_index(usi: str) -> int:
    # 駒打ちは「駒種*升」の形のみ受け付ける
    if len(usi) == 4 and usi[1] == "*" and usi[0] in DROP_PIECES:
        drop_piece = DROP_PIECES.index(usi[0])
        return MOVE_ACTIONS + drop_piece * SQUARES + square_index(usi[2:])
    if len(usi) not in (4, 5):
        raise ValueError(f"指し手の表記が不正です: {usi}")
    promote = 1 if len(usi) == 5 else 0
    if len(usi) == 5 and usi[4] != "+":
        raise ValueError(f"指し手の表記が不正です: {usi}")
    source = square_index(usi[0:2])
    target = square_index(usi[2:4])
    return (source * SQUARES + target) * 2 + promote
