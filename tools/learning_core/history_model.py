"""行動履歴つき Transformer（Issue #245、研究用）。盤面のマスと直前の着手を 1 つの系列として扱う。

系列: 先頭に盤面のマストークン（H*W 個）、続けて履歴トークン（古い順に L 個）。
注意の向き: 盤面トークンは盤面と履歴の両方を見る。履歴トークンは自分より前の履歴と盤面だけを見る。
state-only baseline は同じ構造で履歴長を 0 にしたモデルで、state_only_spec で作る。
学習器（trainer.py）へはまだ接続していない（未実装。依存: #211 の Trainer 契約に履歴入力を加えること）。
"""

from __future__ import annotations

from dataclasses import dataclass, replace
from typing import List, Optional, Sequence, Tuple

import torch
from torch import nn

PAD_ID = 0


# {
#   "責務": {"HistorySpec": "行動履歴つき Transformer の種類と大きさを表す"},
#   "フィールド": {
#     "in_shape": "盤面の入力の面 (C, H, W)。入力行は C*H*W 個の平坦な値",
#     "policy_dim": "方策の出力次元",
#     "vocab_size": "行動 ID の語彙数。0 は埋め草で、有効な行動 ID は 1 以上 vocab_size 未満",
#     "history_len": "参照する直前の着手の数。0 なら盤面だけを見る",
#     "width": "トークンの埋め込み幅",
#     "depth": "Transformer 層数",
#     "heads": "注意ヘッド数"
#   },
#   "補足": ["width・depth・heads・history_len の既定値は初期値で、実データでの調整は未実装（依存: #428）"]
# }
@dataclass(frozen=True)
class HistorySpec:
    in_shape: Tuple[int, int, int]
    policy_dim: int
    vocab_size: int
    history_len: int = 8  # 初期値、Issue #245 の実験で決める
    width: int = 64  # 初期値、Issue #428
    depth: int = 2  # 初期値、Issue #428
    heads: int = 4  # 初期値、Issue #428


# {
#   "責務": {"build_history_window": "直前の着手列から履歴長ぶんの行動 ID 列を作る"},
#   "処理": ["履歴長が 0 以上か検査する", "各行動 ID が 1 以上 vocab_size 未満か検査する", "末尾から length 個を取る", "足りない分を左側へ PAD_ID で埋める"],
#   "引数": {"actions": "着手の行動 ID 列（古い順）", "length": "保持する履歴長", "vocab_size": "行動 ID の語彙数"},
#   "戻り値": {"tokens": "長さ length の行動 ID 列（古い順。最新の着手が末尾）"},
#   "エラー": {"ValueError": "length が負、または行動 ID が範囲外"}
# }
def build_history_window(actions: Sequence[int], length: int, vocab_size: int) -> List[int]:
    if length < 0:
        raise ValueError("履歴長は 0 以上である必要があります")
    for action in actions:
        if not 1 <= action < vocab_size:
            raise ValueError(f"行動 ID が範囲外です: {action}（1 以上 {vocab_size} 未満）")
    recent = list(actions)[-length:] if length > 0 else []
    return [PAD_ID] * (length - len(recent)) + recent


# {
#   "責務": {"history_attention_mask": "系列の注意マスクを作る。True は見てはいけない組み合わせ"},
#   "処理": ["盤面の行は全てのトークンを見てよいとする", "履歴の行は自分より後ろのトークンを見ないようにする"],
#   "引数": {"board_len": "盤面トークン数 H*W", "history_len": "履歴トークン数 L"},
#   "戻り値": {"mask": "(board_len + history_len) 四方の bool 行列。True は遮断"}
# }
def history_attention_mask(board_len: int, history_len: int) -> torch.Tensor:
    total = board_len + history_len
    idx = torch.arange(total)
    later_key = idx.unsqueeze(0) > idx.unsqueeze(1)  # [q, k] は k > q
    history_row = idx.unsqueeze(1) >= board_len  # [q, 0] は q が履歴の行か
    return later_key & history_row


# {
#   "責務": {"history_sensitivity": "同じ盤面で履歴だけを変えたときの出力の差を測る（履歴が使われているかの確認）"},
#   "処理": ["同じ盤面で履歴 A と履歴 B の forward を行う", "方策ロジットの最大絶対差と価値の最大絶対差を取る"],
#   "引数": {"model": "HistoryTransformerPV（履歴長 0 より大きいこと）", "x": "(N, C*H*W) の盤面", "history_a": "(N, history_len) の履歴 A", "history_b": "(N, history_len) の履歴 B"},
#   "戻り値": {"diff": "(方策の最大絶対差, 価値の最大絶対差) の組。どちらも 0 以上の float"},
#   "エラー": {"ValueError": "履歴長 0 のモデル、または history の形が spec と合わない（forward の検査に従う）"},
#   "補足": ["学習後に差が小さければ履歴は使われていないと判断する。学習前の値は初期化に依存するため、比較の判定基準としては使わない（判定基準は未定義。依存: #245 の仕様不足）"]
# }
def history_sensitivity(
    model: HistoryTransformerPV, x: torch.Tensor, history_a: torch.Tensor, history_b: torch.Tensor
) -> Tuple[float, float]:
    if model.spec.history_len == 0:
        raise ValueError("履歴長 0 のモデルでは履歴の影響を測れません")
    with torch.no_grad():
        logits_a, value_a = model(x, history_a)
        logits_b, value_b = model(x, history_b)
    policy_diff = float((logits_a - logits_b).abs().max()) if logits_a.numel() else 0.0
    value_diff = float((value_a - value_b).abs().max()) if value_a.numel() else 0.0
    return policy_diff, value_diff


# {
#   "責務": {"state_only_spec": "同じ構造で履歴を使わない比較用の spec を作る"},
#   "処理": ["history_len を 0 にした複製を作る"],
#   "引数": {"spec": "元の HistorySpec"},
#   "戻り値": {"baseline": "history_len が 0 の HistorySpec"},
#   "補足": ["履歴専用の埋め込みと位置埋めは history_len が 0 のとき作られないため、パラメータ数は履歴つきより少ない"]
# }
def state_only_spec(spec: HistorySpec) -> HistorySpec:
    return replace(spec, history_len=0)


# {
#   "責務": {"HistoryTransformerPV": "盤面のマスと行動履歴を 1 つの系列として符号化し、方策と価値を出す"},
#   "フィールド": {
#     "embed": "マスの特徴の埋め込み",
#     "pos": "盤面の位置埋め込み",
#     "action_embed": "行動 ID の埋め込み（履歴長 0 なら None）",
#     "hist_pos": "履歴の位置埋め込み（古い順。履歴長 0 なら None）",
#     "encoder": "Transformer エンコーダ",
#     "norm": "出力の正規化",
#     "policy": "方策ヘッド（盤面トークンごと）",
#     "value": "価値ヘッド（盤面トークンの平均）"
#   }
# }
class HistoryTransformerPV(nn.Module):
    # {"責務": {"__init__": "層を作る"}, "処理": ["引数を検査する", "盤面と履歴の埋め込みを作る", "エンコーダとヘッドを作る"], "引数": {"spec": "HistorySpec"}, "戻り値": [], "エラー": {"ValueError": "width が heads で割り切れない、history_len が負、vocab_size が 2 未満"}}
    def __init__(self, spec: HistorySpec) -> None:
        super().__init__()
        if spec.width % spec.heads != 0:
            raise ValueError("width は heads で割り切れる必要があります")
        if spec.history_len < 0:
            raise ValueError("履歴長は 0 以上である必要があります")
        if spec.vocab_size < 2:
            raise ValueError("vocab_size は 2 以上である必要があります（埋め草と 1 つ以上の行動）")
        c, h, w = spec.in_shape
        self.spec = spec
        self.in_shape = spec.in_shape
        self.board_len = h * w
        self.embed = nn.Linear(c, spec.width)
        self.pos = nn.Parameter(torch.zeros(1, self.board_len, spec.width))
        nn.init.normal_(self.pos, std=0.02)
        if spec.history_len > 0:
            self.action_embed = nn.Embedding(spec.vocab_size, spec.width, padding_idx=PAD_ID)
            self.hist_pos = nn.Parameter(torch.zeros(1, spec.history_len, spec.width))
            nn.init.normal_(self.hist_pos, std=0.02)
        else:
            self.action_embed = None
            self.hist_pos = None
        layer = nn.TransformerEncoderLayer(
            spec.width, spec.heads, 4 * spec.width, dropout=0.0, activation="gelu", batch_first=True, norm_first=True
        )
        self.encoder = nn.TransformerEncoder(layer, spec.depth, enable_nested_tensor=False)
        self.norm = nn.LayerNorm(spec.width)
        self.policy = nn.Sequential(nn.Linear(spec.width, 4), nn.Flatten(), nn.Linear(4 * self.board_len, spec.policy_dim))
        self.value = nn.Sequential(nn.Linear(spec.width, 64), nn.ReLU(), nn.Linear(64, 1), nn.Tanh())

    # {
    #   "責務": {"forward": "方策ロジットと価値を返す"},
    #   "処理": ["盤面を盤面トークン列にする", "履歴があれば行動 ID を埋め込み、盤面の後ろへ連結する", "埋め草の履歴を注意から外してエンコードする", "方策は盤面トークンごと、価値は盤面の平均で出す"],
    #   "引数": {"x": "(N, C*H*W) の盤面", "history": "(N, history_len) の行動 ID（古い順、0 は埋め草）。履歴長 0 なら None か (N, 0)"},
    #   "戻り値": {"logits": "(N, policy_dim)", "value": "(N,)"},
    #   "エラー": {"ValueError": "history の形または型が spec と合わない"}
    # }
    def forward(self, x: torch.Tensor, history: Optional[torch.Tensor] = None) -> Tuple[torch.Tensor, torch.Tensor]:
        n = x.shape[0]
        c, _, _ = self.in_shape
        board = self.embed(x.reshape(n, c, self.board_len).transpose(1, 2)) + self.pos
        length = self.spec.history_len
        if length == 0:
            if history is not None and history.dim() == 2 and history.shape[1] != 0:
                raise ValueError("履歴長 0 のモデルには履歴を渡せません")
            z = self.norm(self.encoder(board))
        else:
            if history is None or history.dim() != 2 or tuple(history.shape) != (n, length):
                raise ValueError(f"history は ({n}, {length}) の形が必要です")
            if history.dtype != torch.long:
                raise ValueError("history は torch.long の行動 ID である必要があります")
            hist_tokens = self.action_embed(history) + self.hist_pos
            seq = torch.cat([board, hist_tokens], dim=1)
            mask = history_attention_mask(self.board_len, length).to(x.device)
            board_pad = torch.zeros(n, self.board_len, dtype=torch.bool, device=x.device)
            pad = torch.cat([board_pad, history == PAD_ID], dim=1)
            z = self.norm(self.encoder(seq, mask=mask, src_key_padding_mask=pad))
        board_out = z[:, : self.board_len]
        return self.policy(board_out), self.value(board_out.mean(dim=1))[:, 0]
