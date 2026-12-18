"""汎用 Privileged Teacher / Distillation Preset（Issue #302 の汎用部品、Issue #316 で使用）。

名前付きの公式個体（ユナ など）はこの Preset を使う個体として tools/yuna に置き、Preset 本体には依存させません。
"""

from . import ablation, belief, curriculum, dataset, distill, firewall, leakage, reanalysis, student, teacher  # noqa: F401

PRESET_ID = "privileged_distill.v1"
