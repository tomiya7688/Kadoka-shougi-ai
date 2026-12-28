"""棋譜の手 (MoveEvent) を音 (NoteEvent) へ写す決定的な Sonifier（標準ライブラリのみ）。"""

# {
#   "責務": "MoveEvent schema v1、SonifierPreset、手から音への決定的な写像を提供する（モジュール全体）",
#   "処理": ["手の形式を検査する", "preset に従い整数演算だけで音へ写す"],
#   "引数": "なし",
#   "戻り値": "なし（import して使う）",
#   "エラー": "不正な入力は ValueError",
#   "補足": ["合法性は呼び出し側の将棋 Core が保証し、ここでは形式だけを検査する"]
# }
from __future__ import annotations

from dataclasses import asdict, dataclass, field
from types import MappingProxyType
from typing import Any, Mapping

SONIFIER_VERSION = 1
MOVE_EVENT_SCHEMA = "kadoka.move_event"
MOVE_EVENT_VERSION = 1
SIDES = ("black", "white")
BASE_PIECES = ("P", "L", "N", "S", "G", "B", "R", "K")
PROMOTABLE = ("P", "L", "N", "S", "B", "R")
ALL_PIECES = BASE_PIECES + tuple("+" + p for p in PROMOTABLE)
TERMINALS = (None, "checkmate", "repetition", "draw")
RANKS = "abcdefghi"


# {
#   "責務": "USI 形式のマス文字列を筋と段の整数にする",
#   "処理": ["長さ 2 の文字列であることと範囲を確認する"],
#   "引数": {"square": "例 '7g'"},
#   "戻り値": "(筋 1..9, 段 1..9)",
#   "エラー": "形式が不正なら ValueError"
# }
def parse_square(square: Any) -> tuple[int, int]:
    if not isinstance(square, str) or len(square) != 2 or square[0] not in "123456789" or square[1] not in RANKS:
        raise ValueError(f"マスの形式が不正です: {square!r}")
    return int(square[0]), RANKS.index(square[1]) + 1


# {
#   "責務": "棋譜 1 手分の情報を持つ MoveEvent schema v1",
#   "処理": ["生成時に形式を検査する", "辞書との相互変換をする", "同点処理に使う手のキーを作る"],
#   "フィールド": {
#     "ply": "1 始まりの手数", "side": "black または white", "piece": "動かす駒（成駒は '+P' など）",
#     "to_square": "移動先", "from_square": "移動元。打ちは None", "captured": "取った駒。無ければ None",
#     "promotion": "この手で成るか", "gives_check": "王手か", "terminal": "この手で終局した理由。続くなら None"
#   },
#   "エラー": "形式が不正なら ValueError"
# }
@dataclass(frozen=True)
class MoveEvent:
    ply: int
    side: str
    piece: str
    to_square: str
    from_square: str | None = None
    captured: str | None = None
    promotion: bool = False
    gives_check: bool = False
    terminal: str | None = None

    # {
    #   "責務": "全フィールドと、打ち・成り・駒取りの組み合わせを検査する",
    #   "処理": ["型と範囲を確認する", "打ちは成り・駒取り・王・成駒を禁じる", "成りは成れる生駒の移動に限る"],
    #   "戻り値": "なし",
    #   "エラー": "不正なら ValueError"
    # }
    def __post_init__(self) -> None:
        if type(self.ply) is not int or self.ply < 1:
            raise ValueError(f"ply は 1 以上の整数です: {self.ply!r}")
        if self.side not in SIDES:
            raise ValueError(f"side が不正です: {self.side!r}")
        if self.piece not in ALL_PIECES:
            raise ValueError(f"piece が不正です: {self.piece!r}")
        parse_square(self.to_square)
        if self.from_square is not None:
            parse_square(self.from_square)
            if self.from_square == self.to_square:
                raise ValueError("移動元と移動先が同じです")
        if self.captured is not None and (self.captured not in ALL_PIECES or self.captured == "K"):
            raise ValueError(f"captured が不正です: {self.captured!r}")
        if type(self.promotion) is not bool or type(self.gives_check) is not bool:
            raise ValueError("promotion と gives_check は bool です")
        if self.terminal not in TERMINALS:
            raise ValueError(f"terminal が不正です: {self.terminal!r}")
        if self.from_square is None and (
            self.promotion or self.captured is not None or self.piece == "K" or self.piece.startswith("+")
        ):
            raise ValueError("打ちは生の持駒だけで、成りと駒取りはできません")
        if self.promotion and self.piece not in PROMOTABLE:
            raise ValueError(f"この駒は成れません: {self.piece}")

    # {
    #   "責務": "手数に依存しない手のキーを返す（候補の整列と同点処理に使う）",
    #   "処理": ["駒、移動元（打ちは *）、移動先、成りを連結する"],
    #   "戻り値": "例 'P7g7f'"
    # }
    @property
    def key(self) -> str:
        return f"{self.piece}{self.from_square or '*'}{self.to_square}{'+' if self.promotion else ''}"

    # {
    #   "責務": "schema 名と版を付けた辞書にする",
    #   "処理": ["全フィールドを辞書へ写す"],
    #   "戻り値": "JSON 化できる辞書"
    # }
    def to_dict(self) -> dict[str, Any]:
        return {"schema": MOVE_EVENT_SCHEMA, "version": MOVE_EVENT_VERSION, **asdict(self)}

    # {
    #   "責務": "辞書から MoveEvent を復元する",
    #   "処理": ["schema と版を確認する", "未知の項目と不足を拒否する"],
    #   "引数": {"data": "to_dict の出力形式"},
    #   "戻り値": "MoveEvent",
    #   "エラー": "不正なら ValueError"
    # }
    @classmethod
    def from_dict(cls, data: Mapping[str, Any]) -> "MoveEvent":
        body = dict(data)
        if body.pop("schema", None) != MOVE_EVENT_SCHEMA or body.pop("version", None) != MOVE_EVENT_VERSION:
            raise ValueError("schema または version が一致しません")
        try:
            return cls(**body)
        except TypeError as error:
            raise ValueError(f"項目が不正です: {error}") from error


# {
#   "責務": "1 手を写した音 1 件",
#   "フィールド": {
#     "side": "声部（手番）", "pitches": "MIDI 音高。先頭が旋律音、残りは和音", "duration": "長さ（4 分音符 = 480）",
#     "velocity": "強さ 1..127", "articulation": "legato / staccato / accent / cadence", "tension": "緊張度 0..100"
#   }
# }
@dataclass(frozen=True)
class NoteEvent:
    side: str
    pitches: tuple[int, ...]
    duration: int
    velocity: int
    articulation: str
    tension: int


# {
#   "責務": "交換可能な写像の設定 SonifierPreset",
#   "処理": ["音階、声部の基準音、駒ごとの長さ、強弱と緊張度の加算値を保持する"],
#   "フィールド": {
#     "preset_id": "preset の名前と版", "scale": "1 オクターブ内の半音位置", "base_pitch": "手番ごとの主音",
#     "durations": "生駒ごとの長さ（成駒も同じ）"
#   },
#   "補足": ["数値は実測前の初期値で #362 で調整する"]
# }
@dataclass(frozen=True)
class SonifierPreset:
    preset_id: str = "pure_shogi_sonification_v1"
    scale: tuple[int, ...] = (0, 2, 4, 7, 9)  # 長調の五音音階（初期値。#362 で調整）
    base_pitch: Mapping[str, int] = field(
        default_factory=lambda: MappingProxyType({"black": 48, "white": 36})  # 初期値（#362）
    )
    durations: Mapping[str, int] = field(
        default_factory=lambda: MappingProxyType(
            {"P": 240, "L": 360, "N": 360, "S": 480, "G": 480, "B": 720, "R": 720, "K": 960}  # 初期値（#362）
        )
    )
    base_velocity: int = 64  # 初期値（#362）
    capture_velocity: int = 24  # 初期値（#362）
    check_velocity: int = 16  # 初期値（#362）
    promotion_velocity: int = 12  # 初期値（#362）
    drop_velocity: int = 8  # 初期値（#362）
    capture_tension: int = 40  # 初期値（#362）
    check_tension: int = 40  # 初期値（#362）
    promotion_tension: int = 20  # 初期値（#362）
    drop_tension: int = 10  # 初期値（#362）

    # {
    #   "責務": "音階の度数を MIDI 音高にする",
    #   "処理": ["音階を超える度数はオクターブ上へ送る"],
    #   "引数": {"side": "手番", "degree": "0 以上の度数"},
    #   "戻り値": "MIDI 音高"
    # }
    def pitch(self, side: str, degree: int) -> int:
        octave, index = divmod(degree, len(self.scale))
        return self.base_pitch[side] + 12 * octave + self.scale[index]


# {
#   "責務": "手番側から見た度数を返す（先後を 180 度回転しても同じになる）",
#   "処理": ["後手は筋と段を反転する", "筋と自陣からの前進度を足す"],
#   "引数": {"side": "手番", "square": "マス"},
#   "戻り値": "度数 0..16"
# }
def square_degree(side: str, square: str) -> int:
    file, rank = parse_square(square)
    normalized_file = file if side == "black" else 10 - file
    advance = 10 - rank if side == "black" else rank
    return normalized_file - 1 + advance - 1


# {
#   "責務": "MoveEvent を NoteEvent へ写す（同じ入力と preset なら必ず同じ出力）",
#   "処理": [
#     "旋律音は移動先の度数",
#     "駒取りは取った駒の移動先より 2 度上を和音に足し、成りは 1 オクターブ上を足し、王手は減 5 度を足す",
#     "長さは駒種、強弱と緊張度は駒取り・王手・成り・打ちで加算する",
#     "詰みは主音へ解決して長さを 2 倍にし、緊張度を 0 にする"
#   ],
#   "引数": {"event": "手", "preset": "写像設定"},
#   "戻り値": "NoteEvent"
# }
def sonify(event: MoveEvent, preset: SonifierPreset = SonifierPreset()) -> NoteEvent:
    degree = square_degree(event.side, event.to_square)
    melody = preset.pitch(event.side, degree)
    pitches = [melody]
    velocity = preset.base_velocity
    tension = 0
    articulation = "legato"
    if event.from_square is None:
        velocity += preset.drop_velocity
        tension += preset.drop_tension
        articulation = "staccato"
    if event.captured is not None:
        pitches.append(preset.pitch(event.side, degree + 2))
        velocity += preset.capture_velocity
        tension += preset.capture_tension
        articulation = "accent"
    if event.promotion:
        pitches.append(melody + 12)
        velocity += preset.promotion_velocity
        tension += preset.promotion_tension
        articulation = "accent"
    if event.gives_check:
        pitches.append(melody + 6)
        velocity += preset.check_velocity
        tension += preset.check_tension
    duration = preset.durations[event.piece.lstrip("+")]
    if event.terminal == "checkmate":
        pitches = [preset.pitch(event.side, 0)]
        duration *= 2
        tension = 0
        articulation = "cadence"
    return NoteEvent(event.side, tuple(pitches), duration, min(velocity, 127), articulation, min(tension, 100))
