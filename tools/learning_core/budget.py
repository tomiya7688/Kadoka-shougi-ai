"""資源の上限（スレッド数・メモリの目安・作業ディレクトリ）と、その適用。"""

from __future__ import annotations

import os
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Optional

THREAD_ENV_NAMES = (
    "OMP_NUM_THREADS",
    "OPENBLAS_NUM_THREADS",
    "MKL_NUM_THREADS",
    "NUMEXPR_NUM_THREADS",
    "VECLIB_MAXIMUM_THREADS",
)
MEMORY_ENV = "KADOKA_MEMORY_LIMIT_MB"
WORK_DIR_ENV = "KADOKA_WORK_DIR"
THREADS_ENV = "KADOKA_LEARN_THREADS"
# 読み込み 1 塊に使ってよいメモリの割合（残りは重み・勾配・Adam 状態・作業用）
CHUNK_MEMORY_SHARE = 0.25  # 暫定値、Issue #428 で実測して見直す


# {
#   "責務": {"ResourceBudget": "1 つの担当（学習・対戦・開発）に割り当てる資源の上限を表す"},
#   "フィールド": {
#     "threads": "使ってよいスレッド数（1 以上）",
#     "memory_limit_mb": "メモリ上限の目安（MiB、1 以上）。読み込み塊の大きさの計算に使う",
#     "work_dir": "作業ディレクトリ（チェックポイント・一時ファイルの置き場）"
#   }
# }
@dataclass(frozen=True)
class ResourceBudget:
    threads: int
    memory_limit_mb: int
    work_dir: Path

    # {
    #   "責務": {"__post_init__": "値の範囲を検査する"},
    #   "処理": ["threads と memory_limit_mb が 1 以上かを調べる"],
    #   "引数": {},
    #   "戻り値": [],
    #   "エラー": {"ValueError": "1 未満の値"}
    # }
    def __post_init__(self) -> None:
        if self.threads < 1:
            raise ValueError("threads は 1 以上です")
        if self.memory_limit_mb < 1:
            raise ValueError("memory_limit_mb は 1 以上です")

    # {
    #   "責務": {"max_chunk_rows": "メモリ上限に収まる読み込み塊の最大行数を返す"},
    #   "処理": ["上限の一部（CHUNK_MEMORY_SHARE）を 1 行のバイト数で割る", "最低 1 行を保証する"],
    #   "引数": {"row_bytes": "1 行（入力・方策・価値）のバイト数"},
    #   "戻り値": {"rows": "最大行数（1 以上）"}
    # }
    def max_chunk_rows(self, row_bytes: int) -> int:
        usable = int(self.memory_limit_mb * 1024 * 1024 * CHUNK_MEMORY_SHARE)
        return max(1, usable // max(1, row_bytes))

    # {
    #   "責務": {"to_dict": "結果 JSON 用の辞書にする"},
    #   "処理": ["work_dir を文字列にする"],
    #   "引数": {},
    #   "戻り値": {"record": "辞書"}
    # }
    def to_dict(self) -> dict:
        return {
            "threads": self.threads,
            "memory_limit_mb": self.memory_limit_mb,
            "work_dir": str(self.work_dir),
        }


# {
#   "責務": {"budget_from_environ": "環境変数から資源の上限を作る"},
#   "処理": ["KADOKA_LEARN_THREADS・KADOKA_MEMORY_LIMIT_MB・KADOKA_WORK_DIR を読む", "無い項目は引数の既定値を使う"],
#   "引数": {
#     "environ": "環境変数の辞書。None なら os.environ",
#     "default_threads": "未指定時のスレッド数",
#     "default_memory_mb": "未指定時のメモリ上限の目安",
#     "default_work_dir": "未指定時の作業ディレクトリ"
#   },
#   "戻り値": {"budget": "ResourceBudget"},
#   "エラー": {"ValueError": "数値でない、または範囲外の値"}
# }
def budget_from_environ(
    environ: Optional[dict] = None,
    default_threads: int = 1,
    default_memory_mb: int = 2048,  # 既定値は暫定、Issue #428
    default_work_dir: str = ".learning_work",
) -> ResourceBudget:
    env = os.environ if environ is None else environ
    return ResourceBudget(
        threads=int(env.get(THREADS_ENV, default_threads)),
        memory_limit_mb=int(env.get(MEMORY_ENV, default_memory_mb)),
        work_dir=Path(env.get(WORK_DIR_ENV, default_work_dir)),
    )


# {
#   "責務": {"apply_budget": "資源の上限を環境変数に書き、作業ディレクトリを作る"},
#   "処理": [
#     "BLAS・OpenMP 系のスレッド数の環境変数を threads に揃える",
#     "KADOKA_MEMORY_LIMIT_MB と KADOKA_WORK_DIR を書く",
#     "作業ディレクトリを作る",
#     "enforce_memory が真なら RLIMIT_AS でアドレス空間の上限も掛ける"
#   ],
#   "引数": {
#     "budget": "適用する上限",
#     "environ": "書き込み先の辞書。None なら os.environ",
#     "enforce_memory": "OS の上限（RLIMIT_AS）も設定するか"
#   },
#   "戻り値": {"applied": "書き込んだ環境変数の辞書"},
#   "副作用": {"環境変数": "スレッド数・メモリ・作業ディレクトリを書く", "ファイルシステム": "作業ディレクトリを作る"},
#   "補足": [
#     "torch を読み込み済みなら set_num_threads で揃える。それ以外の BLAS は読み込む前に呼ぶか、子プロセスの環境として渡す",
#     "RLIMIT_AS はプロセスのアドレス空間全体に効くので、GPU（CUDA）の利用時は使わない"
#   ]
# }
def apply_budget(
    budget: ResourceBudget,
    environ: Optional[dict] = None,
    enforce_memory: bool = False,
) -> dict:
    env = os.environ if environ is None else environ
    applied = {name: str(budget.threads) for name in THREAD_ENV_NAMES}
    applied[MEMORY_ENV] = str(budget.memory_limit_mb)
    applied[WORK_DIR_ENV] = str(budget.work_dir)
    env.update(applied)
    budget.work_dir.mkdir(parents=True, exist_ok=True)
    if enforce_memory:
        import resource

        limit = budget.memory_limit_mb * 1024 * 1024
        resource.setrlimit(resource.RLIMIT_AS, (limit, limit))
    # torch が既に読み込まれていれば、演算スレッド数も直接揃える
    torch = sys.modules.get("torch")
    if torch is not None:
        torch.set_num_threads(budget.threads)
    return applied


# {
#   "責務": {"split_budget": "全体の資源を担当ごとに分ける（学習・対戦・開発）"},
#   "処理": ["担当ごとのスレッド数とメモリの割合を検査する", "合計が全体を超えないことを確かめる", "担当ごとの ResourceBudget を作る"],
#   "引数": {
#     "total_threads": "全体のスレッド数",
#     "total_memory_mb": "全体のメモリ（MiB）",
#     "shares": "担当名から (スレッド数, メモリの割合) への辞書",
#     "work_root": "担当ごとの作業ディレクトリの親"
#   },
#   "戻り値": {"budgets": "担当名から ResourceBudget への辞書"},
#   "エラー": {"ValueError": "合計が全体を超える、または割合が範囲外"}
# }
def split_budget(
    total_threads: int,
    total_memory_mb: int,
    shares: dict,
    work_root: Path,
) -> dict:
    if sum(t for t, _ in shares.values()) > total_threads:
        raise ValueError("スレッド数の合計が全体を超えています")
    if sum(r for _, r in shares.values()) > 1.0 + 1e-9:
        raise ValueError("メモリの割合の合計が 1 を超えています")
    result = {}
    for role, (threads, ratio) in shares.items():
        if not 0.0 < ratio <= 1.0:
            raise ValueError(f"メモリの割合が範囲外です: {role}")
        result[role] = ResourceBudget(
            threads=threads,
            memory_limit_mb=max(1, int(total_memory_mb * ratio)),
            work_dir=Path(work_root) / role,
        )
    return result
