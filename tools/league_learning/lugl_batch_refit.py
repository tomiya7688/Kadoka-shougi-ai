#!/usr/bin/env python3
"""非incremental learner（GBDT等）を Self-play に組み込むための、バッチ再学習の純粋部分。

学習器の実行（LightGBM 等の導入と学習そのもの）は含めない。ここでは次の純粋部分だけを持つ。
1. 対局単位の学習データの窓（古い対局から丸ごと捨てる）。
2. 再学習の契機（learning_trigger の周期）と、学習データの最低件数による判定。
3. 学習器と対局データ源の口（Protocol）。実装は依存（#227 の前提）が揃ってから差し込む。
依存: LightGBM 等の外部ライブラリ、対局の生成（Self-play 側の接続）は未導入で、この module の外にある。
"""

from __future__ import annotations

from collections import deque
from dataclasses import dataclass
from typing import Iterable, Protocol

import learning_trigger

# 窓の単位。対局の途中で切らず、対局単位で古いものから捨てる。
WINDOW_UNIT = "games"


# {
#   "責務": {"RefitError": "再学習の判定や窓の操作に渡された入力の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"RefitError": "窓のサイズ・件数・対局IDが不正、または学習器が結果を返さなかったとき送出される"}
# }
class RefitError(ValueError):
    pass


# {
#   "責務": {"GameBlock": "1局分の学習サンプルを、対局IDとともに保持する不変の値"},
#   "フィールド": {"game_id": "対局の識別子（窓の中で重複させない）", "samples": "その対局から作った学習サンプルの列"},
#   "補足": ["samples の中身は学習器が解釈する。この層では件数だけを数える"]
# }
@dataclass(frozen=True)
class GameBlock:
    game_id: str
    samples: tuple


# {
#   "責務": {"LearnerProtocol": "非incremental learner が満たす口（毎回の全件学習と予測）"},
#   "処理": ["fit で学習サンプルの全件から新しいモデルを作る", "predict でモデルに特徴量を渡して予測値を得る"],
#   "補足": ["実装（LightGBM 等）は外部ライブラリの導入が前提で、この層には含めない"]
# }
class LearnerProtocol(Protocol):
    # {
    #   "責務": {"fit": "学習サンプルの全件から新しいモデルを作る"},
    #   "処理": ["学習サンプルを受け取る", "モデルを返す"],
    #   "引数": {"samples": "窓の中の学習サンプルの列（古い対局から新しい対局の順）"},
    #   "戻り値": {"model": "学習済みモデル（中身は学習器が決める）"}
    # }
    def fit(self, samples: list) -> object: ...

    # {
    #   "責務": {"predict": "学習済みモデルで特徴量から予測値を得る"},
    #   "処理": ["モデルと特徴量を受け取る", "予測値を返す"],
    #   "引数": {"model": "fit が返したモデル", "features": "予測に使う特徴量"},
    #   "戻り値": {"prediction": "予測値（中身は学習器が決める）"}
    # }
    def predict(self, model: object, features: object) -> object: ...


# {
#   "責務": {"GameSourceProtocol": "Self-play の対局から1局ずつ GameBlock を取り出す口"},
#   "処理": ["対局を古い順に GameBlock として返す"],
#   "補足": ["Self-play 側への接続は依存のため未実装。ここでは口だけを定める"]
# }
class GameSourceProtocol(Protocol):
    # {
    #   "責務": {"iter_games": "終了した対局を古い順に GameBlock として返す"},
    #   "処理": ["未取得の対局を古い順に並べる", "GameBlock を1件ずつ返す"],
    #   "戻り値": {"games": "GameBlock の反復可能オブジェクト"},
    #   "副作用": {"対局源": "取り出した対局を取り出し済みとして扱う（実装が決める）"}
    # }
    def iter_games(self) -> Iterable[GameBlock]: ...


# {
#   "責務": {"check_positive_int": "窓のサイズや最低件数など、1以上の整数を検査する"},
#   "処理": ["bool でない int か検査する", "1 以上か検査する"],
#   "引数": {"name": "エラー文に出す項目名", "value": "検査する値"},
#   "戻り値": {"value": "検査を通った整数"},
#   "エラー": {"RefitError": "整数でない、bool、または 1 未満のとき"}
# }
def check_positive_int(name: str, value: object) -> int:
    if not isinstance(value, int) or isinstance(value, bool):
        raise RefitError(f"{name} は整数で指定してください: {value!r}")
    if value < 1:
        raise RefitError(f"{name} は 1 以上で指定してください: {value}")
    return value


# {
#   "責務": {"TrainingWindow": "直近 max_games 局ぶんの学習データを、対局単位の FIFO で保持する"},
#   "フィールド": {"max_games": "窓に残す対局数の上限（1以上）", "_blocks": "古い順の GameBlock の列"},
#   "処理": ["対局を末尾へ追加する", "上限を超えたら先頭の対局から丸ごと捨てる", "学習用に全サンプルを古い順で並べる"],
#   "補足": ["同じ game_id の二重追加は拒否し、同じ対局の学習データが窓に二重に入らないようにする", "窓の単位は WINDOW_UNIT（対局）"]
# }
class TrainingWindow:
    def __init__(self, max_games: int) -> None:
        # 窓のサイズを検査してから保持する。
        self.max_games = check_positive_int("max_games", max_games)
        self._blocks: deque[GameBlock] = deque()
        self._ids: set[str] = set()

    # {
    #   "責務": {"append_game": "1局ぶんの学習データを窓の末尾へ追加し、上限を超えた古い対局を捨てる"},
    #   "処理": ["game_id が空でなく未登録か検査する", "末尾へ追加する", "上限を超えた間は先頭の対局を捨てる"],
    #   "引数": {"block": "追加する1局ぶんの GameBlock"},
    #   "戻り値": {"evicted": "今回の追加で窓から捨てた対局IDの配列（古い順）"},
    #   "副作用": {"TrainingWindow": "対局の列と対局IDの集合を変更する"},
    #   "エラー": {"RefitError": "block が GameBlock でない、game_id が空、または同じ game_id が既にあるとき"}
    # }
    def append_game(self, block: GameBlock) -> list[str]:
        if not isinstance(block, GameBlock):
            raise RefitError("追加するのは GameBlock である必要があります")
        if not block.game_id:
            raise RefitError("game_id は空にできません")
        if block.game_id in self._ids:
            raise RefitError(f"同じ game_id が既に窓にあります: {block.game_id}")
        self._blocks.append(block)
        self._ids.add(block.game_id)
        evicted: list[str] = []
        # 上限を超えている間、先頭（最も古い）の対局から丸ごと捨てる。
        while len(self._blocks) > self.max_games:
            old = self._blocks.popleft()
            self._ids.discard(old.game_id)
            evicted.append(old.game_id)
        return evicted

    # {
    #   "責務": {"game_count": "窓に残っている対局数を返す"},
    #   "処理": ["保持している対局数を数える"],
    #   "戻り値": {"count": "対局数"}
    # }
    def game_count(self) -> int:
        return len(self._blocks)

    # {
    #   "責務": {"sample_count": "窓に残っている学習サンプルの総数を返す"},
    #   "処理": ["各対局のサンプル数を合計する"],
    #   "戻り値": {"count": "サンプル総数"}
    # }
    def sample_count(self) -> int:
        return sum(len(block.samples) for block in self._blocks)

    # {
    #   "責務": {"flatten": "窓の全学習サンプルを古い対局から新しい対局の順で並べる"},
    #   "処理": ["古い順に各対局のサンプルを連結する"],
    #   "戻り値": {"samples": "学習器へ渡す学習サンプルの列"},
    #   "副作用": {}
    # }
    def flatten(self) -> list:
        out: list = []
        for block in self._blocks:
            out.extend(block.samples)
        return out


# {
#   "責務": {"decide_refit": "周期の契機と学習データの最低件数から、今再学習すべきかを決める。学習は起動しない"},
#   "処理": ["learning_trigger.should_trigger で周期の契機を判定する", "契機が無ければ起動しない", "契機があっても件数が min_samples 未満なら起動しない"],
#   "引数": {"finished_games_total": "終了した対局の累計", "last_refit_total": "前回再学習したときの累計", "policy": "per_game または every_n", "every_n": "every_n のときの N（それ以外は None）", "sample_count": "窓の現在のサンプル総数", "min_samples": "再学習に必要な最低サンプル数（1以上、呼び出し側が指定する）"},
#   "戻り値": {"result": "refit（bool）と reason（日本語の理由文）を持つ辞書"},
#   "副作用": {},
#   "エラー": {"RefitError": "min_samples や sample_count が不正なとき", "TriggerError": "周期の契機の入力が不正なとき（learning_trigger から送出される）"}
# }
def decide_refit(
    finished_games_total: int,
    last_refit_total: int,
    policy: str,
    every_n: int | None,
    sample_count: int,
    min_samples: int,
) -> dict:
    minimum = check_positive_int("min_samples", min_samples)
    count = learning_trigger.check_count("sample_count", sample_count)
    cadence = learning_trigger.should_trigger(
        finished_games_total, last_refit_total, policy, every_n
    )
    if not cadence["trigger"]:
        return {"refit": False, "reason": cadence["reason"]}
    if count < minimum:
        return {
            "refit": False,
            "reason": f"周期には達しましたが、サンプルが {count} 件で最低 {minimum} 件に届かないため起動しません",
        }
    return {
        "refit": True,
        "reason": f"周期の契機に達し、サンプルが {count} 件で最低 {minimum} 件を満たしたため再学習します",
    }


# {
#   "責務": {"refit_if_due": "判定が再学習ありのときだけ、窓の全サンプルで学習器を呼び、新しいモデルと累計の更新を返す"},
#   "処理": ["decide_refit で判定する", "起動しないなら学習器を呼ばずに返す", "起動するなら窓の全サンプルで fit を呼ぶ", "fit の結果を検査し、累計を今回の値に更新する"],
#   "引数": {"window": "学習データの窓", "learner": "LearnerProtocol を満たす学習器", "finished_games_total": "終了した対局の累計", "last_refit_total": "前回再学習したときの累計", "policy": "per_game または every_n", "every_n": "every_n のときの N（それ以外は None）", "min_samples": "再学習に必要な最低サンプル数"},
#   "戻り値": {"refitted": "再学習したか（bool）", "model": "再学習した場合のモデル（しなければ None）", "last_refit_total": "次回の判定に使う前回値", "reason": "判定の理由文"},
#   "副作用": {"learner": "起動した場合のみ fit を1回呼ぶ"},
#   "エラー": {"RefitError": "学習器の fit が None を返したとき（モデルなしの成功扱いを防ぐ）"}
# }
def refit_if_due(
    window: TrainingWindow,
    learner: LearnerProtocol,
    finished_games_total: int,
    last_refit_total: int,
    policy: str,
    every_n: int | None,
    min_samples: int,
) -> dict:
    decision = decide_refit(
        finished_games_total,
        last_refit_total,
        policy,
        every_n,
        window.sample_count(),
        min_samples,
    )
    if not decision["refit"]:
        return {
            "refitted": False,
            "model": None,
            "last_refit_total": last_refit_total,
            "reason": decision["reason"],
        }
    model = learner.fit(window.flatten())
    # 学習器が None を返した場合は失敗として扱い、累計を進めない。
    if model is None:
        raise RefitError("学習器の fit が None を返しました。モデルなしの再学習は成功扱いにしません")
    return {
        "refitted": True,
        "model": model,
        "last_refit_total": finished_games_total,
        "reason": decision["reason"],
    }
