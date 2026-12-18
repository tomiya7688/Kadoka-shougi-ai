#!/usr/bin/env python3
"""ヒトモドキの A/B 実験 CLI。自分の対局（games.jsonl）だけで 5 条件を同じ設定で学習し、保留で比べて JSON に書く。"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional

from learning_core.device import resolve_device

from .diagnostics import history_shuffle_test, long_context_benchmark
from .game_record import BOARD_FEATURE_DIM, own_league_records, validate_record
from .league import split_own
from .manifest import participant_entry
from .train import CONDITIONS, evaluate, make_spec, save_checkpoint, train
from .usi_tokens import MOVE_VOCAB


# {
#   "責務": {"load_rows": "games.jsonl を読み、検査済みの対局記録の列にする"},
#   "処理": ["1 行ずつ JSON として読む", "盤面の次元を先頭の局面から決めて検査する"],
#   "引数": {"path": "games.jsonl のパス"},
#   "戻り値": {"rows": "検査済みの対局記録の列"},
#   "エラー": {"ValueError": "記録の不備（validate_record の例外をそのまま出す）"}
# }
def load_rows(path: Path) -> List[Dict[str, Any]]:
    raw = [json.loads(line) for line in path.read_text(encoding="utf-8").splitlines() if line.strip()]
    if not raw:
        raise ValueError("対局記録が空です")
    board_dim = BOARD_FEATURE_DIM if "board_codes" in raw[0] else len(raw[0]["boards"][0])
    return [validate_record(r, board_dim) for r in raw]


# {
#   "責務": {"run_ab": "5 条件を同じ設定で学習し、保留の評価を集める"},
#   "処理": ["自分の対局だけを選ぶ", "学習用と保留用に分ける", "各条件を学習して保留で評価する", "履歴の感度と文脈の長さのベンチマークを足す"],
#   "引数": {"self_id": "自分の AI ID", "rows": "検査済みの対局記録の列", "epochs": "エポック数", "device_name": "auto・cpu・gpu", "checkpoint_dir": "各条件の重みを保存するフォルダ。None なら保存しない", "time_control": "時間制御の設定（登録記録の hash に使う）。None なら空の辞書"},
#   "戻り値": {"report": "条件ごとの結果の辞書（checkpoint_dir があれば registry を含む）"}
# }
def run_ab(
    self_id: str,
    rows: List[Dict[str, Any]],
    epochs: int,
    device_name: str,
    checkpoint_dir: Optional[Path] = None,
    time_control: Optional[Dict[str, Any]] = None,
) -> Dict[str, Any]:
    device = resolve_device(device_name)
    own = own_league_records(rows, self_id)
    train_rows, holdout = split_own(own)
    board_dim = len(rows[0]["boards"][0])
    spec = make_spec(board_dim)
    report: Dict[str, Any] = {"self_id": self_id, "device": device.describe(), "moves_vocab": MOVE_VOCAB, "conditions": {}}
    for name, cond in CONDITIONS.items():
        model, history, _ = train(train_rows, cond, spec, epochs=epochs, seed=0, device=device)
        entry = {"holdout": evaluate(model, holdout, cond, device), "history": history}
        if name == "full":
            entry["history_shuffle"] = history_shuffle_test(model, holdout, cond, device)
            entry["long_context"] = long_context_benchmark(model, holdout, cond, device, [2, 4, 8, 16])
        if checkpoint_dir is not None:
            path = checkpoint_dir / f"{name}.pt"
            digest = save_checkpoint(path, model.state_dict(), spec, cond)
            entry["checkpoint"] = str(path)
            entry["registry"] = participant_entry(
                "1.0.0", digest, {"condition": name}, dict(time_control or {})
            )
        report["conditions"][name] = entry
    return report


# {
#   "責務": {"main": "CLI の引数を読み、A/B を実行して JSON を書く"},
#   "処理": ["引数を読む", "対局記録を読む", "run_ab を実行する", "出力先に JSON を書く"],
#   "引数": {"argv": "引数の列（None なら sys.argv）"},
#   "戻り値": {"code": "終了コード（成功 0、失敗 2）"}
# }
def main(argv: List[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="ヒトモドキの A/B 実験を、自分の対局だけで行います。")
    parser.add_argument("--games", required=True, type=Path, help="games.jsonl のパス")
    parser.add_argument("--self-id", required=True, help="自分の AI ID")
    parser.add_argument("--epochs", type=int, default=2, help="エポック数")
    parser.add_argument("--device", default="auto", help="auto・cpu・gpu")
    parser.add_argument("--out", required=True, type=Path, help="結果 JSON の出力先")
    parser.add_argument("--checkpoint-dir", type=Path, default=None, help="各条件の重みと登録記録を保存するフォルダ")
    parser.add_argument("--time-control", default="{}", help="時間制御の設定（JSON の辞書）。登録記録の hash に使う")
    args = parser.parse_args(argv)
    try:
        rows = load_rows(args.games)
        if args.checkpoint_dir is not None:
            args.checkpoint_dir.mkdir(parents=True, exist_ok=True)
        time_control = json.loads(args.time_control)
        if not isinstance(time_control, dict):
            raise ValueError("--time-control は JSON の辞書で指定します")
        report = run_ab(args.self_id, rows, args.epochs, args.device, args.checkpoint_dir, time_control)
    except (ValueError, OSError, RuntimeError, json.JSONDecodeError) as error:
        print(f"失敗: {error}", file=sys.stderr)
        return 2
    args.out.write_text(json.dumps(report, ensure_ascii=False, indent=2, sort_keys=True), encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
