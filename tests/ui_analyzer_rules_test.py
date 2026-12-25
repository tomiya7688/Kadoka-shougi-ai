"""UI Analyzer の判定ロジックの検査（ブラウザ不要、標準ライブラリの unittest）。

実行: python3 -m unittest tests/ui_analyzer_rules_test.py -v
"""

import copy
import importlib.util
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
RULES_PATH = REPO / "tools" / "ui_analyzer" / "rules.py"
SCREENS_PATH = REPO / "tools" / "ui_analyzer" / "screens.json"


def load_rules():
    # tools/ui_analyzer/rules.py は標準ライブラリだけで書かれているので、パスから直接読み込む
    spec = importlib.util.spec_from_file_location("ui_analyzer_rules", RULES_PATH)
    module = importlib.util.module_from_spec(spec)
    sys.modules["ui_analyzer_rules"] = module
    spec.loader.exec_module(module)
    return module


rules = load_rules()


def box(x, y, width, height):
    return {"x": x, "y": y, "width": width, "height": height}


def good_snapshot():
    # すべての検査が合格する状態のスナップショット
    return {
        "elements": {
            "reset-button": {"exists": True, "visible": True, "enabled": True, "role": "", "live": "", "name": "既定値に戻す", "box": box(0, 0, 100, 30)},
            "copy-button": {"exists": True, "visible": True, "enabled": True, "role": "", "live": "", "name": "コピー", "box": box(200, 0, 100, 30)},
            "error-box": {"exists": True, "visible": False, "enabled": False, "role": "alert", "live": "", "name": "", "box": box(0, 50, 0, 0)},
        },
        "contrast_samples": [{"text": "本文", "fg": "rgb(0, 0, 0)", "bgs": ["rgba(0, 0, 0, 0)", "rgb(255, 255, 255)"]}],
        "overflow_x": False,
        "scroll_width": 800,
        "client_width": 800,
        "tab_sequence": ["reset-button", "copy-button"],
        "operation_results": {"op1": {"ok": True, "reason": ""}},
        "page_errors": [],
        "console_errors": [],
        "screenshot": "/tmp/shot.png",
    }


def sample_screen():
    return {
        "id": "s",
        "path": "/s/index.html",
        "testids_visible": ["reset-button", "copy-button"],
        "testids_present": ["error-box"],
        "labelled": ["reset-button", "copy-button"],
        "controls": ["reset-button", "copy-button"],
        "error_region": "error-box",
        "must_reach": ["reset-button", "copy-button"],
        "operations": [{"id": "op1", "kind": "operation", "steps": []}],
    }


def by_id(checks):
    return {c["id"]: c for c in checks}


class ParseAndContrastTest(unittest.TestCase):
    # {
    #   "責務": { "ParseAndContrastTest": "色の解析とコントラスト比の計算が WCAG の値と合うことを確かめる" },
    #   "処理": ["rgb と rgba の解析を確かめる", "黒と白の比が 21 になることを確かめる", "半透明の重なりを確かめる"],
    #   "副作用": [],
    #   "エラー": {}
    # }

    def test_parse_rgb_and_rgba(self):
        self.assertEqual(rules.parse_rgba("rgb(1, 2, 3)"), (1.0, 2.0, 3.0, 1.0))
        self.assertEqual(rules.parse_rgba("rgba(0, 0, 0, 0.5)"), (0.0, 0.0, 0.0, 0.5))

    def test_parse_rejects_unknown_format(self):
        with self.assertRaises(ValueError):
            rules.parse_rgba("red")
        with self.assertRaises(ValueError):
            rules.parse_rgba("rgb(1, 2)")

    def test_black_on_white_is_21(self):
        ratio = rules.contrast_ratio((0, 0, 0), (255, 255, 255))
        self.assertAlmostEqual(ratio, 21.0, places=6)

    def test_same_color_is_1(self):
        self.assertAlmostEqual(rules.contrast_ratio((10, 20, 30), (10, 20, 30)), 1.0)

    def test_light_gray_on_white_fails_threshold(self):
        ratio = rules.text_contrast("rgb(204, 204, 204)", ["rgb(255, 255, 255)"])
        self.assertLess(ratio, rules.CONTRAST_MIN)

    def test_transparent_background_is_skipped_and_semi_transparent_fg_is_blended(self):
        # 背景は白、文字は半透明の黒（白に混ざって灰色になる）
        ratio = rules.text_contrast("rgba(0, 0, 0, 0.5)", ["rgba(0, 0, 0, 0)", "rgb(255, 255, 255)"])
        self.assertLess(ratio, 4.5)
        self.assertGreater(ratio, 1.0)


class ContrastCheckTest(unittest.TestCase):
    # {
    #   "責務": { "ContrastCheckTest": "本文の配色の検査が基準の前後で正しく判定することを確かめる" },
    #   "処理": ["基準を満たす組は問題なし", "基準未満の組は説明つきで失敗する"],
    #   "副作用": [],
    #   "エラー": {}
    # }

    def test_passing_sample_has_no_problem(self):
        samples = [{"text": "本文", "fg": "rgb(0, 0, 0)", "bgs": ["rgb(255, 255, 255)"]}]
        self.assertEqual(rules.check_contrast(samples), [])

    def test_failing_sample_is_reported_with_text(self):
        samples = [{"text": "薄い文字", "fg": "rgb(204, 204, 204)", "bgs": ["rgb(255, 255, 255)"]}]
        problems = rules.check_contrast(samples)
        self.assertEqual(len(problems), 1)
        self.assertIn("薄い文字", problems[0])


class OverlapTest(unittest.TestCase):
    # {
    #   "責務": { "OverlapTest": "矩形の重なりの判定を確かめる" },
    #   "処理": ["離れた矩形は重ならない", "1px だけの接触は重ならない", "内側に入る矩形は重なる"],
    #   "副作用": [],
    #   "エラー": {}
    # }

    def test_separated_boxes_do_not_overlap(self):
        self.assertFalse(rules.boxes_overlap(box(0, 0, 10, 10), box(20, 0, 10, 10)))

    def test_edge_touch_does_not_overlap(self):
        self.assertFalse(rules.boxes_overlap(box(0, 0, 10, 10), box(10, 0, 10, 10)))

    def test_inner_box_overlaps(self):
        self.assertTrue(rules.boxes_overlap(box(0, 0, 10, 10), box(2, 2, 3, 3)))


class EvaluateSnapshotTest(unittest.TestCase):
    # {
    #   "責務": { "EvaluateSnapshotTest": "1 サイズの状態から検査結果が正しく作られることを確かめる" },
    #   "処理": ["全部合格の状態は必須の失敗なし", "1 つずつ不具合を入れて、対応する検査だけが失敗することを確かめる"],
    #   "副作用": [],
    #   "エラー": {}
    # }

    def test_good_snapshot_passes_all_required_checks(self):
        checks = rules.evaluate_snapshot(sample_screen(), good_snapshot(), "desktop")
        required_fail = [c for c in checks if c["required"] and c["result"] == "fail"]
        self.assertEqual(required_fail, [])
        self.assertEqual(by_id(checks)["screenshot"]["result"], "pass")

    def test_disabled_control_fails_enabled_check(self):
        snap = good_snapshot()
        snap["elements"]["copy-button"]["enabled"] = False
        checks = by_id(rules.evaluate_snapshot(sample_screen(), snap, "desktop"))
        self.assertEqual(checks["control.enabled"]["result"], "fail")
        self.assertEqual(checks["label.accessible_name"]["result"], "pass")

    def test_missing_name_fails_label_check(self):
        snap = good_snapshot()
        snap["elements"]["reset-button"]["name"] = ""
        checks = by_id(rules.evaluate_snapshot(sample_screen(), snap, "desktop"))
        self.assertEqual(checks["label.accessible_name"]["result"], "fail")

    def test_overflow_fails_layout_check(self):
        snap = good_snapshot()
        snap["overflow_x"] = True
        snap["scroll_width"] = 1000
        checks = by_id(rules.evaluate_snapshot(sample_screen(), snap, "mobile"))
        self.assertEqual(checks["layout.overflow_x"]["result"], "fail")
        self.assertIn("200px", checks["layout.overflow_x"]["reason"])

    def test_overlapping_controls_fail_overlap_check(self):
        snap = good_snapshot()
        snap["elements"]["copy-button"]["box"] = box(10, 0, 100, 30)
        checks = by_id(rules.evaluate_snapshot(sample_screen(), snap, "desktop"))
        self.assertEqual(checks["layout.control_overlap"]["result"], "fail")

    def test_error_region_without_live_role_fails(self):
        snap = good_snapshot()
        snap["elements"]["error-box"]["role"] = ""
        checks = by_id(rules.evaluate_snapshot(sample_screen(), snap, "desktop"))
        self.assertEqual(checks["error.region"]["result"], "fail")

    def test_console_error_fails(self):
        snap = good_snapshot()
        snap["console_errors"] = ["boom"]
        checks = by_id(rules.evaluate_snapshot(sample_screen(), snap, "desktop"))
        self.assertEqual(checks["error.console"]["result"], "fail")

    def test_unreached_control_fails_tab_check(self):
        snap = good_snapshot()
        snap["tab_sequence"] = ["reset-button"]
        checks = by_id(rules.evaluate_snapshot(sample_screen(), snap, "desktop"))
        self.assertEqual(checks["reach.tab"]["result"], "fail")

    def test_failed_operation_fails_its_check(self):
        snap = good_snapshot()
        snap["operation_results"]["op1"] = {"ok": False, "reason": "値が違う"}
        checks = by_id(rules.evaluate_snapshot(sample_screen(), snap, "desktop"))
        self.assertEqual(checks["operation.op1"]["result"], "fail")
        self.assertEqual(checks["operation.op1"]["reason"], "値が違う")

    def test_missing_operation_result_fails(self):
        snap = good_snapshot()
        snap["operation_results"] = {}
        checks = by_id(rules.evaluate_snapshot(sample_screen(), snap, "desktop"))
        self.assertEqual(checks["operation.op1"]["result"], "fail")

    def test_missing_screenshot_is_recorded_but_not_required(self):
        snap = good_snapshot()
        snap["screenshot"] = None
        checks = by_id(rules.evaluate_snapshot(sample_screen(), snap, "desktop"))
        self.assertEqual(checks["screenshot"]["result"], "fail")
        self.assertFalse(checks["screenshot"]["required"])


class BuildReportTest(unittest.TestCase):
    # {
    #   "責務": { "BuildReportTest": "全体の報告が必須の失敗で合否を決めることを確かめる" },
    #   "処理": ["合格の時は ok が True", "必須の失敗が 1 つでもあれば ok が False", "スクリーンショットの失敗だけなら合格"],
    #   "副作用": [],
    #   "エラー": {}
    # }

    def doc(self):
        return {"sizes": [{"name": "desktop", "width": 1280, "height": 800}], "screens": [sample_screen()], "planned_screens": []}

    def test_ok_when_all_required_pass(self):
        report = rules.build_report(self.doc(), {"s": {"desktop": good_snapshot()}})
        self.assertTrue(report["ok"])
        self.assertEqual(report["required_failures"], 0)
        self.assertEqual(report["schema"], "kadoka-ui-analyzer-report/1")

    def test_not_ok_when_required_fails(self):
        snap = good_snapshot()
        snap["console_errors"] = ["boom"]
        report = rules.build_report(self.doc(), {"s": {"desktop": snap}})
        self.assertFalse(report["ok"])
        self.assertEqual(report["required_failures"], 1)
        self.assertFalse(report["screens"][0]["ok"])

    def test_missing_screenshot_alone_keeps_ok(self):
        snap = good_snapshot()
        snap["screenshot"] = None
        report = rules.build_report(self.doc(), {"s": {"desktop": snap}})
        self.assertTrue(report["ok"])


class ScreensDocTest(unittest.TestCase):
    # {
    #   "責務": { "ScreensDocTest": "画面定義の検査が実際の定義と不正な定義を見分けることを確かめる" },
    #   "処理": ["実際の screens.json は問題なし", "キーの欠落と未知の動作を見つける"],
    #   "副作用": [],
    #   "エラー": {}
    # }

    def test_repository_screens_are_valid(self):
        import json

        doc = json.loads(SCREENS_PATH.read_text(encoding="utf-8"))
        self.assertEqual(rules.validate_screens_doc(doc), [])

    def test_missing_key_is_reported(self):
        import json

        doc = json.loads(SCREENS_PATH.read_text(encoding="utf-8"))
        broken = copy.deepcopy(doc)
        del broken["screens"][0]["error_region"]
        errors = rules.validate_screens_doc(broken)
        self.assertTrue(any("error_region" in e for e in errors))

    def test_unknown_action_is_reported(self):
        import json

        doc = json.loads(SCREENS_PATH.read_text(encoding="utf-8"))
        broken = copy.deepcopy(doc)
        broken["screens"][0]["operations"][0]["steps"][0]["action"] = "hover"
        errors = rules.validate_screens_doc(broken)
        self.assertTrue(any("hover" in e for e in errors))


class TabOrderAndFocusRingTest(unittest.TestCase):
    # 接続前の口（#103）の純粋関数の検査。CI からはまだ呼ばないため、関数の振る舞いだけを確かめる。

    def test_tab_order_in_expected_sequence_passes(self):
        actual = ["a", "x", "b", "c"]
        self.assertEqual(rules.check_tab_order(["a", "b", "c"], actual), [])

    def test_tab_order_reversed_fails(self):
        problems = rules.check_tab_order(["a", "b"], ["b", "a"])
        self.assertEqual(len(problems), 1)
        self.assertIn("b", problems[0])

    def test_tab_order_unreached_fails(self):
        problems = rules.check_tab_order(["a", "z"], ["a"])
        self.assertTrue(any("z" in p and "到達" in p for p in problems))

    def test_focus_ring_contrast_threshold(self):
        # 白背景に白い枠は不合格、黒い枠は合格
        white_ring = {"name": "reset-button", "fg": "rgb(255, 255, 255)", "bgs": ["rgb(255, 255, 255)"]}
        black_ring = {"name": "reset-button", "fg": "rgb(0, 0, 0)", "bgs": ["rgb(255, 255, 255)"]}
        self.assertEqual(len(rules.check_focus_ring([white_ring])), 1)
        self.assertEqual(rules.check_focus_ring([black_ring]), [])

    def test_focus_ring_min_ratio_is_parameter(self):
        # 下限を変えると判定も変わる（仮の値 #103 を呼び出し側で置き換えられることを確かめる）
        sample = {"name": "x", "fg": "rgb(118, 118, 118)", "bgs": ["rgb(255, 255, 255)"]}
        self.assertTrue(rules.check_focus_ring([sample], min_ratio=10.0))
        self.assertEqual(rules.check_focus_ring([sample], min_ratio=1.0), [])


if __name__ == "__main__":
    unittest.main()
