#!/usr/bin/env python3
"""探索順序（move ordering）を探索の結果から学習する v1 の学習器と評価 CLI。

探索トレース（ノードごとの全合法手・特徴・cutoff を起こした手・PV 入りの印）から、
cutoff を起こす手・PV に入る手を教師として線形ロジスティック回帰で優先度を学ぶ。
history 表は cutoff の結果から手ごとの得点を積み上げ、経験からの調整を行う。
盤面や局面は知らず、呼び出し側が与えた数値の特徴だけを使うため、ゲームに依存しない。
"""

from __future__ import annotations

import argparse
import json
import math
import random
import sys
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Tuple

# 教師として使える target。これ以外はエラーにする（既定値は作らない）。
TARGETS = ("cutoff", "pv_in")
# 保存する学習器の種類の名前。
MODEL_KIND = "linear_move_orderer_v1"
# 終了コード。
EXIT_OK = 0
EXIT_INPUT_ERROR = 2


# {
#   "責務": {"OrderingError": "学習・評価・入力の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"OrderingError": "トレースの形式不備、target の不正、学習に使える例の不足のとき送出される"}
# }
class OrderingError(ValueError):
    pass


# {
#   "責務": {"Move": "探索トレース中の1手（手の名前・数値の特徴・PV 入りの印）を表す"},
#   "フィールド": {
#     "move": "手を表す文字列（ノード内で一意）",
#     "features": "手の数値特徴（名前から有限の数値への辞書）",
#     "in_pv": "その手が PV に入っていたか"
#   },
#   "補足": ["特徴の名前は呼び出し側が決める（例: history、is_capture、is_tt_move）"]
# }
@dataclass(frozen=True)
class Move:
    move: str
    features: Dict[str, float]
    in_pv: bool


# {
#   "責務": {"Node": "探索トレースの1ノード（全合法手・探索深さ・cutoff を起こした手）を表す"},
#   "フィールド": {
#     "node_id": "ノードの識別子",
#     "depth": "そのノードを探索した残り深さ（1以上）",
#     "moves": "基準の順序（探索エンジンが今使っている順）で並んだ全合法手",
#     "cutoff_move": "cutoff を起こした手。cutoff が無かったノードでは None"
#   },
#   "補足": ["moves は基準の順序を兼ねる。cutoff が無いノードは cutoff の教師に使わない"]
# }
@dataclass(frozen=True)
class Node:
    node_id: str
    depth: int
    moves: Tuple[Move, ...]
    cutoff_move: Optional[str] = field(default=None)


# {
#   "責務": {"check_features": "手の特徴が有限の数値だけの辞書か検査する"},
#   "処理": ["辞書か検査する", "キーが文字列か検査する", "bool を除く数値か検査する", "有限な値か検査する"],
#   "引数": {"features": "検査する特徴", "where": "エラー文に出す場所の名前"},
#   "戻り値": {"features": "検査を通った特徴の辞書（値は float）"},
#   "エラー": {"OrderingError": "辞書でない、キーが文字列でない、数値でない、bool、または有限でない値のとき"}
# }
def check_features(features: object, where: str) -> Dict[str, float]:
    if not isinstance(features, dict):
        raise OrderingError(f"{where} の特徴は辞書で指定してください")
    result: Dict[str, float] = {}
    for key, value in features.items():
        if not isinstance(key, str):
            raise OrderingError(f"{where} の特徴名は文字列で指定してください: {key!r}")
        if isinstance(value, bool) or not isinstance(value, (int, float)):
            raise OrderingError(f"{where} の特徴 {key} は数値で指定してください: {value!r}")
        if not math.isfinite(float(value)):
            raise OrderingError(f"{where} の特徴 {key} は有限な値で指定してください: {value!r}")
        result[key] = float(value)
    return result


# {
#   "責務": {"parse_node": "JSON から読んだ1ノードの辞書を検査して Node にする"},
#   "処理": ["node_id・depth・moves・cutoff_move の型を検査する", "depth が 1 以上の整数か検査する", "各手の名前・特徴・in_pv を検査する", "手の名前がノード内で一意か検査する", "cutoff_move が None か moves の中の手か検査する"],
#   "引数": {"raw": "JSON の1ノード分の辞書", "where": "エラー文に出す場所（行番号など）"},
#   "戻り値": {"node": "検査を通った Node"},
#   "エラー": {"OrderingError": "項目の欠落・型不正・depth の不正・手名の重複・cutoff_move が手にないとき"}
# }
def parse_node(raw: object, where: str) -> Node:
    if not isinstance(raw, dict):
        raise OrderingError(f"{where}: ノードは JSON のオブジェクトで指定してください")
    node_id = raw.get("node_id")
    if not isinstance(node_id, str) or not node_id:
        raise OrderingError(f"{where}: node_id は空でない文字列で指定してください")
    depth = raw.get("depth")
    if isinstance(depth, bool) or not isinstance(depth, int) or depth < 1:
        raise OrderingError(f"{where}: depth は 1 以上の整数で指定してください: {depth!r}")
    raw_moves = raw.get("moves")
    if not isinstance(raw_moves, list) or not raw_moves:
        raise OrderingError(f"{where}: moves は1つ以上の手の配列で指定してください")
    moves: List[Move] = []
    names: set = set()
    for index, item in enumerate(raw_moves):
        item_where = f"{where} の moves[{index}]"
        if not isinstance(item, dict):
            raise OrderingError(f"{item_where} は JSON のオブジェクトで指定してください")
        name = item.get("move")
        if not isinstance(name, str) or not name:
            raise OrderingError(f"{item_where} の move は空でない文字列で指定してください")
        if name in names:
            raise OrderingError(f"{where}: 手 {name} が重複しています")
        names.add(name)
        in_pv = item.get("in_pv")
        if not isinstance(in_pv, bool):
            raise OrderingError(f"{item_where} の in_pv は true または false で指定してください")
        features = check_features(item.get("features"), item_where)
        moves.append(Move(move=name, features=features, in_pv=in_pv))
    cutoff_move = raw.get("cutoff_move")
    if cutoff_move is not None and cutoff_move not in names:
        raise OrderingError(f"{where}: cutoff_move {cutoff_move!r} が moves にありません")
    return Node(node_id=node_id, depth=depth, moves=tuple(moves), cutoff_move=cutoff_move)


# {
#   "責務": {"read_trace": "探索トレース（JSON Lines）を読み、ノードの一覧にする"},
#   "処理": ["ファイルを1行ずつ読む", "空行は読み飛ばす", "各行を JSON として読み parse_node で検査する"],
#   "引数": {"path": "トレースのファイルパス"},
#   "戻り値": {"nodes": "ファイルの順に並んだ Node の一覧"},
#   "副作用": {"ファイル読込": "path を読む"},
#   "エラー": {"OrderingError": "JSON として読めない行、または形式が不正な行があったとき（行番号つき）"}
# }
def read_trace(path: Path) -> List[Node]:
    nodes: List[Node] = []
    with path.open("r", encoding="utf-8") as handle:
        for line_no, line in enumerate(handle, start=1):
            text = line.strip()
            if not text:
                continue
            where = f"{path} の {line_no} 行目"
            try:
                raw = json.loads(text)
            except json.JSONDecodeError as error:
                raise OrderingError(f"{where}: JSON として読めません: {error}") from error
            nodes.append(parse_node(raw, where))
    if not nodes:
        raise OrderingError(f"{path} にノードがありません")
    return nodes


# {
#   "責務": {"examples_for": "1ノードから、target に対応する (特徴, 教師) の例を作る"},
#   "処理": ["cutoff の target では cutoff が無いノードを除く", "cutoff の target では cutoff を起こした手を 1、それ以外を 0 とし、cutoff 以降の手は見ていないので含めない", "pv_in の target では全合法手を in_pv で 1 と 0 にする"],
#   "引数": {"node": "探索トレースの1ノード", "target": "cutoff または pv_in"},
#   "戻り値": {"examples": "(特徴の辞書, 教師 0 か 1) の一覧"},
#   "エラー": {"OrderingError": "target が未知のとき"}
# }
def examples_for(node: Node, target: str) -> List[Tuple[Dict[str, float], int]]:
    if target not in TARGETS:
        raise OrderingError(f"target は {', '.join(TARGETS)} のどれかで指定してください: {target!r}")
    examples: List[Tuple[Dict[str, float], int]] = []
    if target == "cutoff":
        if node.cutoff_move is None:
            return examples
        for move in node.moves:
            if move.move == node.cutoff_move:
                examples.append((move.features, 1))
            else:
                examples.append((move.features, 0))
        return examples
    for move in node.moves:
        examples.append((move.features, 1 if move.in_pv else 0))
    return examples


# {
#   "責務": {"_sigmoid": "実数を 0 から 1 の確率に写す（大きさによる桁落ちを避ける）"},
#   "処理": ["z が 0 以上か負かで式を分ける", "exp の引数を 0 以下に保つ"],
#   "引数": {"z": "線形和"},
#   "戻り値": {"p": "0 以上 1 以下の確率"}
# }
def _sigmoid(z: float) -> float:
    if z >= 0:
        return 1.0 / (1.0 + math.exp(-z))
    exp_z = math.exp(z)
    return exp_z / (1.0 + exp_z)


# {
#   "責務": {"LinearOrderer": "手の数値特徴の線形和で優先度を決める学習器"},
#   "フィールド": {
#     "target": "学習に使った target（cutoff または pv_in）",
#     "weights": "特徴名から重みへの辞書",
#     "bias": "切片"
#   },
#   "補足": ["学習前の重みは空で、score は切片だけを返す", "特徴が無い手は、その特徴の値を 0 として扱う"]
# }
@dataclass
class LinearOrderer:
    target: str
    weights: Dict[str, float] = field(default_factory=dict)
    bias: float = 0.0

    # {
    #   "責務": {"score": "1手の優先度（大きいほど先に探す）を返す"},
    #   "処理": ["重みのある特徴について、手の値との積を足す", "切片を足す"],
    #   "引数": {"features": "手の数値特徴"},
    #   "戻り値": {"score": "優先度の実数"}
    # }
    def score(self, features: Dict[str, float]) -> float:
        total = self.bias
        for name, weight in self.weights.items():
            total += weight * features.get(name, 0.0)
        return total

    # {
    #   "責務": {"order": "手の並べ替え順（元の添字の並び）を返す"},
    #   "処理": ["各手の score を求める", "score の大きい順に並べ、同点は元の順（基準の順序）を保つ"],
    #   "引数": {"moves": "基準の順序で並んだ手の一覧"},
    #   "戻り値": {"indices": "並べ替え後の元の添字の一覧"}
    # }
    def order(self, moves: Sequence[Move]) -> List[int]:
        scored = [(-self.score(move.features), index) for index, move in enumerate(moves)]
        scored.sort()
        return [index for _, index in scored]

    # {
    #   "責務": {"to_dict": "保存用の辞書にする"},
    #   "処理": ["種類・target・重み・切片を辞書にまとめる"],
    #   "引数": {},
    #   "戻り値": {"record": "JSON にできる辞書"}
    # }
    def to_dict(self) -> Dict[str, Any]:
        return {
            "kind": MODEL_KIND,
            "target": self.target,
            "weights": dict(sorted(self.weights.items())),
            "bias": self.bias,
        }

    # {
    #   "責務": {"from_dict": "保存された辞書から学習器を戻す"},
    #   "処理": ["種類と target を検査する", "重みを数値として検査する"],
    #   "引数": {"record": "to_dict で作った辞書"},
    #   "戻り値": {"orderer": "復元した学習器"},
    #   "エラー": {"OrderingError": "種類・target・重みが不正なとき"}
    # }
    @classmethod
    def from_dict(cls, record: Dict[str, Any]) -> "LinearOrderer":
        if record.get("kind") != MODEL_KIND:
            raise OrderingError(f"学習器の種類は {MODEL_KIND} で指定してください")
        target = record.get("target")
        if target not in TARGETS:
            raise OrderingError(f"target は {', '.join(TARGETS)} のどれかで指定してください: {target!r}")
        weights = check_features(record.get("weights", {}), "重み")
        bias = check_features({"bias": record.get("bias", 0.0)}, "切片")["bias"]
        return cls(target=target, weights=weights, bias=bias)


# {
#   "責務": {"train": "cutoff または pv_in の例を使い、線形ロジスティック回帰を確率的勾配降下で学習する"},
#   "処理": ["target の例を全ノードから集める", "正例と負例が両方あるか検査する", "例を seed つきの乱数で並べ替えて epochs 回回す", "各例で予測と教師の差から重みと切片を更新する（L2 罰則つき）"],
#   "引数": {"nodes": "学習に使う Node の一覧", "target": "cutoff または pv_in", "epochs": "全例を回す回数（1以上）", "learning_rate": "学習率（0より大きい）", "l2": "L2 罰則の係数（0以上）", "seed": "例の並べ替えの乱数種"},
#   "戻り値": {"orderer": "学習した LinearOrderer"},
#   "副作用": {},
#   "エラー": {"OrderingError": "例が無い、正例か負例が無い、または引数の値が範囲外のとき"}
# }
def train(
    nodes: Sequence[Node],
    target: str,
    epochs: int,
    learning_rate: float,
    l2: float,
    seed: int,
) -> LinearOrderer:
    if epochs < 1:
        raise OrderingError(f"epochs は 1 以上で指定してください: {epochs}")
    if not learning_rate > 0:
        raise OrderingError(f"learning_rate は 0 より大きい値で指定してください: {learning_rate}")
    if l2 < 0:
        raise OrderingError(f"l2 は 0 以上で指定してください: {l2}")
    examples: List[Tuple[Dict[str, float], int]] = []
    for node in nodes:
        examples.extend(examples_for(node, target))
    if not examples:
        raise OrderingError(f"target {target} の学習に使える例がありません")
    positives = sum(label for _, label in examples)
    if positives == 0 or positives == len(examples):
        raise OrderingError(f"target {target} には正例と負例の両方が必要です")

    weights: Dict[str, float] = {}
    bias = 0.0
    rng = random.Random(seed)
    order = list(range(len(examples)))
    for _ in range(epochs):
        rng.shuffle(order)
        for position in order:
            features, label = examples[position]
            z = bias
            for name, value in features.items():
                z += weights.get(name, 0.0) * value
            error = _sigmoid(z) - label
            for name, value in features.items():
                current = weights.get(name, 0.0)
                weights[name] = current - learning_rate * (error * value + l2 * current)
            bias -= learning_rate * error
    return LinearOrderer(target=target, weights=weights, bias=bias)


# {
#   "責務": {"HistoryTable": "探索の cutoff の結果から、手ごとの history 得点を積み上げる（経験からの調整）"},
#   "フィールド": {"scores": "手の名前から得点への辞書"},
#   "補足": ["cutoff を起こした手に depth の2乗を足す。depth が深いほど重く数える", "得点は学習データの範囲で積み上げるだけで、減衰はしない"]
# }
@dataclass
class HistoryTable:
    scores: Dict[str, float] = field(default_factory=dict)

    # {
    #   "責務": {"record_cutoff": "cutoff を起こした手の得点を depth の2乗だけ増やす"},
    #   "処理": ["depth が 1 以上の整数か検査する", "手の得点に depth の2乗を足す"],
    #   "引数": {"move": "cutoff を起こした手", "depth": "そのノードの残り深さ（1以上）"},
    #   "戻り値": [],
    #   "副作用": {"表の更新": "scores の該当の手を増やす"},
    #   "エラー": {"OrderingError": "depth が 1 未満または整数でないとき"}
    # }
    def record_cutoff(self, move: str, depth: int) -> None:
        if isinstance(depth, bool) or not isinstance(depth, int) or depth < 1:
            raise OrderingError(f"depth は 1 以上の整数で指定してください: {depth!r}")
        self.scores[move] = self.scores.get(move, 0.0) + depth * depth

    # {
    #   "責務": {"score": "手の history 得点を返す（記録が無い手は 0）"},
    #   "処理": ["表から得点を引く", "無ければ 0 を返す"],
    #   "引数": {"move": "手の名前"},
    #   "戻り値": {"score": "history 得点"}
    # }
    def score(self, move: str) -> float:
        return self.scores.get(move, 0.0)


# {
#   "責務": {"build_history": "学習に使うノードの cutoff から history 表を作る"},
#   "処理": ["cutoff を起こした手があるノードについて、その手と深さを記録する"],
#   "引数": {"nodes": "学習に使う Node の一覧"},
#   "戻り値": {"table": "作った HistoryTable"}
# }
def build_history(nodes: Sequence[Node]) -> HistoryTable:
    table = HistoryTable()
    for node in nodes:
        if node.cutoff_move is not None:
            table.record_cutoff(node.cutoff_move, node.depth)
    return table


# {
#   "責務": {"split_nodes": "ノードの並びを決まった規則で学習用と評価用に分ける"},
#   "処理": ["添字を test_every で割った余りが 0 のノードを評価用にする", "それ以外を学習用にする"],
#   "引数": {"nodes": "全ノードの一覧", "test_every": "何個に1個を評価用にするか（2以上）"},
#   "戻り値": {"train": "学習用の一覧", "test": "評価用の一覧"},
#   "エラー": {"OrderingError": "test_every が 2 未満のとき"}
# }
def split_nodes(nodes: Sequence[Node], test_every: int) -> Tuple[List[Node], List[Node]]:
    if test_every < 2:
        raise OrderingError(f"test_every は 2 以上で指定してください: {test_every}")
    train_nodes: List[Node] = []
    test_nodes: List[Node] = []
    for index, node in enumerate(nodes):
        if index % test_every == 0:
            test_nodes.append(node)
        else:
            train_nodes.append(node)
    return train_nodes, test_nodes


# {
#   "責務": {"evaluate": "cutoff が基準の順序と学習後の順序で何番目に来るかを比べる（nodes の代理指標）"},
#   "処理": ["cutoff を起こしたノードだけを対象にする", "基準の順序での cutoff の順位（1始まり）を数える", "学習後の順序での cutoff の順位を数える", "順位の平均と先頭（1番目）に来た割合を出す"],
#   "引数": {"nodes": "評価する Node の一覧", "orderer": "比べる学習器"},
#   "戻り値": {"report": "ノード数、基準と学習後の平均順位・先頭率を持つ辞書"},
#   "エラー": {"OrderingError": "cutoff を起こしたノードが1つも無いとき"}
# }
def evaluate(nodes: Sequence[Node], orderer: LinearOrderer) -> Dict[str, Any]:
    base_sum = 0
    learned_sum = 0
    base_top = 0
    learned_top = 0
    count = 0
    for node in nodes:
        if node.cutoff_move is None:
            continue
        cutoff_index = next(i for i, move in enumerate(node.moves) if move.move == node.cutoff_move)
        base_rank = cutoff_index + 1
        learned_order = orderer.order(node.moves)
        learned_rank = learned_order.index(cutoff_index) + 1
        base_sum += base_rank
        learned_sum += learned_rank
        base_top += 1 if base_rank == 1 else 0
        learned_top += 1 if learned_rank == 1 else 0
        count += 1
    if count == 0:
        raise OrderingError("評価に使える cutoff のあるノードがありません")
    return {
        "nodes": count,
        "baseline_mean_rank": base_sum / count,
        "learned_mean_rank": learned_sum / count,
        "baseline_top1_rate": base_top / count,
        "learned_top1_rate": learned_top / count,
    }


# {
#   "責務": {"run_train": "トレースを学習用と評価用に分け、学習・評価した結果を JSON にまとめて書く"},
#   "処理": ["トレースを読み、学習用と評価用に分ける", "学習用だけで学習器と history 表を作る", "評価用で基準と学習後の順位を比べる", "学習器・history・評価を1つの辞書にして out に書く"],
#   "引数": {"args": "parse_args の結果"},
#   "戻り値": {"summary": "書いた内容の辞書（標準出力へも出す）"},
#   "副作用": {"ファイル書込": "args.out に JSON を書く"},
#   "エラー": {"OrderingError": "入力や引数が不正、または学習・評価に必要な例が無いとき"}
# }
def run_train(args: argparse.Namespace) -> Dict[str, Any]:
    nodes = read_trace(Path(args.trace))
    train_nodes, test_nodes = split_nodes(nodes, args.test_every)
    orderer = train(
        train_nodes,
        args.target,
        epochs=args.epochs,
        learning_rate=args.learning_rate,
        l2=args.l2,
        seed=args.seed,
    )
    history = build_history(train_nodes)
    summary = {
        "target": args.target,
        "train_nodes": len(train_nodes),
        "test_nodes": len(test_nodes),
        "model": orderer.to_dict(),
        "history": dict(sorted(history.scores.items())),
        "evaluation": evaluate(test_nodes, orderer),
    }
    Path(args.out).write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding="utf-8")
    return summary


# {
#   "責務": {"parse_args": "CLI の引数を読む（学習・評価に使う値は既定値を置かず必須にする）"},
#   "処理": ["トレース・target・出力先を必須にする", "学習の回数・学習率・L2・乱数種・評価用の間隔を指定させる"],
#   "引数": {"argv": "コマンドラインの引数の配列"},
#   "戻り値": {"args": "読んだ引数"}
# }
def parse_args(argv: Optional[Sequence[str]]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="探索トレースから探索順序の学習器を作り、cutoff の順位を評価する")
    parser.add_argument("--trace", required=True, help="探索トレース（JSON Lines）")
    parser.add_argument("--target", required=True, choices=TARGETS, help="教師: cutoff または pv_in")
    parser.add_argument("--out", required=True, help="結果の JSON の出力先")
    parser.add_argument("--epochs", type=int, required=True, help="全例を回す回数（1以上）")
    parser.add_argument("--learning-rate", type=float, required=True, help="学習率（0より大きい）")
    parser.add_argument("--l2", type=float, required=True, help="L2 罰則の係数（0以上）")
    parser.add_argument("--seed", type=int, required=True, help="例の並べ替えの乱数種")
    parser.add_argument("--test-every", type=int, required=True, help="何ノードに1つを評価用にするか（2以上）")
    return parser.parse_args(argv)


# {
#   "責務": {"main": "CLI を実行し、終了コードを返す"},
#   "処理": ["引数を読む", "学習と評価を行い、結果を標準出力に出す", "入力の不備は利用者向けの文を標準エラーに出して終了コード 2 を返す"],
#   "引数": {"argv": "コマンドラインの引数（省略時は実行時の引数）"},
#   "戻り値": {"code": "終了コード（成功 0、入力エラー 2）"},
#   "副作用": {"標準出力": "結果の JSON を出す", "標準エラー": "エラー文を出す", "ファイル書込": "--out に JSON を書く"}
# }
def main(argv: Optional[Sequence[str]] = None) -> int:
    args = parse_args(argv)
    try:
        summary = run_train(args)
    except (OrderingError, OSError) as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_INPUT_ERROR
    print(json.dumps(summary, ensure_ascii=False, indent=2))
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
