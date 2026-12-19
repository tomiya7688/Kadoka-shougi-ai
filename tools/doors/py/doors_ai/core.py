"""Doorsへようこそ（#320）の中核: 低水準入力の平面化、行動の復号、C++ ツールとの橋渡し、モデルの読込、直接方策と固定予算探索。

評価知識（駒価値・王の安全など）は入れない。入力は盤・持駒・手番のトークンだけ。
学習器は tools/learning_core（PyTorch、GPU 自動、CPU フォールバック）を使う（Issue #428）。
"""

from __future__ import annotations

import json
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Tuple

import numpy as np

TOOLS_DIR = Path(__file__).resolve().parents[3]
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

from learning_core.models import ModelSpec, build_model  # noqa: E402

# 盤のマス数（筋9×段9）
SQUARES = 81
# 駒トークンの種類（空を含む 0〜28）
PIECE_TOKENS = 29
# 持駒の枚数の要素数（先手7＋後手7）
HAND_SLOTS = 14
# 入力の面の数: 駒の one-hot 29 + 持駒の枚数 14 + 手番 1
PLANES = PIECE_TOKENS + HAND_SLOTS + 1
# 入力の形（C, H, W）。H と W は盤の筋と段
IN_SHAPE: Tuple[int, int, int] = (PLANES, 9, 9)
# 持駒の枚数を 0〜1 に収めるための上限（各駒種の最大枚数の目安）。#320 の初期値
HAND_SCALE = 18.0
# 盤上の移動の行動数と、駒打ちの開始番号
BOARD_ACTIONS = SQUARES * SQUARES * 2
DROP_OFFSET = BOARD_ACTIONS
# 方策の出力次元（kadoka_doors_encoder の kPolicyActionCount と一致）
POLICY_DIM = BOARD_ACTIONS + SQUARES * 7

# この行数以下の入力は 1 スレッドで推論する（#320 の初期値）
SMALL_BATCH_ROWS = 16

# 大きさの既定（ResNet の幅・深さ・ヘッド数）。#320 の初期値。実データでの調整は #320 で行う（large・experimental の値も #320 の初期値）
SIZE_PRESETS: Dict[str, Dict[str, int]] = {
    "tiny": {"width": 16, "depth": 2, "heads": 2},
    "small": {"width": 32, "depth": 2, "heads": 4},
    "standard": {"width": 64, "depth": 4, "heads": 4},
    "large": {"width": 128, "depth": 8, "heads": 8},
    "experimental": {"width": 256, "depth": 12, "heads": 8},
}
# 1 エポックの全量学習をする大きさ。large・experimental は 1 ステップの計測だけにする（CPU 時間の制約。#320）
FULL_TRAIN_SIZES = ("tiny", "small", "standard")


# {
#   "責務": {"encode_planes": "C++ ツールの局面レコードを、学習器の入力（PLANES×81 の平坦な float32）へ変換する"},
#   "処理": [
#     "盤の各マスの駒トークンを one-hot の面にする",
#     "持駒の枚数を HAND_SCALE で割り、14 面の一様な値にする",
#     "手番を 1 面にする",
#     "(C, H, W) の順に平坦化する"
#   ],
#   "引数": {"record": "board（81）・hand（14）・side を持つ辞書"},
#   "戻り値": {"x": "PLANES*81 要素の float32 配列"},
#   "副作用": "なし"
# }
def encode_planes(record: Dict[str, Any]) -> np.ndarray:
    planes = np.zeros((PLANES, SQUARES), dtype=np.float32)
    for square, token in enumerate(record["board"]):
        planes[int(token), square] = 1.0
    for slot, count in enumerate(record["hand"]):
        planes[PIECE_TOKENS + slot, :] = float(count) / HAND_SCALE
    planes[PLANES - 1, :] = float(record["side"])
    return planes.reshape(-1)


# {
#   "責務": {"encode_batch": "複数の局面レコードを入力行列にする"},
#   "処理": ["各レコードを encode_planes で変換し、行に積む"],
#   "引数": {"records": "局面レコードの列"},
#   "戻り値": {"x": "(N, PLANES*81) の float32 行列。N が 0 なら (0, PLANES*81)"},
#   "副作用": "なし"
# }
def encode_batch(records: Sequence[Dict[str, Any]]) -> np.ndarray:
    if not records:
        return np.zeros((0, PLANES * SQUARES), dtype=np.float32)
    return np.stack([encode_planes(r) for r in records]).astype(np.float32)


# {
#   "責務": {"decode_action": "行動番号を、移動元・移動先・成りまたは駒打ちの内容へ戻す"},
#   "処理": ["盤上の移動は番号から移動元・移動先・成りを求める", "駒打ちは番号から移動先と持駒の並び（歩香桂銀金角飛）を求める"],
#   "引数": {"index": "0 以上 POLICY_DIM 未満の行動番号"},
#   "戻り値": {"action": "kind（board / drop）と各フィールドを持つ辞書"},
#   "エラー": {"ValueError": "範囲外の番号"}
# }
def decode_action(index: int) -> Dict[str, Any]:
    if not 0 <= index < POLICY_DIM:
        raise ValueError(f"行動番号が範囲外です: {index}")
    if index < BOARD_ACTIONS:
        promote = index % 2
        pair = index // 2
        return {"kind": "board", "from": pair // SQUARES, "to": pair % SQUARES, "promote": bool(promote)}
    rest = index - DROP_OFFSET
    return {"kind": "drop", "to": rest // 7, "hand_slot": rest % 7}


# {
#   "責務": {"DoorsTool": "C++ の doors_tool を常駐させ、局面の符号化を 1 行ずつ問い合わせる"},
#   "フィールド": {"proc": "subprocess.Popen（encode モード）"}
# }
class DoorsTool:
    # {
    #   "責務": {"__init__": "encode モードの doors_tool を起動する"},
    #   "処理": ["実行ファイルを subprocess で開き、標準入出力をパイプにする"],
    #   "引数": {"binary": "kadoka_doors_tool の実行ファイルのパス"},
    #   "戻り値": [],
    #   "副作用": {"プロセス": "doors_tool を 1 つ起動する"}
    # }
    def __init__(self, binary: str) -> None:
        self.binary = binary
        self.proc = subprocess.Popen(
            [binary, "encode"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1
        )

    # {
    #   "責務": {"encode": "SFEN 1 局面を符号化し、合法手と子局面の JSON を返す"},
    #   "処理": ["SFEN を 1 行送る", "1 行の JSON を読んで辞書にする"],
    #   "引数": {"sfen": "局面の SFEN"},
    #   "戻り値": {"record": "sfen・board・hand・side・terminal・legal・children を持つ辞書"},
    #   "エラー": {"RuntimeError": "ツールが応答しない、または不正な SFEN"}
    # }
    def encode(self, sfen: str) -> Dict[str, Any]:
        assert self.proc.stdin is not None and self.proc.stdout is not None
        self.proc.stdin.write(sfen + "\n")
        self.proc.stdin.flush()
        line = self.proc.stdout.readline()
        if not line:
            raise RuntimeError("doors_tool が応答しません（不正な SFEN の可能性）")
        return json.loads(line)

    # {
    #   "責務": {"close": "常駐プロセスを終了する"},
    #   "処理": ["標準入力を閉じ、プロセスの終了を待つ"],
    #   "引数": {},
    #   "戻り値": [],
    #   "副作用": {"プロセス": "doors_tool を終了する"}
    # }
    def close(self) -> None:
        if self.proc.stdin is not None:
            self.proc.stdin.close()
        self.proc.wait()


# {
#   "責務": {"selfplay_records": "doors_tool の selfplay でランダム自己対局のレコードを得る"},
#   "処理": ["selfplay モードを subprocess で実行する", "出力の各行を JSON にする"],
#   "引数": {"binary": "実行ファイル", "games": "対局数", "seed": "乱数 seed", "max_plies": "最大手数（超えたら引き分け）"},
#   "戻り値": {"records": "局面レコードの列（board・hand・side・legal・chosen・z）"},
#   "副作用": {"プロセス": "doors_tool を 1 回実行する"},
#   "エラー": {"RuntimeError": "ツールが失敗した"}
# }
def selfplay_records(binary: str, games: int, seed: int, max_plies: int) -> List[Dict[str, Any]]:
    done = subprocess.run(
        [binary, "selfplay", str(games), str(seed), str(max_plies)],
        capture_output=True,
        text=True,
        check=False,
    )
    if done.returncode != 0:
        raise RuntimeError(f"自己対局の生成に失敗しました: {done.stderr.strip()}")
    return [json.loads(line) for line in done.stdout.splitlines() if line.strip()]


# {
#   "責務": {"ModelHandle": "学習済みのモデルと、その入力・出力の変換をまとめる"},
#   "フィールド": {"model": "PyTorch のモデル（eval 済み）", "torch": "torch モジュール", "device": "torch.device"}
# }
@dataclass
class ModelHandle:
    model: Any
    torch: Any
    device: Any
    spec: ModelSpec

    # {
    #   "責務": {"evaluate": "入力行列から方策ロジットと価値を得る（勾配なし）"},
    #   "処理": ["バッチごとに順伝播する", "numpy の配列に戻す"],
    #   "引数": {"x": "(N, PLANES*81) の float32 行列"},
    #   "戻り値": {"logits": "(N, POLICY_DIM)", "value": "(N,)。手番側から見た -1〜1"},
    #   "副作用": "なし"
    # }
    def evaluate(self, x: np.ndarray, batch: int = 256) -> Tuple[np.ndarray, np.ndarray]:
        torch = self.torch
        logits_parts, value_parts = [], []
        # 小さい入力はスレッド間の同期が支配的になるため 1 スレッドで動かす（#320 の計測で確認）
        previous_threads = torch.get_num_threads()
        if x.shape[0] <= SMALL_BATCH_ROWS:
            torch.set_num_threads(1)
        try:
            with torch.no_grad():
                for start in range(0, x.shape[0], batch):
                    part = torch.from_numpy(x[start : start + batch]).to(self.device)
                    logits, value = self.model(part)
                    logits_parts.append(logits.float().cpu().numpy())
                    value_parts.append(value.float().cpu().numpy())
        finally:
            torch.set_num_threads(previous_threads)
        if not logits_parts:
            return np.zeros((0, POLICY_DIM), np.float32), np.zeros((0,), np.float32)
        return np.concatenate(logits_parts), np.concatenate(value_parts)


# {
#   "責務": {"load_model": "学習の実行ディレクトリから、モデル仕様と重みを読んで ModelHandle を作る"},
#   "処理": ["model.json から仕様を読む", "build_model で骨格を作る", "learning_core のチェックポイントを読む", "eval にする"],
#   "引数": {"run_dir": "学習結果のディレクトリ（model.json と checkpoint.pt を含む）", "device": "cpu か gpu か auto（既定 cpu。GPU 未確認）"},
#   "戻り値": {"handle": "ModelHandle"},
#   "副作用": "なし",
#   "エラー": {"FileNotFoundError": "model.json か checkpoint.pt が無い"}
# }
def load_model(run_dir: Path, device: str = "cpu") -> ModelHandle:
    from learning_core import device as device_module
    from learning_core import trainer

    run_dir = Path(run_dir)
    raw = json.loads((run_dir / "model.json").read_text(encoding="utf-8"))
    raw["in_shape"] = tuple(raw["in_shape"])
    spec = ModelSpec(**raw)
    resolved = device_module.resolve_device(device)
    model = build_model(spec).to(resolved.torch_device)
    import torch

    opt = torch.optim.AdamW(model.parameters())
    trainer.load_checkpoint(run_dir / trainer.CHECKPOINT_NAME, resolved, model, opt)
    model.eval()
    return ModelHandle(model=model, torch=resolved.torch, device=resolved.torch_device, spec=spec)


# {
#   "責務": {"masked_logits": "合法手以外の方策ロジットを十分小さい値にする"},
#   "処理": ["合法手の番号だけを残し、他を -1e9 にする"],
#   "引数": {"logits": "方策ロジット（POLICY_DIM）", "legal": "合法手の行動番号の一覧"},
#   "戻り値": {"masked": "合法手に制限したロジット"},
#   "副作用": "なし"
# }
def masked_logits(logits: np.ndarray, legal: Sequence[int]) -> np.ndarray:
    masked = np.full(POLICY_DIM, -1e9, dtype=np.float64)
    idx = np.asarray(legal, dtype=np.int64)
    masked[idx] = logits[idx].astype(np.float64)
    return masked


# {
#   "責務": {"direct_policy_move": "探索なしで、方策の最大値の合法手を 1 手選ぶ（Direct Policy Mode）"},
#   "処理": ["局面の入力を作り順伝播する", "合法手の中で方策が最大の番号を選ぶ（同点は小さい番号）"],
#   "引数": {"handle": "ModelHandle", "record": "doors_tool の局面レコード"},
#   "戻り値": {"index": "選んだ行動番号。合法手が無ければ -1"},
#   "副作用": "なし"
# }
def direct_policy_move(handle: ModelHandle, record: Dict[str, Any]) -> int:
    legal = record["legal"]
    if not legal:
        return -1
    logits, _ = handle.evaluate(encode_batch([record]))
    scores = masked_logits(logits[0], legal)
    best = max(legal, key=lambda i: (scores[i], -i))
    return int(best)


# {
#   "責務": {"fixed_budget_scores": "方策の上位 budget 手の子局面を価値モデルで評価し、親から見た各手の評価値を返す"},
#   "処理": [
#     "親の方策で合法手を並べ、上位 budget 手を選ぶ",
#     "詰みの子は +1、それ以外は 1 回のバッチで評価した子の価値の符号を反転する",
#     "評価した手だけを辞書に入れる"
#   ],
#   "引数": {"handle": "ModelHandle", "record": "doors_tool の局面レコード", "budget": "評価する子局面の数（#320 の初期値）"},
#   "戻り値": {"scores": "行動番号 -> 親から見た評価値（-1〜1）の辞書", "nodes": "評価に使った局面数（親を含む）"},
#   "副作用": "なし",
#   "エラー": {"ValueError": "budget が 1 未満"}
# }
def fixed_budget_scores(handle: "ModelHandle", record: Dict[str, Any], budget: int) -> Tuple[Dict[int, float], int]:
    legal = record["legal"]
    if not legal:
        return {}, 0
    if budget < 1:
        raise ValueError("budget は 1 以上にしてください")
    logits, _ = handle.evaluate(encode_batch([record]))
    scores = masked_logits(logits[0], legal)
    ranked = sorted(record["children"], key=lambda c: (-scores[c["index"]], c["index"]))
    chosen = ranked[: min(budget, len(ranked))]

    values: Dict[int, float] = {}
    open_children = []
    for c in chosen:
        if c["terminal"]:
            values[c["index"]] = 1.0
        else:
            open_children.append(c)
    if open_children:
        child_records = [{"board": c["board"], "hand": c["hand"], "side": c["side"]} for c in open_children]
        _, child_values = handle.evaluate(encode_batch(child_records))
        for c, v in zip(open_children, child_values):
            values[c["index"]] = -float(v)
    return values, len(chosen) + 1


# {
#   "責務": {"fixed_budget_search_move": "固定予算の 1 手先読みで最善の手を選ぶ"},
#   "処理": ["fixed_budget_scores を呼ぶ", "評価値が最大の手を選ぶ（同点は小さい番号）"],
#   "引数": {"handle": "ModelHandle", "record": "doors_tool の局面レコード", "budget": "評価する子局面の数"},
#   "戻り値": {"index": "選んだ行動番号。合法手が無ければ -1", "nodes": "評価に使った局面数"},
#   "副作用": "なし"
# }
def fixed_budget_search_move(handle: "ModelHandle", record: Dict[str, Any], budget: int) -> Tuple[int, int]:
    values, nodes = fixed_budget_scores(handle, record, budget)
    if not values:
        return -1, 0
    best = max(values, key=lambda i: (values[i], -i))
    return int(best), nodes


# {
#   "責務": {"value_only_move": "全合法手の子局面を価値モデルだけで評価し、最善の手を選ぶ（方策を使わない評価器）"},
#   "処理": ["全合法手の子局面を 1 回のバッチで評価する", "詰みの子は +1 とする", "評価値が最大の手を選ぶ（同点は小さい番号）"],
#   "引数": {"handle": "ModelHandle", "record": "doors_tool の局面レコード"},
#   "戻り値": {"index": "選んだ行動番号。合法手が無ければ -1", "nodes": "評価した子局面の数"},
#   "副作用": "なし"
# }
def value_only_move(handle: "ModelHandle", record: Dict[str, Any]) -> Tuple[int, int]:
    values, nodes = fixed_budget_scores(handle, record, len(record["children"]) or 1)
    if not values:
        return -1, 0
    best = max(values, key=lambda i: (values[i], -i))
    return int(best), nodes


# {
#   "責務": {"audit_pure_input": "入力が盤・持駒・手番だけに依存し、他の情報（合法手・子局面・SFEN）に依存しないことを確かめる"},
#   "処理": ["同じ盤・持駒・手番で、合法手や子局面の内容だけが違うレコードを作る", "入力の平面が一致することを確かめる"],
#   "引数": {"record": "局面レコード"},
#   "戻り値": {"ok": "依存していなければ真"},
#   "副作用": "なし"
# }
def audit_pure_input(record: Dict[str, Any]) -> bool:
    base = {"board": record["board"], "hand": record["hand"], "side": record["side"]}
    noisy = dict(base, legal=[], children=[], sfen="x", terminal=True)
    return bool(np.array_equal(encode_planes(base), encode_planes(noisy)))

# {
#   "責務": {"expert_output": "賢者メリースライム（#16）の Neural Policy/Value Expert として、方策・価値・候補順位・遅延を返す"},
#   "処理": [
#     "局面の入力を作り、方策と価値を 1 回の順伝播で得る",
#     "合法手を方策の大きい順に並べ、候補順位を作る",
#     "不確実性は未実装のため None（#320）。遅延はミリ秒で測る"
#   ],
#   "引数": {"handle": "ModelHandle", "record": "doors_tool の局面レコード"},
#   "戻り値": {
#     "policy": "合法手ごとの方策の確率（番号 -> 確率、合計 1）",
#     "value": "手番側から見た価値（-1〜1）",
#     "candidates": "方策の大きい順の行動番号の一覧",
#     "uncertainty": "未実装のため None（依存 #320）",
#     "latency_ms": "順伝播の時間（ミリ秒）"
#   },
#   "副作用": "なし"
# }
def expert_output(handle: "ModelHandle", record: Dict[str, Any]) -> Dict[str, Any]:
    import time

    started = time.perf_counter()
    legal = record["legal"]
    if not legal:
        return {"policy": {}, "value": -1.0, "candidates": [], "uncertainty": None, "latency_ms": 0.0}
    logits, value = handle.evaluate(encode_batch([record]))
    scores = masked_logits(logits[0], legal)
    top = max(scores[legal])
    weights = {i: float(np.exp(scores[i] - top)) for i in legal}
    total = sum(weights.values())
    policy = {i: w / total for i, w in weights.items()}
    candidates = sorted(legal, key=lambda i: (-policy[i], i))
    return {
        "policy": policy,
        "value": float(value[0]),
        "candidates": candidates,
        "uncertainty": None,
        "latency_ms": 1000.0 * (time.perf_counter() - started),
    }
