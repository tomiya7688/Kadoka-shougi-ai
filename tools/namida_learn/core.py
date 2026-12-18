"""共通学習基盤 tools/learning_core の取り込み口。

learning_core は別ブランチ（claude/learning-core）の成果物で、この枝には含めない。
次の順で探す: (1) 既に import できる、(2) 環境変数 KADOKA_LEARNING_CORE_DIR（tools の親にあたる、learning_core を含む dir）、
(3) リポジトリの tools/ 直下。見つからなければ、導入の手順を示して失敗する（自前の計算へ黙って落とさない）。
"""

from __future__ import annotations

import importlib
import os
import sys
from pathlib import Path
from types import ModuleType
from typing import Tuple

CORE_DIR_ENV = "KADOKA_LEARNING_CORE_DIR"


# {
#   "責務": {"load_learning_core": "learning_core の device・budget・models の3モジュールを返す"},
#   "処理": ["import を試す", "環境変数の dir を sys.path の先頭へ足して再試行する", "失敗したら理由を示して例外にする"],
#   "引数": {},
#   "戻り値": {"modules": "(device, budget, models) のモジュール"},
#   "エラー": {"RuntimeError": "learning_core が見つからない"},
#   "副作用": {"sys.path": "環境変数の dir を足す場合がある"}
# }
def load_learning_core() -> Tuple[ModuleType, ModuleType, ModuleType]:
    candidates = [None]
    env_dir = os.environ.get(CORE_DIR_ENV)
    if env_dir:
        candidates.append(Path(env_dir))
    candidates.append(Path(__file__).resolve().parents[1])
    last_error = None
    for base in candidates:
        if base is not None and str(base) not in sys.path:
            sys.path.insert(0, str(base))
        try:
            device = importlib.import_module("learning_core.device")
            budget = importlib.import_module("learning_core.budget")
            models = importlib.import_module("learning_core.models")
            return device, budget, models
        except ImportError as error:
            last_error = error
    raise RuntimeError(
        f"learning_core が見つかりません（{last_error}）。claude/learning-core の tools/learning_core を取り出し、"
        f"環境変数 {CORE_DIR_ENV} にその親 dir（learning_core を含む dir）を指定してください"
    )
