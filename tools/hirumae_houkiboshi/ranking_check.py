"""駒得だけの評価と分布 Value の順位付けを、局面の結果（勝敗）に対する順位の一致で比べる（#308）。

真昼のほうき星の切り分けの道具。学習に使わない test の局面で、次の 2 つの順位が
勝敗をどれだけ正しく並べるかを測る。
- 分布 Value の期待値（EV）
- 駒得だけ（material。手番側の駒の価値の差）
勝敗の並べ方は、勝ちと負けの組（引き分けは除く）のうち、勝ちの局面の点数が高い割合（一致率）で測る。
標準ライブラリと numpy だけを使う。
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Any, Optional

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))

import game_replay as gr  # noqa: E402
import learner as ln  # noqa: E402

# 既定の入力（学習と同じ 2 つの自己対局）
DEFAULT_GAMES = [
    Path(__file__).resolve().parent / "data" / "selfplay_mobility_vs_material.jsonl",
    Path(__file__).resolve().parent / "data" / "selfplay_pst_vs_material.jsonl",
]
# 特徴量の中の駒得と玉安全の列（game_replay.state_features の並び。自分・相手の 15 個ずつ、手数の次）
MATERIAL_INDEX = gr.SIDE_FEATURES * 2 + 1
KING_INDEX = gr.SIDE_FEATURES * 2 + 2


class RankingError(ValueError):
    """入力が不正な時に送出される例外。"""


# {
#   "責務": {"concordance": "勝ちの局面と負けの局面の組で、点数が勝ちの方が高い割合（同点は 0.5）を返す"},
#   "処理": ["勝ち（y が 1）と負け（y が -1）の局面の全組を比べる", "点数が大きい方を勝ちとみなし、同点は半分と数える"],
#   "引数": {"score": "局面ごとの点数", "outcome": "局面ごとの手番側の結果（1・0・-1）"},
#   "戻り値": {"rate": "一致率（組が無ければ None）"},
#   "エラー": {"RankingError": "点数と結果の長さが違う時に送出される"}
# }
def concordance(score: np.ndarray, outcome: np.ndarray) -> Optional[float]:
    if score.shape != outcome.shape:
        raise RankingError("点数と結果の長さが一致しません")
    wins = score[outcome > 0]
    losses = score[outcome < 0]
    if wins.size == 0 or losses.size == 0:
        return None
    diff = wins[:, None] - losses[None, :]
    return float(np.mean((diff > 0) + 0.5 * (diff == 0)))


# {
#   "責務": {"run_check": "test の局面で、分布 Value の期待値と駒得の順位が勝敗に合う割合を測る"},
#   "処理": ["対局記録を再生して局面の特徴量を作る", "学習済みモデルで test の期待値を求める", "期待値・駒得・玉安全と結果の一致率、期待値と駒得の順位相関を求める"],
#   "引数": {"games": "対局記録の入力", "checkpoint": "学習済みモデルの JSON", "seed": "学習と同じ分割の乱数種"},
#   "戻り値": {"report": "測定結果の辞書"},
#   "エラー": {"RankingError": "特徴量の次元が一致しない、または test が空の時に送出される"}
# }
def run_check(games: list[Path], checkpoint: Path, seed: int) -> dict[str, Any]:
    records: list[dict[str, Any]] = []
    for path in games:
        records.extend(gr.load_games(path))
    dataset = gr.build_dataset(records, seed)
    x, y, _ = dataset["test"]
    model, record = ln.load_checkpoint(checkpoint)
    if x.shape[1] != model.feature_dim or model.feature_dim != gr.FEATURE_DIM:
        raise RankingError("特徴量の次元がモデルと一致しません")
    if x.shape[0] == 0:
        raise RankingError("test の局面がありません")
    probs = model.predict_probs(x)
    expected = probs @ ln.SUPPORT
    material = x[:, MATERIAL_INDEX] * gr.MATERIAL_SCALE
    king = x[:, KING_INDEX] * gr.KING_GUARD_POINTS
    rho = float(np.corrcoef(expected, material)[0, 1]) if np.std(expected) > 0 and np.std(material) > 0 else None
    return {
        "positions": int(x.shape[0]),
        "decisive_positions": int(np.sum(y != 0)),
        "concordance": {
            "expected_value": concordance(expected, y),
            "material_only": concordance(material, y),
            "king_safety_only": concordance(king, y),
        },
        "correlation_expected_value_material": rho,
        "model_version": record.get("model_version"),
    }


# {
#   "責務": {"main": "引数を読み、順位の測定を行い、報告を JSON で出す"},
#   "処理": ["引数（対局記録・モデル・乱数種・出力先）を読む", "run_check で測る", "出力先があればそこへ書く（無ければ標準出力）"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"status": "正常終了なら 0"},
#   "エラー": {"RankingError": "入力が不正な時に送出される"}
# }
def main(argv: Optional[list[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="駒得と分布 Value の順位を勝敗に対して比べる")
    parser.add_argument("--games", nargs="+", type=Path, default=DEFAULT_GAMES)
    parser.add_argument("--checkpoint", type=Path, required=True)
    parser.add_argument("--seed", type=int, default=ln.DEFAULT_SEED)
    parser.add_argument("--out", type=Path, default=None)
    args = parser.parse_args(argv)
    report = run_check(args.games, args.checkpoint, args.seed)
    text = json.dumps(report, ensure_ascii=False, indent=1)
    if args.out is not None:
        args.out.write_text(text, encoding="utf-8")
    else:
        print(text)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
