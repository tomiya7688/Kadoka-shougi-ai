#!/usr/bin/env python3
"""LUGL 型の非 incremental 学習器を、自己対局の再学習サイクルへ組み込む純粋部分。学習本体は持たず、学習器は差し替え口から受け取る。"""

from __future__ import annotations

import math

import learning_profile
import learning_trigger

# 学習に使う直近の行数の上限。仕様が未確定のため #227 で決める（類似実装の桁、学習基盤の実測で見直す）。
WINDOW_ROWS = 100_000  # 仮の値（#227）
# 評価（holdout）に回す直近行の割合。仕様が未確定のため #227 で決める（一般的な 10% に合わせる）。
HOLDOUT_RATIO = 0.1  # 仮の値（#227）
# 学習と評価に分けるために必要な最小行数（学習 1 行と評価 1 行）。
MIN_SPLIT_ROWS = 2


# {
#   "責務": {"CycleError": "再学習サイクルの入力の不備や、学習器の登録・生成の失敗を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"CycleError": "行・学習器・窓幅・割合の値が不正なとき送出される"}
# }
class CycleError(ValueError):
    pass


# {
#   "責務": {"check_positive_int": "値が 1 以上の整数（bool は除く）か検査する"},
#   "処理": ["int かつ bool でないか検査する", "1 以上か検査する"],
#   "引数": {"name": "エラー文に出す項目名", "value": "検査する値"},
#   "戻り値": {"value": "検査を通った整数"},
#   "エラー": {"CycleError": "整数でない、bool、または 1 未満のとき"}
# }
def check_positive_int(name: str, value: object) -> int:
    if not learning_profile.is_positive_int(value):
        raise CycleError(f"{name} は 1 以上の整数で指定してください: {value!r}")
    return value


# {
#   "責務": {"check_holdout_ratio": "評価に回す割合が 0 より大きく 1 より小さい有限の数か検査する"},
#   "処理": ["bool でない数か検査する", "有限の数か検査する", "0 より大きく 1 未満か検査する"],
#   "引数": {"holdout_ratio": "評価に回す直近行の割合"},
#   "戻り値": {"ratio": "検査を通った割合（float）"},
#   "エラー": {"CycleError": "数でない、nan や inf、または範囲外のとき"}
# }
def check_holdout_ratio(holdout_ratio: object) -> float:
    if not learning_profile.is_finite_number(holdout_ratio):
        raise CycleError(f"holdout_ratio は有限の数で指定してください: {holdout_ratio!r}")
    ratio = float(holdout_ratio)
    if not 0.0 < ratio < 1.0:
        raise CycleError(f"holdout_ratio は 0 より大きく 1 未満で指定してください: {ratio}")
    return ratio


# {
#   "責務": {"check_row": "1行のサンプル（特徴量の数値列と目的値）を検査し、数値に直す"},
#   "処理": ["特徴量が空でない配列か検査する", "特徴量の各要素が有限の数か検査する", "目的値が有限の数か検査する"],
#   "引数": {"features": "特徴量の数値の配列", "target": "学習の目的値（数）"},
#   "戻り値": {"row": "features を float の配列、target を float にした辞書"},
#   "エラー": {"CycleError": "特徴量が空、数値でない、nan や inf を含む、または目的値が不正なとき"}
# }
def check_row(features: object, target: object) -> dict:
    if not isinstance(features, (list, tuple)) or len(features) == 0:
        raise CycleError("features は空でない数値の配列で指定してください")
    for value in features:
        if not learning_profile.is_finite_number(value):
            raise CycleError(f"features に有限でない数値があります: {value!r}")
    if not learning_profile.is_finite_number(target):
        raise CycleError(f"target は有限の数で指定してください: {target!r}")
    return {"features": [float(v) for v in features], "target": float(target)}


# {
#   "責務": {"SampleStore": "対局から切り出した学習サンプルを、対局ごとに重複なく蓄積する"},
#   "処理": ["対局IDごとに行を追加し、同じ対局IDの再追加は無視する", "行の特徴量の次元を揃える", "終了した対局の累計を数える"],
#   "フィールド": {"_rows": "蓄積した行（追加順、対局IDつき）", "_seen_games": "追加済みの対局ID の集合", "_feature_len": "特徴量の次元（最初の行で決まる）"},
#   "副作用": {"メモリ": "追加のたびに内部の行一覧が増える"},
#   "エラー": {"CycleError": "対局IDが空、行が不正、または次元が既存の行と違うとき"},
#   "補足": "永続化は含みません。局数の累計は learning_trigger の finished_games_total に使います。"
# }
class SampleStore:
    def __init__(self) -> None:
        self._rows: list[dict] = []
        self._seen_games: set[str] = set()
        self._feature_len: int | None = None

    # {
    #   "責務": {"add_game": "1 局分の行を追加する。同じ対局IDが既にあれば何もしない"},
    #   "処理": ["対局IDが空でない文字列か検査する", "同じ対局IDなら False を返す", "各行を検査し、次元を揃える", "行を追加し、対局IDを記録する"],
    #   "引数": {"game_id": "対局の一意な ID", "rows": "(特徴量の配列, 目的値) の組の一覧"},
    #   "戻り値": {"added": "新しく追加したなら True、重複で無視したなら False"},
    #   "副作用": {"フィールド": "_rows・_seen_games・_feature_len を更新する"},
    #   "エラー": {"CycleError": "対局IDが不正、行が不正、または次元が一致しないとき（追加前に検査し、途中で失敗しても状態は変わらない）"}
    # }
    def add_game(self, game_id: str, rows: list[tuple]) -> bool:
        if not isinstance(game_id, str) or game_id.strip() == "":
            raise CycleError("game_id は空でない文字列で指定してください")
        if game_id in self._seen_games:
            return False
        checked = []
        for features, target in rows:
            checked.append(check_row(features, target))
        feature_len = self._feature_len
        for row in checked:
            if feature_len is None:
                feature_len = len(row["features"])
            elif len(row["features"]) != feature_len:
                raise CycleError(
                    f"特徴量の次元が既存の行と一致しません: {len(row['features'])} != {feature_len}"
                )
        self._feature_len = feature_len
        for row in checked:
            self._rows.append({"game_id": game_id, **row})
        self._seen_games.add(game_id)
        return True

    # {
    #   "責務": {"finished_games_total": "追加済みの対局の数（重複を除いた終了局の累計）を返す"},
    #   "処理": ["追加済みの対局IDの数を数える"],
    #   "戻り値": {"total": "重複を除いた対局の数"},
    #   "副作用": {},
    #   "エラー": {}
    # }
    def finished_games_total(self) -> int:
        return len(self._seen_games)

    # {
    #   "責務": {"rows": "蓄積した行の写しを追加順で返す"},
    #   "処理": ["内部の行一覧のコピーを返す"],
    #   "戻り値": {"rows": "行の辞書（game_id・features・target）の一覧"},
    #   "副作用": {},
    #   "エラー": {}
    # }
    def rows(self) -> list[dict]:
        return list(self._rows)


# {
#   "責務": {"take_window": "蓄積した行から、直近 window_rows 行を追加順のまま切り出す"},
#   "処理": ["窓幅を 1 以上の整数として検査する", "末尾から window_rows 行を取る（行数が足りなければ全部）"],
#   "引数": {"store": "学習サンプルの蓄積", "window_rows": "学習に使う行数の上限（1以上の整数）"},
#   "戻り値": {"rows": "直近の行の一覧（追加順）"},
#   "副作用": {},
#   "エラー": {"CycleError": "window_rows が 1 以上の整数でないとき"}
# }
def take_window(store: SampleStore, window_rows: int) -> list[dict]:
    limit = check_positive_int("window_rows", window_rows)
    rows = store.rows()
    return rows[-limit:]


# {
#   "責務": {"split_holdout": "行の一覧を、先頭側の学習用と末尾側の評価用（直近）に分ける"},
#   "処理": ["割合を検査する", "行数が MIN_SPLIT_ROWS 以上か検査する", "評価行数を割合から求め、1 以上かつ学習が 1 行以上残る範囲に収める", "末尾の行を評価に回す"],
#   "引数": {"rows": "分ける行の一覧（追加順）", "holdout_ratio": "評価に回す割合（0 より大きく 1 未満）"},
#   "戻り値": {"train": "学習用の行の一覧", "holdout": "評価用の行の一覧（直近）"},
#   "副作用": {},
#   "エラー": {"CycleError": "割合が不正、または行数が MIN_SPLIT_ROWS 未満のとき"}
# }
def split_holdout(rows: list[dict], holdout_ratio: float) -> tuple[list[dict], list[dict]]:
    ratio = check_holdout_ratio(holdout_ratio)
    total = len(rows)
    if total < MIN_SPLIT_ROWS:
        raise CycleError(f"学習と評価に分けるには {MIN_SPLIT_ROWS} 行以上必要です: {total} 行")
    holdout_count = max(1, int(total * ratio))
    holdout_count = min(holdout_count, total - 1)
    return rows[: total - holdout_count], rows[total - holdout_count :]


# {
#   "責務": {"LearnerRegistry": "学習器の種類名と生成関数を対応づけ、差し替え口として使う"},
#   "処理": ["種類名ごとに生成関数を保持する", "生成時は毎回生成関数を呼び、新しい学習器を返す（使い回さない）"],
#   "フィールド": {"_factories": "種類名から生成関数への対応"},
#   "副作用": {"メモリ": "登録のたびに _factories が増える"},
#   "エラー": {"CycleError": "未登録の種類、登録済みの種類の再登録、学習しない・未選定の種類、fit や predict を持たない学習器のとき"},
#   "補足": "LightGBM 本体はこの口に登録しません。学習基盤の実装後に登録します（依存: 学習基盤、#227）。"
# }
class LearnerRegistry:
    def __init__(self) -> None:
        self._factories: dict = {}

    # {
    #   "責務": {"register": "種類名に生成関数を登録する"},
    #   "処理": ["種類名が空でない文字列か、none・undecided でないか検査する", "同じ種類名の再登録を拒む", "生成関数を保存する"],
    #   "引数": {"kind": "学習器の種類名", "factory": "パラメータを受け取り学習器を返す関数"},
    #   "戻り値": {},
    #   "副作用": {"フィールド": "_factories に登録する"},
    #   "エラー": {"CycleError": "種類名が不正、none・undecided、重複登録、または factory が呼び出せないとき"}
    # }
    def register(self, kind: str, factory) -> None:
        if not learning_profile.is_nonempty_str(kind):
            raise CycleError("学習器の種類名は空でない文字列で指定してください")
        if kind in ("none", learning_profile.LEARNER_KIND_UNDECIDED):
            raise CycleError(f"学習器の種類 {kind} は学習器として登録できません")
        if kind in self._factories:
            raise CycleError(f"学習器の種類 {kind} は登録済みです")
        if not callable(factory):
            raise CycleError(f"学習器 {kind} の生成関数が呼び出せません")
        self._factories[kind] = factory

    # {
    #   "責務": {"create": "種類名から学習器を新しく1つ生成する"},
    #   "処理": ["種類名が登録済みか検査する", "生成関数を params で呼ぶ", "fit と predict を持つか検査する"],
    #   "引数": {"kind": "学習器の種類名", "params": "生成関数に渡すパラメータの辞書"},
    #   "戻り値": {"learner": "新しく生成した学習器"},
    #   "副作用": {},
    #   "エラー": {"CycleError": "未登録の種類、学習器が fit や predict を持たないとき"}
    # }
    def create(self, kind: str, params: dict):
        if kind not in self._factories:
            raise CycleError(
                f"学習器 {kind} は登録されていません（LightGBM 本体は未実装。依存: 学習基盤、#227）"
            )
        learner = self._factories[kind](params)
        for method in ("fit", "predict"):
            if not callable(getattr(learner, method, None)):
                raise CycleError(f"学習器 {kind} に {method} がありません")
        return learner


# {
#   "責務": {"fit_fresh_learner": "直近の窓の行で、新しい学習器を1つ作って学習させる（非 incremental）"},
#   "処理": ["窓幅を検査する", "直近の行を切り出す", "学習用と評価用に分ける", "学習器を登録口から新しく生成する", "学習用の行だけで fit を呼ぶ（前回の学習器は引き継がない）"],
#   "引数": {"store": "学習サンプルの蓄積", "registry": "学習器の差し替え口", "kind": "学習器の種類名", "params": "学習器に渡すパラメータ", "window_rows": "学習に使う行数の上限", "holdout_ratio": "評価に回す直近行の割合"},
#   "戻り値": {"result": "learner（学習済み）、learner_kind、train_rows、holdout（評価用の行の一覧）を持つ辞書"},
#   "副作用": {"学習器": "生成した学習器の fit を1回呼ぶ"},
#   "エラー": {"CycleError": "入力が不正、行数不足、または学習器の登録・生成に失敗したとき"}
# }
def fit_fresh_learner(
    store: SampleStore,
    registry: LearnerRegistry,
    kind: str,
    params: dict,
    window_rows: int,
    holdout_ratio: float,
) -> dict:
    window = take_window(store, window_rows)
    train, holdout = split_holdout(window, holdout_ratio)
    learner = registry.create(kind, params)
    learner.fit(
        [row["features"] for row in train],
        [row["target"] for row in train],
    )
    return {
        "learner": learner,
        "learner_kind": kind,
        "train_rows": len(train),
        "holdout": holdout,
    }


# {
#   "責務": {"run_retrain_cycle": "対局数の累計から起動を判定し、起動するなら新しい学習器を窓の行で学習させる"},
#   "処理": ["learning_trigger.should_trigger で起動の要否を決める", "起動しないなら学習器を作らずに返す", "起動するなら fit_fresh_learner で学習させる"],
#   "引数": {"store": "学習サンプルの蓄積", "registry": "学習器の差し替え口", "last_trigger_total": "前回起動したときの終了局の累計", "policy": "per_game または every_n", "every_n": "every_n のときの N（per_game では None）", "kind": "学習器の種類名", "params": "学習器に渡すパラメータ", "window_rows": "学習に使う行数の上限", "holdout_ratio": "評価に回す直近行の割合"},
#   "戻り値": {"result": "trigger、reason、finished_games_total（次回の last_trigger_total に使う値）を持ち、起動時は learner・learner_kind・train_rows・holdout も持つ辞書"},
#   "副作用": {"学習器": "起動するときだけ、生成した学習器の fit を1回呼ぶ"},
#   "エラー": {"TriggerError": "契機の入力が不正なとき（learning_trigger の例外をそのまま送出する）", "CycleError": "起動時に、学習データの不足や学習器の失敗が起きたとき"}
# }
def run_retrain_cycle(
    store: SampleStore,
    registry: LearnerRegistry,
    last_trigger_total: int,
    policy: str,
    every_n: int | None,
    kind: str,
    params: dict,
    window_rows: int,
    holdout_ratio: float,
) -> dict:
    finished = store.finished_games_total()
    decision = learning_trigger.should_trigger(finished, last_trigger_total, policy, every_n)
    result = {
        "trigger": decision["trigger"],
        "reason": decision["reason"],
        "finished_games_total": finished,
    }
    if not decision["trigger"]:
        return result
    result.update(fit_fresh_learner(store, registry, kind, params, window_rows, holdout_ratio))
    return result
