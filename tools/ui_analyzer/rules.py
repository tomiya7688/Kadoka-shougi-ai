"""UI Analyzer の判定ロジック（ブラウザを使わない純粋な Python）。

ブラウザで集めた画面の状態（スナップショット）を受け取り、検査ごとに pass / fail を決める。
画面の定義（screens.json）の形も検査する。設計は doc/ui/UI_ANALYZER_V1.md を参照。
"""

import re

# 本文テキストのコントラスト比の下限（WCAG 2.1 AA の本文基準）
CONTRAST_MIN = 4.5
# 判定に使う検査の表示名（結果の JSON に入れる）
CHECK_NAMES = {
    "display.controls_visible": "必須の操作部品が見える",
    "display.controls_present": "必須の表示領域が存在する",
    "control.enabled": "主要な操作部品が無効化されていない",
    "label.accessible_name": "操作部品に名前（読み上げ名）がある",
    "layout.overflow_x": "横方向のはみ出しが無い",
    "layout.control_overlap": "操作部品が重なっていない",
    "error.region": "エラー表示領域が読み上げ対象になっている",
    "error.console": "コンソールエラー・未処理の例外が無い",
    "contrast.body_text": "本文テキストのコントラスト比が基準以上",
    "reach.tab": "Tab キーで主要な操作に到達できる",
    "screenshot": "スクリーンショットを保存した（判定には使わない）",
}
# 画面定義で必須のキー
SCREEN_KEYS = [
    "id",
    "path",
    "testids_visible",
    "testids_present",
    "labelled",
    "controls",
    "error_region",
    "must_reach",
    "operations",
]
# 操作の手順で使える動作
STEP_ACTIONS = ["click", "fill", "expect_text", "expect_value"]


# {
#   "責務": { "parse_rgba": "CSS の rgb() / rgba() の文字列を (r, g, b, a) にする" },
#   "処理": ["括弧の中の数値を取り出す", "alpha が無ければ 1 とする", "形式が違えば ValueError"],
#   "引数": { "text": "例: rgba(0, 0, 0, 0.5)" },
#   "戻り値": { "rgba": "(r, g, b, a) の tuple。r,g,b は 0〜255、a は 0〜1" },
#   "副作用": [],
#   "エラー": { "ValueError": "rgb / rgba の形式でない時" }
# }
def parse_rgba(text):
    match = re.fullmatch(r"\s*rgba?\(([^)]*)\)\s*", text or "")
    if not match:
        raise ValueError("色の形式が不明です: " + repr(text))
    parts = [p.strip() for p in match.group(1).split(",")]
    if len(parts) not in (3, 4):
        raise ValueError("色の成分数が不正です: " + repr(text))
    values = [float(p) for p in parts[:3]]
    alpha = float(parts[3]) if len(parts) == 4 else 1.0
    return (values[0], values[1], values[2], alpha)


# {
#   "責務": { "composite": "半透明の色を、その下の不透明な色に重ねる" },
#   "処理": ["上の色の alpha で下の色と混ぜる"],
#   "引数": { "top": "上の色 (r, g, b, a)", "under": "下の不透明な色 (r, g, b)" },
#   "戻り値": { "rgb": "混ざった (r, g, b)" },
#   "副作用": [],
#   "エラー": {}
# }
def composite(top, under):
    r, g, b, a = top
    return (
        r * a + under[0] * (1 - a),
        g * a + under[1] * (1 - a),
        b * a + under[2] * (1 - a),
    )


# {
#   "責務": { "relative_luminance": "WCAG の相対輝度を求める" },
#   "処理": ["各成分を 0〜1 にして線形化する", "係数を掛けて合計する"],
#   "引数": { "rgb": "(r, g, b)、各 0〜255" },
#   "戻り値": { "luminance": "0〜1 の相対輝度" },
#   "副作用": [],
#   "エラー": {}
# }
def relative_luminance(rgb):
    def linear(value):
        c = value / 255.0
        return c / 12.92 if c <= 0.03928 else ((c + 0.055) / 1.055) ** 2.4

    r, g, b = (linear(v) for v in rgb)
    return 0.2126 * r + 0.7152 * g + 0.0722 * b


# {
#   "責務": { "contrast_ratio": "2 色のコントラスト比を WCAG の式で求める" },
#   "処理": ["両方の相対輝度を求める", "明るい方 +0.05 を暗い方 +0.05 で割る"],
#   "引数": { "fg": "文字色 (r, g, b)", "bg": "背景色 (r, g, b)" },
#   "戻り値": { "ratio": "1 以上のコントラスト比" },
#   "副作用": [],
#   "エラー": {}
# }
def contrast_ratio(fg, bg):
    l1 = relative_luminance(fg)
    l2 = relative_luminance(bg)
    high, low = max(l1, l2), min(l1, l2)
    return (high + 0.05) / (low + 0.05)


# {
#   "責務": { "text_contrast": "文字の色と、その背景の重なりからコントラスト比を求める" },
#   "処理": ["背景を白から、遠い祖先の順に重ねる", "文字色を最後に重ねる", "コントラスト比を求める"],
#   "引数": { "fg": "文字色の文字列", "bgs": "背景色の文字列の一覧（近い順）" },
#   "戻り値": { "ratio": "コントラスト比" },
#   "副作用": [],
#   "エラー": { "ValueError": "色の形式が不正な時" }
# }
def text_contrast(fg, bgs):
    base = (255.0, 255.0, 255.0)
    for text in reversed(bgs):
        base = composite(parse_rgba(text), base)
    fg_rgba = parse_rgba(fg)
    fg_rgb = composite(fg_rgba, base)
    return contrast_ratio(fg_rgb, base)


# {
#   "責務": { "check_contrast": "本文テキストの色の組が基準を満たすかを検査する" },
#   "処理": ["各サンプルのコントラスト比を求める", "基準未満のものを失敗として集める"],
#   "引数": { "samples": "{text, fg, bgs} の一覧" },
#   "戻り値": { "problems": "失敗の説明の一覧。空なら合格" },
#   "副作用": [],
#   "エラー": {}
# }
def check_contrast(samples):
    problems = []
    for sample in samples:
        ratio = text_contrast(sample["fg"], sample["bgs"])
        if ratio < CONTRAST_MIN:
            problems.append(
                "「{}」の比は {:.2f}（基準 {}）".format(sample["text"], ratio, CONTRAST_MIN)
            )
    return problems


# {
#   "責務": { "boxes_overlap": "2 つの矩形が重なっているかを判定する" },
#   "処理": ["重なりの幅と高さを求める", "両方が 1px を超える時だけ重なりとみなす"],
#   "引数": { "a": "矩形 {x, y, width, height}", "b": "矩形 {x, y, width, height}" },
#   "戻り値": { "overlap": "重なっていれば True" },
#   "副作用": [],
#   "エラー": {}
# }
def boxes_overlap(a, b):
    width = min(a["x"] + a["width"], b["x"] + b["width"]) - max(a["x"], b["x"])
    height = min(a["y"] + a["height"], b["y"] + b["height"]) - max(a["y"], b["y"])
    return width > 1 and height > 1


# フォーカス枠の色の下限（WCAG 2.1 の非テキストのコントラストを参考にした値）。仮の値（#103）。
FOCUS_RING_MIN = 3.0


# {
#   "責務": { "check_tab_order": "Tab の到達順が、期待する順序（部品の並び）どおりかを検査する" },
#   "処理": ["期待する部品の並びが、到達の並びの中に同じ順で現れるかを見る", "順序が崩れた部品を失敗として集める"],
#   "引数": { "expected": "期待する順の testid の一覧", "actual": "Tab で到達した順の testid の一覧" },
#   "戻り値": { "problems": "失敗の説明の一覧。空なら合格" },
#   "副作用": [],
#   "エラー": {}
# }
def check_tab_order(expected, actual):
    # 接続前の口: 画面定義に順序の指定が無いため、CI からはまだ呼ばない（#103）
    problems = []
    position = 0
    for testid in expected:
        if testid not in actual:
            problems.append("{} に Tab で到達できません".format(testid))
            continue
        # 直前に見つけた位置より後ろにある時だけ、期待の順序どおりとみなす
        try:
            index = actual.index(testid, position)
        except ValueError:
            problems.append("{} の Tab の順序が期待と違います".format(testid))
            continue
        position = index + 1
    return problems


# {
#   "責務": { "check_focus_ring": "フォーカス枠の色と背景のコントラスト比が下限以上かを検査する" },
#   "処理": ["各サンプルのコントラスト比を求める", "下限未満のものを失敗として集める"],
#   "引数": { "samples": "{name, fg, bgs} の一覧", "min_ratio": "下限のコントラスト比（既定は FOCUS_RING_MIN）" },
#   "戻り値": { "problems": "失敗の説明の一覧。空なら合格" },
#   "副作用": [],
#   "エラー": { "ValueError": "色の形式が不正な時" }
# }
def check_focus_ring(samples, min_ratio=FOCUS_RING_MIN):
    # 接続前の口: probe.js はまだフォーカス枠の色を集めないため、CI からはまだ呼ばない（#103）
    problems = []
    for sample in samples:
        ratio = text_contrast(sample["fg"], sample["bgs"])
        if ratio < min_ratio:
            problems.append(
                "「{}」のフォーカス枠の比は {:.2f}（下限 {}）".format(sample["name"], ratio, min_ratio)
            )
    return problems


# {
#   "責務": { "validate_screens_doc": "画面定義の必須キーと操作の形を検査する" },
#   "処理": ["画面ごとに必須キーの有無を見る", "操作の動作名が既知かを見る", "問題を文字列の一覧にする"],
#   "引数": { "doc": "screens.json を読んだ dict" },
#   "戻り値": { "errors": "問題の説明の一覧。空なら正しい" },
#   "副作用": [],
#   "エラー": {}
# }
def validate_screens_doc(doc):
    errors = []
    if not isinstance(doc.get("sizes"), list) or not doc.get("sizes"):
        errors.append("sizes が空、または一覧ではありません")
    screens = doc.get("screens")
    if not isinstance(screens, list) or not screens:
        return errors + ["screens が空、または一覧ではありません"]
    for screen in screens:
        sid = screen.get("id", "(id なし)")
        for key in SCREEN_KEYS:
            if key not in screen:
                errors.append("{}: キー {} がありません".format(sid, key))
        for operation in screen.get("operations", []):
            if operation.get("kind") not in ("operation", "failure"):
                errors.append("{}: 操作 {} の kind が不正です".format(sid, operation.get("id")))
            for step in operation.get("steps", []):
                if step.get("action") not in STEP_ACTIONS:
                    errors.append("{}: 未知の動作 {}".format(sid, step.get("action")))
    return errors


# {
#   "責務": { "evaluate_snapshot": "1 つの画面サイズのスナップショットを検査し、検査結果の一覧を作る" },
#   "処理": ["必須の表示・操作・名前・はみ出し・重なり・エラー領域・コンソール・配色・Tab・操作を順に検査する", "スクリーンショットの有無を記録する"],
#   "引数": { "screen": "画面定義の dict", "snapshot": "ブラウザで集めた状態の dict", "size": "サイズの名前" },
#   "戻り値": { "checks": "検査結果 {id, name, required, size, result, reason} の一覧" },
#   "副作用": [],
#   "エラー": {}
# }
def evaluate_snapshot(screen, snapshot, size):
    checks = []
    elements = snapshot.get("elements", {})

    def add(check_id, required, problems):
        checks.append(
            {
                "id": check_id,
                "name": CHECK_NAMES.get(check_id, check_id),
                "required": required,
                "size": size,
                "result": "fail" if problems else "pass",
                "reason": "; ".join(problems) if problems else "問題なし",
            }
        )

    def el(testid):
        return elements.get(testid, {"exists": False, "visible": False})

    # 表示: 必須の操作部品が見える
    add(
        "display.controls_visible",
        True,
        [
            "{} が見えません".format(t)
            for t in screen["testids_visible"]
            if not el(t).get("visible")
        ],
    )
    # 表示: 必須の表示領域が存在する（見えている必要はない）
    add(
        "display.controls_present",
        True,
        ["{} がありません".format(t) for t in screen["testids_present"] if not el(t).get("exists")],
    )
    # 操作: 見えている操作部品が無効化されていない
    add(
        "control.enabled",
        True,
        ["{} が無効です".format(t) for t in screen["testids_visible"] if el(t).get("exists") and not el(t).get("enabled")],
    )
    # 名前: 操作部品に読み上げ名がある
    add(
        "label.accessible_name",
        True,
        ["{} に名前がありません".format(t) for t in screen["labelled"] if not el(t).get("name")],
    )
    # はみ出し: 横方向に画面からはみ出していない
    add(
        "layout.overflow_x",
        True,
        ["横方向に {}px はみ出しています".format(snapshot.get("scroll_width", 0) - snapshot.get("client_width", 0))]
        if snapshot.get("overflow_x")
        else [],
    )
    # 重なり: 操作部品同士が重なっていない
    overlap_problems = []
    controls = [t for t in screen["controls"] if el(t).get("visible")]
    for i, first in enumerate(controls):
        for second in controls[i + 1 :]:
            if boxes_overlap(el(first)["box"], el(second)["box"]):
                overlap_problems.append("{} と {} が重なっています".format(first, second))
    add("layout.control_overlap", True, overlap_problems)
    # エラー表示: 読み上げ対象の役割（alert / status）か aria-live がある
    region = el(screen["error_region"])
    region_ok = region.get("exists") and (
        region.get("role") in ("alert", "status") or region.get("live") in ("polite", "assertive")
    )
    add(
        "error.region",
        True,
        [] if region_ok else ["{} に alert・status・aria-live がありません".format(screen["error_region"])],
    )
    # コンソール: エラーと未処理の例外が無い
    console_problems = ["ページ例外: " + m for m in snapshot.get("page_errors", [])]
    console_problems += ["コンソールエラー: " + m for m in snapshot.get("console_errors", [])]
    add("error.console", True, console_problems)
    # 配色: 本文テキストのコントラスト比
    add("contrast.body_text", True, check_contrast(snapshot.get("contrast_samples", [])))
    # Tab: 主要な操作に到達できる
    seen = snapshot.get("tab_sequence", [])
    add(
        "reach.tab",
        True,
        ["{} に Tab で到達できません".format(t) for t in screen["must_reach"] if t not in seen],
    )
    # 操作・失敗時の表示: 手順ごとの結果
    for operation in screen["operations"]:
        result = snapshot.get("operation_results", {}).get(operation["id"])
        prefix = "operation." if operation["kind"] == "operation" else "failure."
        if result is None:
            problems = ["手順の結果がありません"]
        else:
            problems = [] if result.get("ok") else [result.get("reason", "失敗")]
        add(prefix + operation["id"], True, problems)
    # 見た目: スクリーンショットを保存したか（判定には使わない）
    add(
        "screenshot",
        False,
        [] if snapshot.get("screenshot") else ["スクリーンショットがありません"],
    )
    return checks


# {
#   "責務": { "build_report": "全画面・全サイズの検査結果を、機械で読める報告にまとめる" },
#   "処理": ["画面ごとにスナップショットを検査する", "必須の検査に fail が 1 つでもあれば不合格にする", "未対象の画面の一覧を添える"],
#   "引数": { "doc": "screens.json を読んだ dict", "snapshots": "画面 id をキーに、サイズ名ごとのスナップショットを入れた dict" },
#   "戻り値": { "report": "result.json に書く dict" },
#   "副作用": [],
#   "エラー": { "KeyError": "画面 id のスナップショットが無い時" }
# }
def build_report(doc, snapshots):
    screens_out = []
    failures = 0
    for screen in doc["screens"]:
        checks = []
        for size in doc["sizes"]:
            snapshot = snapshots[screen["id"]][size["name"]]
            checks += evaluate_snapshot(screen, snapshot, size["name"])
        required_fail = [c for c in checks if c["required"] and c["result"] == "fail"]
        failures += len(required_fail)
        screens_out.append(
            {
                "id": screen["id"],
                "path": screen["path"],
                "ok": not required_fail,
                "checks": checks,
            }
        )
    return {
        "schema": "kadoka-ui-analyzer-report/1",
        "ok": failures == 0,
        "required_failures": failures,
        "sizes": [s["name"] for s in doc["sizes"]],
        "screens": screens_out,
        "planned_screens": doc.get("planned_screens", []),
    }
