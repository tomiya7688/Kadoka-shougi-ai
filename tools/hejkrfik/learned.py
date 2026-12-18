#!/usr/bin/env python3
"""あなたはhejkrfikfですか？（#322）の学習型の判定器・順序・閾値・継続価値（torch で学習し、推論は numpy）。

教師値（反事実の評価、または対局結果）から「この候補を受理すべきか」のラベルを作り、小さな MLP を学習する。
学習は learning_core の Device 解決（GPU 優先、無ければ CPU）と checkpoint 保存を使う。
推論は学習済みの重みを numpy で計算し、選択器から毎回呼べるようにする。
"""

from __future__ import annotations

import dataclasses
import json
import math
import random
from dataclasses import dataclass
from typing import Any, Callable, Optional, Sequence

import numpy as np

import hejkrfik as hk
from hejkrfik import Move, QuestionContext, SelectorConfig, canonical_order, select_move

# 事前登録した値（学習・評価の前に固定する。実測後に見直すときは Issue #322 で記録する）
REGRET_EPSILON = 0.05  # 仮の値 #322（反事実で「十分良い」とみなす許容差）
HIDDEN_WIDTH = 16  # 仮の値 #322
EPOCHS = 300  # 仮の値 #322
LEARNING_RATE = 0.01  # 仮の値 #322
THRESHOLD_GRID = (0.3, 0.4, 0.5, 0.6, 0.7)  # 仮の値 #322（事前登録した閾値の候補）
QUESTION_COST = 0.005  # 仮の値 #322（質問 1 回あたりの時間コスト）
GAME_LABEL_WEIGHT = 0.5  # 仮の値 #322（混合ラベルで対局結果に与える重み）
FEATURE_COUNT = 12
BOARD_SQUARES = 81  # 仮の値 #322（盤の升数。Adapter 側の番号体系に合わせて変更する）
TRAINED_LAPS = 2  # 仮の値 #322（学習データに含める周回数。2 周目で全 NO 後の判断を学ぶ）
SPLIT_TRAIN_RATIO = 2 / 3  # 仮の値 #322（事前登録の学習・評価の分割比）

LABEL_COUNTERFACTUAL = "counterfactual"
LABEL_GAME_RESULT = "game_result"
LABEL_MIXED = "mixed"
LABEL_MODES = (LABEL_COUNTERFACTUAL, LABEL_GAME_RESULT, LABEL_MIXED)


# {
#   "責務": {"move_features": "合法手 1 つから、局面によらない特徴を作る"},
#   "処理": ["駒打ち・成り・移動距離・移動先・移動元を 0 から 1 の値にする"],
#   "引数": {"move": "合法手"},
#   "戻り値": "長さ 5 の float の list",
#   "副作用": ["なし"]
# }
def move_features(move: Move) -> list[float]:
    is_board = move.from_sq is not None
    distance = abs(move.to_sq - move.from_sq) / BOARD_SQUARES if is_board else 0.0
    return [
        1.0 if move.drop_piece is not None else 0.0,
        1.0 if move.promote else 0.0,
        distance,
        move.to_sq / BOARD_SQUARES,
        (move.from_sq / BOARD_SQUARES) if is_board else 0.0,
    ]


# {
#   "責務": {"question_features": "質問文脈から判定器の入力ベクトルを作る（拒否履歴を含む）"},
#   "処理": ["候補の位置、周回、拒否数、残り数、経過割合を作る", "拒否履歴の平均と最大を作る（履歴が無ければ 0.5）", "候補の特徴を末尾に付ける"],
#   "引数": {"ctx": "QuestionContext"},
#   "戻り値": "長さ FEATURE_COUNT の numpy 配列（float32）",
#   "副作用": ["なし"],
#   "補足": ["全候補数は index + remaining + 1 で求める"]
# }
def question_features(ctx: QuestionContext) -> np.ndarray:
    total = max(1, ctx.index + ctx.remaining + 1)
    history = ctx.rejected_values
    mean_hist = float(sum(history) / len(history)) if history else 0.5  # 仮の値 #322
    max_hist = float(max(history)) if history else 0.5  # 仮の値 #322
    head = [
        ctx.index / total,
        min(ctx.lap, 5) / 5.0,
        min(ctx.rejected_count, 64) / 64.0,
        ctx.remaining / total,
        ctx.elapsed_ratio,
        mean_hist,
        max_hist,
    ]
    return np.asarray(head + move_features(ctx.move), dtype=np.float32)


# {
#   "責務": {"LearnedAcceptModel": "学習済み MLP の重みを持ち、numpy で P(YES) を返す判定器"},
#   "処理": ["入力を隠れ層へ通し、ReLU の後に sigmoid を掛ける"],
#   "フィールド": {"w1": "入力から隠れ層への重み", "b1": "隠れ層のバイアス", "w2": "隠れ層から出力への重み", "b2": "出力のバイアス"},
#   "補足": ["学習は torch で行い、推論に torch を使わない"]
# }
@dataclass(frozen=True)
class LearnedAcceptModel:
    w1: np.ndarray
    b1: np.ndarray
    w2: np.ndarray
    b2: np.ndarray

    # {
    #   "責務": {"predict_ctx": "質問文脈に対する P(YES) を返す"},
    #   "引数": {"ctx": "QuestionContext"},
    #   "戻り値": "0.0 以上 1.0 以下の float",
    #   "副作用": ["なし"]
    # }
    def predict_ctx(self, ctx: QuestionContext) -> float:
        x = question_features(ctx)
        hidden = np.maximum(x @ self.w1 + self.b1, 0.0)
        logit = float(hidden @ self.w2 + self.b2[0])
        return 1.0 / (1.0 + float(np.exp(-logit)))

    # {
    #   "責務": {"accept_value": "選択器の判定器インターフェースとして P(YES) を返す"},
    #   "引数": {"ctx": "QuestionContext"},
    #   "戻り値": "float",
    #   "副作用": ["なし"]
    # }
    def accept_value(self, ctx: QuestionContext) -> float:
        return self.predict_ctx(ctx)

    # {
    #   "責務": {"to_dict": "重みを JSON へ書ける dict にする"},
    #   "引数": {},
    #   "戻り値": "重みの list を持つ dict",
    #   "副作用": ["なし"]
    # }
    def to_dict(self) -> dict:
        return {name: getattr(self, name).tolist() for name in ("w1", "b1", "w2", "b2")}

    # {
    #   "責務": {"from_dict": "to_dict の結果から判定器を作る"},
    #   "引数": {"data": "to_dict の dict"},
    #   "戻り値": "LearnedAcceptModel",
    #   "副作用": ["なし"]
    # }
    @classmethod
    def from_dict(cls, data: dict) -> "LearnedAcceptModel":
        return cls(*(np.asarray(data[name], dtype=np.float32) for name in ("w1", "b1", "w2", "b2")))


# {
#   "責務": {"make_labels": "教師値と対局結果から、候補 1 つの学習ラベルを作る"},
#   "処理": ["反事実: 候補の教師値が最大値から許容差以内なら 1、それ以外は 0", "対局結果: 対局の結果（0 から 1）を使う", "混合: 両者の重み付き和"],
#   "引数": {"value": "候補の教師値", "best": "その局面の教師値の最大", "result": "対局結果（0 負け、0.5 引き分け、1 勝ち）", "mode": "ラベルの種類"},
#   "戻り値": "0.0 以上 1.0 以下の float",
#   "副作用": ["なし"],
#   "補足": ["対局結果の候補への配分は、候補の教師値 / 最大教師値 に比例させる（TD 風の近似）"]
# }
def make_label(value: float, best: float, result: float, mode: str) -> float:
    counterfactual = 1.0 if value >= best - REGRET_EPSILON else 0.0
    share = value / best if best > 0 else 0.0
    game = min(1.0, max(0.0, result * share))
    if mode == LABEL_COUNTERFACTUAL:
        return counterfactual
    if mode == LABEL_GAME_RESULT:
        return game
    if mode == LABEL_MIXED:
        return GAME_LABEL_WEIGHT * counterfactual + (1 - GAME_LABEL_WEIGHT) * game  # 仮の値 #322
    raise ValueError(f"未知のラベルです: {mode}")


# {
#   "責務": {"build_samples": "局面群から、候補ごとの (特徴, ラベル) の行列を作る"},
#   "処理": ["各局面を正準順序で 1 周ずつ見る", "拒否履歴は predictor の出力（無ければ空）で作る", "候補ごとに特徴とラベルを記録する"],
#   "引数": {"positions": "(合法手の list, 教師値 dict, 対局結果) の list", "mode": "ラベルの種類", "predictor": "拒否履歴を作る判定器（None で履歴なし）"},
#   "戻り値": "(X の numpy 配列, y の numpy 配列)",
#   "副作用": ["なし"],
#   "補足": ["教師値は学習時だけ使い、推論時の入力には入らない"]
# }
def build_samples(
    positions: Sequence[tuple],
    mode: str,
    predictor: Optional[Callable[[QuestionContext], float]] = None,
) -> tuple[np.ndarray, np.ndarray]:
    rows: list[np.ndarray] = []
    labels: list[float] = []
    for moves, teacher, result in positions:
        ordered = canonical_order(moves)
        best = max(teacher[move.label()] for move in ordered)
        history: list[float] = []
        question_number = 0
        for lap in range(1, TRAINED_LAPS + 1):
            for index, move in enumerate(ordered):
                question_number += 1
                ctx = QuestionContext(
                    move=move,
                    index=index,
                    lap=lap,
                    question_number=question_number,
                    rejected_count=len(history),
                    remaining=len(ordered) - index - 1,
                    elapsed_ratio=0.0,
                    rejected_values=tuple(history),
                    remaining_moves=tuple(ordered[index + 1:]),
                )
                rows.append(question_features(ctx))
                # 反事実の教師で「この候補で YES を出すべきだったか」を作る
                labels.append(make_label(teacher[move.label()], best, result, mode))
                if predictor is not None:
                    history.append(predictor(ctx))
                else:
                    history.append(0.5)  # 仮の値 #322（履歴が無い時の既定）
    return np.stack(rows).astype(np.float32), np.asarray(labels, dtype=np.float32)


# {
#   "責務": {"fit_accept_model": "特徴と教師ラベルから小さな MLP を学習し、numpy の判定器を返す"},
#   "処理": ["learning_core の Device を解決する（GPU 優先、無ければ CPU）", "BCE で学習する", "重みを numpy へ書き出す"],
#   "引数": {"features": "X の行列", "labels": "y の列", "device": "要求デバイス（auto/cpu/gpu/None）", "epochs": "エポック数", "seed": "乱数 seed"},
#   "戻り値": "(LearnedAcceptModel, torch のモジュール, Device の記録 dict)",
#   "エラー": ["torch が無い時は RuntimeError（learning_core の案内を含む）"],
#   "副作用": ["torch の乱数 seed を設定する"]
# }
def fit_accept_model(
    features: np.ndarray,
    labels: np.ndarray,
    device: Optional[str] = None,
    epochs: int = EPOCHS,
    seed: int = 0,
) -> tuple[LearnedAcceptModel, Any, dict]:
    from learning_core.device import resolve_device

    resolved = resolve_device(device)
    torch = resolved.torch
    torch.manual_seed(seed)
    net = torch.nn.Sequential(
        torch.nn.Linear(features.shape[1], HIDDEN_WIDTH),
        torch.nn.ReLU(),
        torch.nn.Linear(HIDDEN_WIDTH, 1),
    ).to(resolved.torch_device)
    optimizer = torch.optim.Adam(net.parameters(), lr=LEARNING_RATE)
    x = torch.tensor(features, dtype=torch.float32, device=resolved.torch_device)
    y = torch.tensor(labels, dtype=torch.float32, device=resolved.torch_device).reshape(-1, 1)
    loss_fn = torch.nn.BCEWithLogitsLoss()
    for _ in range(epochs):
        optimizer.zero_grad()
        loss = loss_fn(net(x), y)
        loss.backward()
        optimizer.step()
    weights = {name: param.detach().cpu().numpy() for name, param in net.named_parameters()}
    model = LearnedAcceptModel(
        w1=weights["0.weight"].T.astype(np.float32),
        b1=weights["0.bias"].astype(np.float32),
        w2=weights["2.weight"].reshape(-1).astype(np.float32),
        b2=weights["2.bias"].reshape(-1).astype(np.float32),
    )
    return model, net, resolved.describe()


# {
#   "責務": {"train_accept_model": "2 段階の学習（拒否履歴なし → 履歴つき）で判定器を作る"},
#   "処理": ["第 1 段で履歴なしの特徴を学習する", "第 1 段の出力を拒否履歴にして第 2 段の特徴を作る", "第 2 段の判定器と記録を返す"],
#   "引数": {"positions": "学習用の局面群", "mode": "ラベルの種類", "device": "要求デバイス", "epochs": "エポック数", "seed": "乱数 seed"},
#   "戻り値": "(LearnedAcceptModel, torch のモジュール, Device の記録 dict)",
#   "副作用": ["torch を使い学習する"]
# }
def train_accept_model(
    positions: Sequence[tuple],
    mode: str = LABEL_MIXED,
    device: Optional[str] = None,
    epochs: int = EPOCHS,
    seed: int = 0,
) -> tuple[LearnedAcceptModel, Any, dict]:
    features, labels = build_samples(positions, mode)
    stage1, _, _ = fit_accept_model(features, labels, device, epochs, seed)
    features2, labels2 = build_samples(positions, mode, predictor=stage1.accept_value)
    return fit_accept_model(features2, labels2, device, epochs, seed)


# {
#   "責務": {"learned_scorer": "学習した判定器から、先に問う順序の点数を作る"},
#   "処理": ["拒否履歴の無い初期文脈で候補の P(YES) を求める"],
#   "引数": {"model": "LearnedAcceptModel", "candidate_count": "局面の合法手数"},
#   "戻り値": "Move を受け取り float を返す関数",
#   "副作用": ["なし"],
#   "補足": ["順序は先に問う順だけを決め、YES / NO は逐次判定が決める"]
# }
def learned_scorer(model: LearnedAcceptModel, candidate_count: int) -> Callable[[Move], float]:
    def score(move: Move) -> float:
        ctx = QuestionContext(
            move=move, index=0, lap=1, question_number=1, rejected_count=0,
            remaining=candidate_count - 1, elapsed_ratio=0.0,
        )
        return model.predict_ctx(ctx)

    return score


# {
#   "責務": {"learned_continue_value": "残りの候補を 1 つ問う時の期待される受理確率（継続価値）を作る"},
#   "処理": ["残りの各候補の P(YES) を判定器で求める", "その平均を継続価値として返す（残りが無ければ 0.0）"],
#   "引数": {"model": "LearnedAcceptModel"},
#   "戻り値": "QuestionContext を受け取り 0.0 以上 1.0 以下の float を返す関数",
#   "副作用": ["なし"],
#   "補足": ["平均は「次に 1 つ問った時の期待値」であり、残り全体の最大を取らないため全候補の argmax にならない", "残りの候補数に比例して計算する"]
# }
def learned_continue_value(model: LearnedAcceptModel) -> Callable[[QuestionContext], float]:
    def continue_value(ctx: QuestionContext) -> float:
        if not ctx.remaining_moves:
            return 0.0
        total = 0.0
        for move in ctx.remaining_moves:
            later = dataclasses.replace(ctx, move=move, remaining_moves=())
            total += model.predict_ctx(later)
        return total / len(ctx.remaining_moves)

    return continue_value


# {
#   "責務": {"select_threshold": "事前登録した閾値の候補から、検証局面で効用が最大の閾値を選ぶ"},
#   "処理": ["閾値ごとに逐次選択を行う", "効用は選んだ手の教師値から質問数のコストを引いた値", "同点は小さい閾値を選ぶ"],
#   "引数": {"model": "LearnedAcceptModel", "positions": "検証用の局面群", "grid": "閾値の候補"},
#   "戻り値": "(最良の閾値, 閾値ごとの平均効用の dict)",
#   "副作用": ["なし"]
# }
def select_threshold(
    model: LearnedAcceptModel,
    positions: Sequence[tuple],
    grid: Sequence[float] = THRESHOLD_GRID,
) -> tuple[float, dict]:
    table: dict = {}
    for threshold in grid:
        config = SelectorConfig(
            deadline_ms=None,
            threshold=lambda ctx, t=threshold: t,
        )
        utilities = []
        for moves, teacher, _ in positions:
            decision = select_move(moves, model, config)
            chosen = teacher[decision.move.label()] if decision.move else 0.0
            utilities.append(chosen - QUESTION_COST * len(decision.questions))
        table[threshold] = sum(utilities) / len(utilities)
    best = max(grid, key=lambda t: (table[t], -t))
    return best, table


# {
#   "責務": {"evaluate_policy": "判定器と設定で局面群を選び、教師値と計測値を返す"},
#   "処理": ["各局面を逐次選択する", "選んだ手の教師値、質問数、fallback、全NO、最初の候補 YES を集計する"],
#   "引数": {"positions": "評価用の局面群", "model": "判定器", "config": "SelectorConfig", "method": "順序", "scorer": "learned 順序の点数関数"},
#   "戻り値": "集計 dict（mean_value、avg_questions、fallback_rate、all_no_rate、first_yes_rate）",
#   "副作用": ["なし"]
# }
def evaluate_policy(
    positions: Sequence[tuple],
    model: Any,
    config: SelectorConfig,
    method: str,
    scorer: Optional[Callable[[Move], float]] = None,
) -> dict:
    values, questions, fallbacks, all_no, first_yes = [], [], 0, 0, 0
    for moves, teacher, _ in positions:
        decision = select_move(moves, model, config, method, scorer=scorer)
        values.append(teacher[decision.move.label()] if decision.move else 0.0)
        questions.append(len(decision.questions))
        fallbacks += 1 if decision.is_fallback else 0
        all_no += 1 if decision.laps >= 2 else 0
        first_yes += 1 if decision.questions and decision.questions[0].answer == "YES" else 0
    count = max(1, len(positions))
    return {
        "mean_value": sum(values) / count,
        "avg_questions": sum(questions) / count,
        "fallback_rate": fallbacks / count,
        "all_no_rate": all_no / count,
        "first_yes_rate": first_yes / count,
    }


# {
#   "責務": {"synthetic_positions": "教師値と対局結果を持つ検証用の局面群を作る（実対局の代わりの合成データ）"},
#   "処理": ["隠れた重みで教師値を決める", "候補数と候補の手を seed で作る", "対局結果は教師値の最大が 0.5 以上なら勝ち、それ以外は負けとする"],
#   "引数": {"count": "局面数", "seed": "乱数 seed"},
#   "戻り値": "(合法手, 教師値 dict, 対局結果) の list",
#   "副作用": ["なし"],
#   "補足": ["合成データであり、実局面の棋力の証拠ではない。実対局の評価は依存: #217、#16"]
# }
def synthetic_positions(count: int, seed: int = 0) -> list[tuple]:
    rng = random.Random(seed)
    hidden = [rng.gauss(0.0, 1.0) for _ in range(move_feature_width())]
    positions = []
    for _ in range(count):
        size = rng.randint(6, 16)
        moves: list[Move] = []
        seen: set = set()
        while len(moves) < size:
            to_sq = rng.randrange(BOARD_SQUARES)
            if rng.random() < 0.2:
                move = Move(to_sq=to_sq, drop_piece=rng.choice(["P", "L", "N"]))
            else:
                from_sq = rng.randrange(BOARD_SQUARES)
                move = Move(to_sq=to_sq, from_sq=from_sq, promote=rng.random() < 0.2)
            if move not in seen and move.from_sq != move.to_sq:
                seen.add(move)
                moves.append(move)
        teacher = {}
        for move in moves:
            score = sum(w * f for w, f in zip(hidden, move_features(move)))
            teacher[move.label()] = 1.0 / (1.0 + math.exp(-(score + rng.gauss(0.0, 0.1))))
        best = max(teacher.values())
        positions.append((moves, teacher, 1.0 if best >= 0.5 else 0.0))
    return positions


# {
#   "責務": {"move_feature_width": "move_features が返す長さを返す"},
#   "処理": ["固定の 1 手を作って長さを数える"],
#   "引数": {},
#   "戻り値": "int",
#   "副作用": ["なし"]
# }
def move_feature_width() -> int:
    return len(move_features(Move(to_sq=0, from_sq=1)))


# {
#   "責務": {"model_summary_json": "判定器の重みの要約を JSON 文字列にする（記録用）"},
#   "処理": ["重みの形と総和を並べる"],
#   "引数": {"model": "LearnedAcceptModel"},
#   "戻り値": "JSON 文字列",
#   "副作用": ["なし"]
# }
def model_summary_json(model: LearnedAcceptModel) -> str:
    return json.dumps(
        {"input": int(model.w1.shape[0]), "hidden": int(model.w1.shape[1]),
         "weight_sum": round(float(model.w1.sum() + model.w2.sum()), 6)},
        ensure_ascii=False, sort_keys=True,
    )


# {
#   "責務": {"counterfactual_report": "1 回の選択について、選んだ手と残りの候補の教師値から後悔量を求める"},
#   "処理": ["選んだ手の教師値を求める", "正準順序で後ろに残っていた候補の最大（未質問の最良）を求める", "全候補の最大（最良の代替）との差を後悔量として返す"],
#   "引数": {"moves": "合法手の列", "teacher": "候補ラベルから教師値への dict", "decision": "選択結果 Decision"},
#   "戻り値": "chosen, best_alternative, best_unseen_later, regret を持つ dict（手が無ければ None）",
#   "副作用": ["なし"],
#   "補足": ["後悔量は 0 以上。学習時の評価専用で、推論の入力には使わない"]
# }
def counterfactual_report(moves: Sequence[Move], teacher: dict, decision: Any) -> Optional[dict]:
    if decision.move is None:
        return None
    ordered = canonical_order(moves)
    chosen_value = teacher[decision.move.label()]
    best_alternative = max(teacher[move.label()] for move in ordered)
    position = ordered.index(decision.move)
    later = ordered[position + 1:]
    best_unseen = max((teacher[move.label()] for move in later), default=chosen_value)
    return {
        "chosen": chosen_value,
        "best_alternative": best_alternative,
        "best_unseen_later": best_unseen,
        "regret": max(0.0, best_alternative - chosen_value),
    }


# {
#   "責務": {"run_benchmark": "事前登録した分割で学習・閾値選択・評価を行い、指標を返す"},
#   "処理": ["局面を先頭 SPLIT_TRAIN_RATIO を学習、残りを評価に分ける", "学習局面で判定器を学習し、閾値を選ぶ", "評価局面で canonical と learned 順序、固定閾値と継続価値を比べる"],
#   "引数": {"count": "局面数", "seed": "局面の seed", "mode": "ラベルの種類", "device": "要求デバイス", "epochs": "エポック数"},
#   "戻り値": "学習の記録と評価結果の dict",
#   "副作用": ["torch を使い学習する"],
#   "補足": ["合成局面での結果であり、実対局の棋力の証拠ではない（依存: #217、#16）"]
# }
def run_benchmark(count: int, seed: int = 0, mode: str = LABEL_MIXED, device: Optional[str] = None, epochs: int = EPOCHS) -> dict:
    positions = synthetic_positions(count, seed)
    cut = max(1, int(len(positions) * SPLIT_TRAIN_RATIO))
    train, test = positions[:cut], positions[cut:]
    model, _, device_record = train_accept_model(train, mode=mode, device=device, epochs=epochs, seed=seed)
    threshold, table = select_threshold(model, train)
    fixed = hk.SelectorConfig(threshold=lambda ctx: threshold, deadline_ms=None)
    with_cont = hk.SelectorConfig(threshold=lambda ctx: threshold, continue_value=learned_continue_value(model), deadline_ms=None)
    scorer = learned_scorer(model, 16)
    return {
        "device": device_record,
        "threshold": threshold,
        "threshold_table": table,
        "canonical_fixed": evaluate_policy(test, model, fixed, hk.ORDER_CANONICAL),
        "canonical_continue": evaluate_policy(test, model, with_cont, hk.ORDER_CANONICAL),
        "learned_order": evaluate_policy(test, model, with_cont, hk.ORDER_LEARNED, scorer=scorer),
        "train_count": len(train),
        "test_count": len(test),
    }
