"""規則ベースの曲評価 pure_music_rule_evaluator_v1 と差分更新できる MusicState。"""

# {
#   "責務": "音の列を整数の指標で評価し、単調化などの reward hacking を検出する（モジュール全体）",
#   "処理": ["手を 1 つずつ追加して集計を更新する", "集計から指標、減点、総合点を求める"],
#   "引数": "なし",
#   "戻り値": "なし（import して使う）",
#   "エラー": "不正な手順は ValueError",
#   "補足": ["浮動小数点を使わない", "指標はすべて割合なので手数に比例して増えない"]
# }
from __future__ import annotations

from dataclasses import dataclass, field, replace

from music_sonification import MoveEvent, SonifierPreset, sonify

EVALUATOR_ID = "pure_music_rule_evaluator_v1"
# 重みの初期値（#362 で実測後に調整）
WEIGHTS = {"melody": 25, "harmony": 20, "rhythm": 10, "motif": 20, "tension_release": 15, "cadence": 10}
# 減点の初期値（#362 で実測後に調整）
PENALTIES = {"low_pitch_diversity": 300, "short_loop": 400, "trivial_motif": 200, "excessive_length": 100}
CONSONANT = (0, 3, 4, 5, 7, 8, 9)
MAX_PERIOD = 8
LOOP_REPEATS = 3
MIN_DETECT = 8  # 検出を始める手数の初期値（#362）
MAX_PLIES = 300  # 長期化とみなす手数の初期値（#362）
MOTIF_TARGET = 300  # 反復と変化の目標の反復率（千分率）の初期値（#362）


# {
#   "責務": "割合を 0..1000 にする（分母が 0 なら中立の 500）",
#   "処理": ["整数の切り捨て除算をする"],
#   "引数": {"numerator": "分子", "denominator": "分母"},
#   "戻り値": "千分率"
# }
def _permille(numerator: int, denominator: int) -> int:
    return numerator * 1000 // denominator if denominator else 500


# {
#   "責務": "同じ声部の隣り合う旋律音の跳躍を点数にする",
#   "処理": ["順次進行を高く、同音の連打と大きな跳躍を低くする"],
#   "引数": {"interval": "半音差"},
#   "戻り値": "0..1000"
# }
def _melody_points(interval: int) -> int:
    size = abs(interval)
    if size == 0:
        return 400
    if size <= 4:
        return 1000
    if size <= 7:
        return 600
    return 300 if size <= 12 else 0


# {
#   "責務": "曲の末尾が短い周期の繰り返しかを調べる",
#   "処理": ["周期 1..8 について末尾が 3 回以上同じ並びかを確認する", "判定には最低 8 音を使う"],
#   "引数": {"tail": "直近の (音高, 長さ) の列"},
#   "戻り値": "繰り返しなら True"
# }
def _has_short_loop(tail: tuple) -> bool:
    for period in range(1, MAX_PERIOD + 1):
        length = max(MIN_DETECT, period * LOOP_REPEATS)
        if len(tail) >= length and all(tail[-i] == tail[-i - period] for i in range(1, length - period + 1)):
            return True
    return False


# {
#   "責務": "曲の評価結果",
#   "フィールド": {"total": "総合点 0..1000", "components": "指標名と点", "flags": "検出した reward hacking の名前"}
# }
@dataclass(frozen=True)
class MusicScore:
    total: int
    components: dict
    flags: tuple[str, ...]


# {
#   "責務": "対局内で保持する不変の曲の状態（差分更新）",
#   "処理": ["手を追加した新しい状態を返す（元の状態は変えない）", "集計値から点を求める"],
#   "フィールド": {
#     "preset": "写像設定", "count": "手数", "last_event": "直前の手", "voices": "声部ごとの (直前の音高, 直前の音程)",
#     "melody_sum/melody_pairs": "旋律の点の合計と組数", "harmony_good/harmony_pairs": "協和した組数と組数",
#     "rhythm_good/rhythm_pairs": "長さ比が 2 倍以内の組数と組数", "motifs": "出現した 2 連続音程",
#     "motif_total/motif_repeats": "動機の出現数と再現数", "tense/resolved": "緊張した音の数と次の音で緩んだ数",
#     "last_note": "直前の音", "pitches": "使った旋律音", "tail": "反復検出用の直近の列"
#   },
#   "エラー": "手数の不連続、同じ手番の連続、終局後の追加は ValueError"
# }
@dataclass(frozen=True)
class MusicState:
    preset: SonifierPreset = field(default_factory=SonifierPreset)
    count: int = 0
    last_event: MoveEvent | None = None
    voices: tuple = ((None, None), (None, None))
    melody_sum: int = 0
    melody_pairs: int = 0
    harmony_good: int = 0
    harmony_pairs: int = 0
    rhythm_good: int = 0
    rhythm_pairs: int = 0
    motifs: frozenset = frozenset()
    motif_total: int = 0
    motif_repeats: int = 0
    tense: int = 0
    resolved: int = 0
    last_note: object = None
    pitches: frozenset = frozenset()
    tail: tuple = ()

    # {
    #   "責務": "1 手を追加した状態を返す",
    #   "処理": ["手順の整合を確認する", "音へ写す", "旋律・和声・リズム・動機・緊張の集計を更新する"],
    #   "引数": {"event": "追加する手"},
    #   "戻り値": "新しい MusicState",
    #   "エラー": "手順が不整合なら ValueError"
    # }
    def append(self, event: MoveEvent) -> "MusicState":
        previous = self.last_event
        if previous is not None:
            if previous.terminal is not None:
                raise ValueError("終局後の手は追加できません")
            if event.ply != previous.ply + 1 or event.side == previous.side:
                raise ValueError(f"手順が不連続です: ply {previous.ply} の次に {event.ply} ({event.side})")
        note = sonify(event, self.preset)
        melody = note.pitches[0]
        voice = 0 if note.side == "black" else 1
        last_pitch, last_interval = self.voices[voice]
        changes: dict = {}
        interval = None
        if last_pitch is not None:
            interval = melody - last_pitch
            changes["melody_sum"] = self.melody_sum + _melody_points(interval)
            changes["melody_pairs"] = self.melody_pairs + 1
        if last_interval is not None:
            motif = (last_interval, interval)
            changes["motifs"] = self.motifs | {motif}
            changes["motif_total"] = self.motif_total + 1
            changes["motif_repeats"] = self.motif_repeats + (motif in self.motifs)
        # 和音の音と、直前の旋律音との音程を協和判定の対象にする
        intervals = [pitch - melody for pitch in note.pitches[1:]]
        before = self.last_note
        if before is not None:
            intervals.append(melody - before.pitches[0])
            longer, shorter = max(note.duration, before.duration), min(note.duration, before.duration)
            changes["rhythm_good"] = self.rhythm_good + (longer <= 2 * shorter)
            changes["rhythm_pairs"] = self.rhythm_pairs + 1
            changes["resolved"] = self.resolved + (before.tension > 0 and note.tension < before.tension)
        voices = list(self.voices)
        voices[voice] = (melody, interval)
        return replace(
            self,
            count=self.count + 1,
            last_event=event,
            last_note=note,
            voices=tuple(voices),
            harmony_good=self.harmony_good + sum(abs(i) % 12 in CONSONANT for i in intervals),
            harmony_pairs=self.harmony_pairs + len(intervals),
            tense=self.tense + (note.tension > 0),
            pitches=self.pitches | {melody},
            tail=(self.tail + ((note.pitches, note.duration),))[-MAX_PERIOD * LOOP_REPEATS:],
            **changes,
        )

    # {
    #   "責務": "現在の曲の点を求める",
    #   "処理": [
    #     "指標を 0..1000 で求める",
    #     "動機は反復率が目標に近いほど高くする",
    #     "終わりの音が主音か属音なら終止として高くする",
    #     "重み付き平均から検出した減点を引き 0 未満は 0 にする"
    #   ],
    #   "戻り値": "MusicScore"
    # }
    def score(self) -> MusicScore:
        repeat_rate = _permille(self.motif_repeats, self.motif_total)
        cadence = 500
        if self.last_note is not None:
            pitch_class = (self.last_note.pitches[0] - self.preset.base_pitch[self.last_note.side]) % 12
            cadence = {0: 1000, 7: 600}.get(pitch_class, 200)
        components = {
            "melody": self.melody_sum // self.melody_pairs if self.melody_pairs else 500,
            "harmony": _permille(self.harmony_good, self.harmony_pairs),
            "rhythm": _permille(self.rhythm_good, self.rhythm_pairs),
            "motif": max(0, 1000 - 2 * abs(repeat_rate - MOTIF_TARGET)) if self.motif_total else 500,
            "tension_release": _permille(self.resolved, self.tense),
            "cadence": cadence,
        }
        flags = []
        if self.count >= MIN_DETECT and len(self.pitches) <= 2:
            flags.append("low_pitch_diversity")
        if _has_short_loop(self.tail):
            flags.append("short_loop")
        if self.motif_total >= MIN_DETECT and repeat_rate > 800:
            flags.append("trivial_motif")
        if self.count > MAX_PLIES:
            flags.append("excessive_length")
        weighted = sum(WEIGHTS[name] * value for name, value in components.items()) // sum(WEIGHTS.values())
        total = max(0, weighted - sum(PENALTIES[name] for name in flags))
        return MusicScore(total, components, tuple(flags))


# {
#   "責務": "棋譜全体から MusicState を作る",
#   "処理": ["空の状態へ手を順に追加する"],
#   "引数": {"events": "MoveEvent の列", "preset": "写像設定。省略時は初期 preset"},
#   "戻り値": "MusicState",
#   "エラー": "手順が不整合なら ValueError"
# }
def state_from_record(events, preset: SonifierPreset | None = None) -> MusicState:
    state = MusicState(preset or SonifierPreset())
    for event in events:
        state = state.append(event)
    return state
