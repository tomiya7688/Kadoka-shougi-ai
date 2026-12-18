# {"責務": {"モジュール": "砂漠のおてんば姫の継続改善loop（学習▶対局▶再学習）の本体を提供する（区切り5、#304）。D-54・D-57に従い、学習回数Nと学習データの元をAI固有の設定にする"},
#  "依存": ["tools/learning_core（学習の実行口。train_fnとして注入する）", "依存: #428（リーグの対局記録との接続と、学習データへの符号化）"],
#  "補足": ["時間切れは依存: リーグ対局の時間切れ（番号未確認）のまま記録する"]}
"""砂漠のおてんば姫の継続改善loop。

学習データの元（リーグ全体・自分の対局・自動選択・ランダム分割の混合）と、学習を回す局数Nを
AI固有の設定として持ち、同じ入口命令（run_loop）で全AIから呼べるようにする。
"""

from __future__ import annotations

import random
from dataclasses import dataclass, field
from enum import Enum
from typing import Callable, Dict, List, Optional, Sequence

# {"責務": {"AUTO_OWN_MIN_GAMES": "自動選択で自分の対局だけに切り替える最小局数（仮値、#304）"},
#  "補足": ["仮値。実測後に #304 の判断記録で見直す"]}
AUTO_OWN_MIN_GAMES = 20


class DataSource(str, Enum):
    # {"責務": {"LEAGUE_ALL": "リーグ全体の対局を使う", "OWN_GAMES": "自分の対局だけを使う", "AUTO": "自分の対局数で自動選択する", "MIXED_RANDOM": "自分の対局に、リーグからランダムに分割した一部を混ぜる"}}
    LEAGUE_ALL = "league_all"
    OWN_GAMES = "own_games"
    AUTO = "auto"
    MIXED_RANDOM = "mixed_random"


@dataclass
class LoopSettings:
    # {"責務": {"LoopSettings": "AI固有の学習loopの設定（D-57）を保持する"},
    #  "フィールド": {"ai_id": "学習するAIの識別子", "train_every_games": "何局ごとに学習するか（N、1以上）", "data_source": "学習データの元",
    #                  "mix_ratio": "MIXED_RANDOMでリーグから混ぜる割合（0より大きく1以下）", "seed": "ランダム分割の乱数seed"}}
    ai_id: str
    train_every_games: int = 10
    data_source: DataSource = DataSource.OWN_GAMES
    mix_ratio: float = 0.2
    seed: int = 0

    def __post_init__(self) -> None:
        # {"責務": {"__post_init__": "設定の範囲を検査する"}, "処理": ["N・割合の範囲を確かめる"], "エラー": {"ValueError": "範囲外の設定"}}
        if not self.ai_id:
            raise ValueError("ai_id must not be empty")
        if self.train_every_games < 1:
            raise ValueError("train_every_games must be 1 or more")
        if not (0.0 < self.mix_ratio <= 1.0):
            raise ValueError("mix_ratio must be above 0 and at most 1")
        self.data_source = DataSource(self.data_source)


@dataclass
class GameRecord:
    # {"責務": {"GameRecord": "1局の記録（対局者と結果）を保持する"}, "フィールド": {"game_id": "対局の識別子", "players": "対局したAIのID集合", "payload": "学習に渡す対局データ"}}
    game_id: str
    players: frozenset
    payload: object = None


@dataclass
class CycleResult:
    # {"責務": {"CycleResult": "1回の学習サイクルの結果（選んだ局数と学習結果）を保持する"}, "フィールド": {"index": "サイクル番号", "games_used": "学習に使った局数", "train_result": "train_fnの戻り値"}}
    index: int
    games_used: int
    train_result: object


def select_training_games(
    records: Sequence[GameRecord],
    settings: LoopSettings,
) -> List[GameRecord]:
    # {"責務": {"select_training_games": "設定のデータ元に従い、学習に使う対局を選ぶ"},
    #  "処理": ["自分の対局を抜き出す", "データ元ごとに選ぶ", "MIXED_RANDOMはseed付きでリーグの一部を混ぜる"],
    #  "引数": {"records": "リーグの対局記録", "settings": "AI固有の設定"},
    #  "戻り値": {"selected": "学習に使う対局の列（順序は入力の順）"},
    #  "副作用": ["なし"], "エラー": {"なし": ""}}
    own = [record for record in records if settings.ai_id in record.players]
    if settings.data_source is DataSource.LEAGUE_ALL:
        return list(records)
    if settings.data_source is DataSource.OWN_GAMES:
        return own
    if settings.data_source is DataSource.AUTO:
        # 自分の対局が十分にある時だけ自分の対局を使い、少ない時はリーグ全体で補う。
        return own if len(own) >= AUTO_OWN_MIN_GAMES else list(records)
    # MIXED_RANDOM: 自分の対局は全部使い、リーグの他の対局から混合割合ぶんをseed付きで選ぶ。
    others = [record for record in records if settings.ai_id not in record.players]
    take = min(len(others), max(1, round(len(others) * settings.mix_ratio))) if others else 0
    rng = random.Random(settings.seed)
    mixed_ids = {record.game_id for record in rng.sample(others, take)} if take else set()
    own_ids = {record.game_id for record in own}
    return [record for record in records if record.game_id in own_ids or record.game_id in mixed_ids]


def run_loop(
    settings: LoopSettings,
    play_games: Callable[[int], List[GameRecord]],
    train_fn: Callable[[List[GameRecord]], object],
    cycles: int,
) -> List[CycleResult]:
    # {"責務": {"run_loop": "学習▶対局▶再学習のloopを指定回数回す（共通の入口命令）"},
    #  "処理": ["N局ずつ対局させて記録を積む", "N局たまるたびに学習データを選んで学習する", "指定サイクル数だけ繰り返す"],
    #  "引数": {"settings": "AI固有の設定", "play_games": "指定局数を対局させ記録を返す関数（リーグとの接続、依存: #428）",
    #            "train_fn": "選ばれた対局で学習し結果を返す関数（learning_coreの呼び出し、依存: #428）", "cycles": "学習サイクル数（1以上）"},
    #  "戻り値": {"results": "各サイクルの結果"},
    #  "副作用": ["対局と学習を実行する"], "エラー": {"ValueError": "cyclesが1未満"}}
    if cycles < 1:
        raise ValueError("cycles must be 1 or more")
    history: List[GameRecord] = []
    results: List[CycleResult] = []
    for index in range(cycles):
        history.extend(play_games(settings.train_every_games))
        chosen = select_training_games(history, settings)
        train_result = train_fn(chosen)
        results.append(CycleResult(index=index, games_used=len(chosen), train_result=train_result))
    return results
