#!/usr/bin/env python3
"""かどかの League balance benchmark を実行し、結果・棋譜・拒否の記録・Dataset Registry の形を書き出す。

Core の GameJudge（kadoka_core_oracle）で、完全ランダムと まる（見つかれば）に先後を入れ替えて複数 seed で対局する。
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

from kadoka_core import KadokaConfig, KadokaError
from kadoka_league import run_baseline, write_games_jsonl, write_rejected_jsonl
from kadoka_oracle import STARTPOS_SFEN, CoreProcessOracle


# {
#   "責務": {"main": "league benchmark を引数で実行し、結果を書き出す"},
#   "処理": ["引数を読む", "Core の判定器を起動して run_baseline を実行する", "summary.json・相手ごとの games.jsonl・rejected.jsonl を書く", "--dataset-id があれば export_games で Dataset Registry の形にする"],
#   "引数": {"argv": "コマンドライン引数（None なら sys.argv）"},
#   "戻り値": {"code": "終了コード（成功 0、入力の誤り 2）"},
#   "副作用": {"out-dir": "結果のファイルを作る"},
#   "補足": "勝ち越しの合否は決めず、数を記録する（閾値は実測後に決める #216）"
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="おばけ かどか の League balance benchmark")
    parser.add_argument("--games", type=int, default=20, help="相手・seed ごとの対局数（偶数。先後を半分ずつ）")
    parser.add_argument("--seeds", default="1,2,3", help="seed の一覧（カンマ区切り）")
    parser.add_argument("--max-plies", type=int, default=512, help="手数の上限（Runtime の既定と同じ）")
    parser.add_argument("--out-dir", required=True, help="出力先ディレクトリ")
    parser.add_argument("--oracle", default=None, help="kadoka_core_oracle の実行ファイル")
    parser.add_argument("--maru-dir", default=None, help="まる（tools/obake_maru）の場所")
    parser.add_argument("--retry-limit", type=int, default=None, help="かどかの提出回数の上限（既定は KadokaConfig の値）")
    parser.add_argument("--opponents", default=None, help="測る相手（カンマ区切り。例 random,maru）。省略時は見つかった全て")
    parser.add_argument("--dataset-id", default=None, help="指定すると export_games で Dataset Registry の形にする")
    parser.add_argument("--license", default=None, help="--dataset-id 指定時の利用条件")
    args = parser.parse_args(argv)
    try:
        seeds = [int(item) for item in args.seeds.split(",") if item]
        extra = {} if args.retry_limit is None else {"retry_limit": args.retry_limit}
        config = KadokaConfig(seed=seeds[0], **extra)
        out_dir = Path(args.out_dir)
        out_dir.mkdir(parents=True, exist_ok=True)
        with CoreProcessOracle(args.oracle) as oracle:
            result = run_baseline(config, oracle, STARTPOS_SFEN, args.games, args.max_plies, seeds, maru_dir=args.maru_dir, only=args.opponents.split(",") if args.opponents else None)
    except (KadokaError, ValueError, IndexError) as error:
        print(f"入力の誤り: {error}", file=sys.stderr)
        return 2
    trimmed = {}
    for name, stats in result["summary"].items():
        records = stats["records"]
        write_games_jsonl(records, out_dir / f"games_{name}.jsonl")
        write_rejected_jsonl(records, out_dir / f"rejected_{name}.jsonl")
        trimmed[name] = {key: value for key, value in stats.items() if key != "records"}
    summary = {**result, "summary": trimmed}
    (out_dir / "summary.json").write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps(summary, ensure_ascii=False, indent=2))
    if args.dataset_id:
        if not args.license:
            print("入力の誤り: --dataset-id には --license が必要です", file=sys.stderr)
            return 2
        sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "league_dataset"))
        import export_games

        code = export_games.main([str(out_dir / f"games_{name}.jsonl") for name in trimmed] + [
            "--out-dir", str(out_dir / "dataset"), "--dataset-id", args.dataset_id, "--license", args.license,
            "--role", "league_eval", "--generator-id", "obake_kadoka", "--generator-version", result["kadoka_version"],
        ])
        return code
    return 0


if __name__ == "__main__":
    sys.exit(main())
