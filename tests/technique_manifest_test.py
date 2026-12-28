"""AI Technique Manifest v1 の検査（標準ライブラリの unittest のみを使う）。

実行: python3 -m unittest tests/technique_manifest_test.py -v
"""

from __future__ import annotations

import copy
import hashlib
import json
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "technique_manifest"))

import technique_manifest as tm  # noqa: E402

# {"責務": {"REGISTRY_FIXTURE": "C++ の試験と共有する登録文書"}}
REGISTRY_FIXTURE = REPO / "tests" / "fixtures" / "technique_participants" / "registry_v1.txt"


# {
#   "責務": {"_example_participants": "例の manifest 3件から固定の指定で登録情報を作る"},
#   "処理": ["fixture（C++ の試験も読む）と同じ指定で to_participant を呼ぶ"],
#   "戻り値": "登録情報の dict の一覧"
# }
def _example_participants() -> list[dict]:
    def load(name: str) -> dict:
        return json.loads((tm.EXAMPLE_DIR / f"{name}.json").read_text(encoding="utf-8"))

    return [
        tm.to_participant(
            load("alpha_beta_search"),
            game="shogi",
            variant="cpu_light",
            kind="classical",
            layer="full",
            search_config={"depth": "4"},
        ),
        tm.to_participant(
            load("pure_cma_es"),
            game="shogi",
            variant="cpu_light",
            kind="experimental",
            model_id="cma-shogi-weights",
            model_version="0.1.0",
        ),
        tm.to_participant(
            load("flat_monte_carlo"),
            game="othello",
            variant=load("flat_monte_carlo")["hardware"]["variants"][0]["name"],
            kind="classical",
            layer="raw",
        ),
    ]


# {
#   "責務": {"TechniqueManifestTest": "AI Technique Manifest v1 の schema と検査規則を確かめる"},
#   "処理": ["例の manifest が有効であることを確かめる", "不正な例が指定の検査コードで拒否されることを確かめる"],
#   "補足": ["有効な基準の manifest は shogi の alpha-beta 探索とし、各テストで1か所だけ壊す"]
# }
class TechniqueManifestTest(unittest.TestCase):
    # {
    #   "責務": {"_valid": "有効な基準の manifest を作る"},
    #   "処理": ["example の alpha_beta_search.json と同じ内容を返す"],
    #   "戻り値": "有効な manifest の dict"
    # }
    @staticmethod
    def _valid() -> dict:
        return {
            "format": "kadoka.technique_manifest.v1",
            "technique_id": "alpha_beta_search",
            "version": "1.0.0",
            "applicable_games": ["shogi"],
            "information_type": "perfect",
            "role": "search",
            "layer": "any",
            "training_required": False,
            "inference_cost": "medium",
            "training_cost": "none",
            "hardware": {
                "cpu_supported": True,
                "gpu_supported": False,
                "gpu_required": False,
                "variants": [{"name": "cpu_light", "device": "cpu", "size_class": "light"}],
            },
            "stochasticity": "deterministic",
            "confidence_support": False,
            "checkpoint_support": {"supported": False, "format": None},
            "io_contract": {"input": "合法手と評価", "output": "最善手"},
            "strengths": ["再現できる"],
            "failure_modes": [],
            "source": {"project": "Kadoka-shougi-ai", "reference": "doc/ai/tree/ALPHA_BETA_SEARCH_V1.md"},
            "license": "MIT",
            "experiment_evidence": [],
            "compatible_adapter_capabilities": ["legal_move_generation"],
            "cross_game_review": {"status": "not_reviewed", "reviewed_games": []},
        }

    # {
    #   "責務": {"_codes": "検査結果の違反から検査コードだけを取り出す"},
    #   "引数": {"errors": "validate の戻り値"},
    #   "戻り値": "検査コードの集合"
    # }
    @staticmethod
    def _codes(errors: list[str]) -> set[str]:
        return {error.split(" ", 1)[0] for error in errors}

    # {
    #   "責務": {"test_examples_are_valid": "同梱の例の manifest がすべて有効であることを確かめる"},
    #   "処理": ["models/examples/technique_manifests の JSON を validate_file で検査する", "3件あることを確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_examples_are_valid(self) -> None:
        paths = sorted(tm.EXAMPLE_DIR.glob("*.json"))
        self.assertEqual(len(paths), 3)
        for path in paths:
            with self.subTest(path=path.name):
                self.assertEqual(tm.validate_file(path), [])

    # {
    #   "責務": {"test_valid_base_has_no_errors": "基準の manifest が違反なしになることを確かめる"},
    #   "処理": ["validate の戻り値が空であることを確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_valid_base_has_no_errors(self) -> None:
        self.assertEqual(tm.validate(self._valid()), [])

    # {
    #   "責務": {"test_root_must_be_object": "ルートがオブジェクトでないと拒否することを確かめる"},
    #   "処理": ["配列を渡して TM001 になることを確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_root_must_be_object(self) -> None:
        self.assertEqual(self._codes(tm.validate([])), {"TM001"})

    # {
    #   "責務": {"test_identity_fields": "format、technique_id、version の不正を拒否することを確かめる"},
    #   "処理": ["format の誤り（TM101）、大文字始まりの id（TM102）、semver でない版（TM103）を1件ずつ確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_identity_fields(self) -> None:
        data = self._valid()
        data["format"] = "kadoka.best_manifest.v1"
        self.assertEqual(self._codes(tm.validate(data)), {"TM101"})

        data = self._valid()
        data["technique_id"] = "AlphaBeta"
        self.assertEqual(self._codes(tm.validate(data)), {"TM102"})

        data = self._valid()
        data["version"] = "1.0"
        self.assertEqual(self._codes(tm.validate(data)), {"TM103"})

    # {
    #   "責務": {"test_games_and_enums": "game 名と列挙値の不正を拒否することを確かめる"},
    #   "処理": ["未知の game（TM104）、重複する game（TM104）、列挙外の layer（TM107）を確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_games_and_enums(self) -> None:
        data = self._valid()
        data["applicable_games"] = ["chess"]
        self.assertEqual(self._codes(tm.validate(data)), {"TM104"})

        data = self._valid()
        data["applicable_games"] = ["shogi", "shogi"]
        self.assertEqual(self._codes(tm.validate(data)), {"TM104"})

        data = self._valid()
        data["layer"] = "mini"
        self.assertEqual(self._codes(tm.validate(data)), {"TM107"})

    # {
    #   "責務": {"test_training_cost_consistency": "学習の要否と training_cost の矛盾を拒否することを確かめる"},
    #   "処理": ["学習不要なのに high（TM111）、学習必要なのに none（TM111）を確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_training_cost_consistency(self) -> None:
        data = self._valid()
        data["training_cost"] = "high"
        self.assertEqual(self._codes(tm.validate(data)), {"TM111"})

        data = self._valid()
        data["training_required"] = True
        self.assertEqual(self._codes(tm.validate(data)), {"TM111"})

    # {
    #   "責務": {"test_hardware_variants": "CPU/GPU の対応と variant の整合を確かめる"},
    #   "処理": ["GPU variant を GPU 非対応の手法に付けると TM114", "CPU も GPU も対応しないと TM113", "gpu_required なのに gpu_supported が偽だと TM113"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_hardware_variants(self) -> None:
        data = self._valid()
        data["hardware"]["variants"].append({"name": "gpu_heavy", "device": "gpu", "size_class": "heavy"})
        self.assertEqual(self._codes(tm.validate(data)), {"TM114"})

        data = self._valid()
        data["hardware"]["cpu_supported"] = False
        self.assertEqual(self._codes(tm.validate(data)), {"TM113", "TM114"})

        data = self._valid()
        data["hardware"]["gpu_required"] = True
        self.assertEqual(self._codes(tm.validate(data)), {"TM113"})

    # {
    #   "責務": {"test_checkpoint_is_separate": "手法の manifest に具体的な checkpoint を入れられないことを確かめる"},
    #   "処理": ["checkpoint_id の項目は未知の項目（TM126）として拒否する", "supported が true なのに format が null なら TM117"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_checkpoint_is_separate(self) -> None:
        data = self._valid()
        data["checkpoint_id"] = "kadoka.shogi.example.weights"
        self.assertEqual(self._codes(tm.validate(data)), {"TM126"})

        data = self._valid()
        data["checkpoint_support"] = {"supported": True, "format": None}
        self.assertEqual(self._codes(tm.validate(data)), {"TM117"})

    # {
    #   "責務": {"test_missing_and_unknown_fields": "欠落項目と未知の項目を検出することを確かめる"},
    #   "処理": ["license を削除すると TM127（空の license と同じく TM121 も出る）", "未知の項目 extra を足すと TM126"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_missing_and_unknown_fields(self) -> None:
        data = self._valid()
        del data["license"]
        self.assertEqual(self._codes(tm.validate(data)), {"TM121", "TM127"})

        data = self._valid()
        data["extra"] = 1
        self.assertEqual(self._codes(tm.validate(data)), {"TM126"})

    # {
    #   "責務": {"test_source_and_capabilities": "出典、ライセンス、capability の欠落を拒否することを確かめる"},
    #   "処理": ["出典の reference が空だと TM120", "license が空だと TM121", "capability が空配列だと TM123"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_source_and_capabilities(self) -> None:
        data = self._valid()
        data["source"]["reference"] = " "
        self.assertEqual(self._codes(tm.validate(data)), {"TM120"})

        data = self._valid()
        data["license"] = ""
        self.assertEqual(self._codes(tm.validate(data)), {"TM121"})

        data = self._valid()
        data["compatible_adapter_capabilities"] = []
        self.assertEqual(self._codes(tm.validate(data)), {"TM123"})

    # {
    #   "責務": {"test_cross_game_review": "ゲーム横断の確認状態の整合を確かめる"},
    #   "処理": ["reviewed なのに確認済み game が無いと TM124", "not_reviewed なのに確認済み game があると TM124", "確認済み game が applicable_games の外だと TM124"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_cross_game_review(self) -> None:
        data = self._valid()
        data["cross_game_review"] = {"status": "reviewed", "reviewed_games": []}
        self.assertEqual(self._codes(tm.validate(data)), {"TM124"})

        data = self._valid()
        data["cross_game_review"] = {"status": "not_reviewed", "reviewed_games": ["shogi"]}
        self.assertEqual(self._codes(tm.validate(data)), {"TM124"})

        data = self._valid()
        data["cross_game_review"] = {"status": "reviewed", "reviewed_games": ["tetris"]}
        self.assertEqual(self._codes(tm.validate(data)), {"TM124"})

    # {
    #   "責務": {"test_unhashable_values_do_not_crash": "配列や辞書の値でも例外にならず違反として返ることを確かめる"},
    #   "処理": ["training_cost と device に配列を入れ、TM110 と TM114 の違反になることを確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_unhashable_values_do_not_crash(self) -> None:
        data = self._valid()
        data["training_cost"] = ["none"]
        self.assertIn("TM110", self._codes(tm.validate(data)))

        data = self._valid()
        data["hardware"]["variants"][0]["device"] = ["cpu"]
        self.assertEqual(self._codes(tm.validate(data)), {"TM114"})

    # {
    #   "責務": {"test_invalid_json_file": "JSON として読めないファイルを TM000 で返すことを確かめる"},
    #   "処理": ["一時ファイルに不正な JSON を書き、validate_file の戻り値を確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_invalid_json_file(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "broken.json"
            path.write_text("{", encoding="utf-8")
            errors = tm.validate_file(path)
            self.assertEqual(len(errors), 1)
            self.assertIn("TM000", errors[0])

    # {
    #   "責務": {"test_valid_file_roundtrip": "書き出した有効な manifest が validate_file で有効になることを確かめる"},
    #   "処理": ["基準の manifest を JSON に書き出し、validate_file の戻り値が空であることを確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_valid_file_roundtrip(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "valid.json"
            path.write_text(json.dumps(self._valid(), ensure_ascii=False), encoding="utf-8")
            self.assertEqual(tm.validate_file(path), [])

    # {
    #   "責務": {"test_base_not_mutated": "テストが基準の manifest を変えていないことを確かめる"},
    #   "処理": ["copy.deepcopy で変更した結果が基準と独立であることを確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_base_not_mutated(self) -> None:
        base = self._valid()
        changed = copy.deepcopy(base)
        changed["license"] = ""
        self.assertEqual(tm.validate(base), [])


class TechniqueManifestSchemaTest(unittest.TestCase):
    """schema（JSON Schema の写し）と検査の正本の規則が一致することを確かめる。"""

    # {
    #   "責務": {"_schema": "schema ファイルを読み込む"},
    #   "処理": ["models/schemas の JSON を読み、オブジェクトとして返す"],
    #   "戻り値": "schema の辞書"
    # }
    @staticmethod
    def _schema() -> dict:
        path = tm.REPO / "models" / "schemas" / "technique_manifest_v1.schema.json"
        return json.loads(path.read_text(encoding="utf-8"))

    # {
    #   "責務": {"test_required_keys_match_validator": "必須項目が検査の正本の項目と一致することを確かめる"},
    #   "処理": ["schema の required と検査の TOP_LEVEL_KEYS を比べる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_required_keys_match_validator(self) -> None:
        schema = self._schema()
        self.assertEqual(set(schema["required"]), set(tm.TOP_LEVEL_KEYS))
        self.assertFalse(schema["additionalProperties"])

    # {
    #   "責務": {"test_enums_match_validator": "列挙値が検査の正本の値と一致することを確かめる"},
    #   "処理": ["各項目の enum と検査の定数を比べる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_enums_match_validator(self) -> None:
        props = self._schema()["properties"]
        self.assertEqual(props["format"]["const"], tm.FORMAT)
        self.assertEqual(set(props["applicable_games"]["items"]["enum"]), set(tm.VALID_GAMES))
        self.assertEqual(set(props["information_type"]["enum"]), set(tm.INFORMATION_TYPES))
        self.assertEqual(set(props["role"]["enum"]), set(tm.ROLES))
        self.assertEqual(set(props["layer"]["enum"]), set(tm.LAYERS))
        self.assertEqual(set(props["inference_cost"]["enum"]), set(tm.INFERENCE_COSTS))
        self.assertEqual(set(props["training_cost"]["enum"]), set(tm.TRAINING_COSTS))
        variant = props["hardware"]["properties"]["variants"]["items"]["properties"]
        self.assertEqual(set(variant["device"]["enum"]), set(tm.DEVICES))
        self.assertEqual(set(variant["size_class"]["enum"]), set(tm.SIZE_CLASSES))
        self.assertEqual(set(props["stochasticity"]["enum"]), set(tm.STOCHASTICITY))
        review = props["cross_game_review"]["properties"]
        self.assertEqual(set(review["status"]["enum"]), set(tm.REVIEW_STATUSES))

    # {
    #   "責務": {"test_cross_field_rules_are_written": "項目どうしの規則（TM111、TM113、TM114、TM117、TM124 に当たる条件）が schema に if/then として写されていることを確かめる"},
    #   "処理": ["トップ、hardware、checkpoint_support、cross_game_review の allOf / anyOf が存在し、if を含むことを確かめる"],
    #   "戻り値": "なし（unittest の検査）",
    #   "補足": ["条件の評価そのものは JSON Schema の検証器が要るため、ここでは写しの有無だけを確かめる（検証器は依存を増やさないため未導入）"]
    # }
    def test_cross_field_rules_are_written(self) -> None:
        schema = self._schema()
        props = schema["properties"]
        self.assertTrue(all("if" in rule for rule in schema["allOf"]))
        self.assertEqual(len(schema["allOf"]), 2)
        hardware = props["hardware"]
        self.assertIn("anyOf", hardware)
        self.assertEqual(len(hardware["allOf"]), 3)
        self.assertEqual(len(props["checkpoint_support"]["allOf"]), 2)
        self.assertEqual(len(props["cross_game_review"]["allOf"]), 2)


# {
#   "責務": {"ConfigHashTest": "設定 hash（KADOKA Best と同じ正規化規則）の純粋ロジックを確かめる"},
#   "処理": ["既知の値、キー順に依らないこと、UTF-8 byte 順の並び、不正な入力の拒否を確かめる"],
#   "補足": ["設定の中身（DecisionLimits など）は #208 の規則に依るため、ここでは汎用の dict だけを扱う"]
# }
class ConfigHashTest(unittest.TestCase):
    # {
    #   "責務": {"test_empty_config_known_value": "空 config の hash が既知の値と一致することを確かめる"},
    #   "処理": ["config {} の hash を KADOKA Best の文書の値と比べる"],
    #   "戻り値": "なし（失敗は assert で報告する）"
    # }
    def test_empty_config_known_value(self) -> None:
        self.assertEqual(
            tm.config_hash({}),
            "sha256:44136fa355b3678a1146ad16f7e8649e94fb4fc21fe77e8310c060f61caaff8a",
        )

    # {
    #   "責務": {"test_key_order_does_not_change_hash": "キーの挿入順に依らず同じ hash になることを確かめる"},
    #   "処理": ["同じ内容を異なる順で作った dict の hash を比べる（入れ子も含む）"],
    #   "戻り値": "なし（失敗は assert で報告する）"
    # }
    def test_key_order_does_not_change_hash(self) -> None:
        first = {"b": 1, "a": {"y": [1, 2], "x": True}}
        second = {"a": {"x": True, "y": [1, 2]}, "b": 1}
        self.assertEqual(tm.config_hash(first), tm.config_hash(second))

    # {
    #   "責務": {"test_keys_sorted_by_utf8_bytes": "非 ASCII のキーが UTF-8 byte 列の順に並ぶことを確かめる"},
    #   "処理": ["'あ'（UTF-8 は E3 で始まる）と 'z'（7A）の順で、期待する正規化 JSON の hash と比べる"],
    #   "戻り値": "なし（失敗は assert で報告する）"
    # }
    def test_keys_sorted_by_utf8_bytes(self) -> None:
        expected_text = '{"z":1,"あ":2}'
        expected = "sha256:" + hashlib.sha256(expected_text.encode("utf-8")).hexdigest()
        self.assertEqual(tm.config_hash({"あ": 2, "z": 1}), expected)

    # {
    #   "責務": {"test_format_and_value_change": "形式（接頭辞と64桁の小文字16進数）を満たし、値が変わると hash も変わることを確かめる"},
    #   "処理": ["正規表現で形式を確かめ、1つの値を変えた config と hash が異なることを確かめる"],
    #   "戻り値": "なし（失敗は assert で報告する）"
    # }
    def test_format_and_value_change(self) -> None:
        value = tm.config_hash({"depth": 4})
        self.assertRegex(value, r"^sha256:[0-9a-f]{64}$")
        self.assertNotEqual(value, tm.config_hash({"depth": 5}))

    # {
    #   "責務": {"test_rejects_invalid_input": "dict 以外と NaN を含む config を拒否することを確かめる"},
    #   "処理": ["list を TypeError、NaN を ValueError で拒否することを確かめる"],
    #   "戻り値": "なし（失敗は assert で報告する）"
    # }
    def test_rejects_invalid_input(self) -> None:
        with self.assertRaises(TypeError):
            tm.config_hash([1, 2])  # type: ignore[arg-type]
        with self.assertRaises(ValueError):
            tm.config_hash({"rate": float("nan")})


# {
#   "責務": {"ParticipantConversionTest": "manifest から AI Pool の登録情報への変換を確かめる"},
#   "処理": ["C++ と共有する fixture との一致、ID の区別、不正な指定の拒否を確かめる"]
# }
class ParticipantConversionTest(unittest.TestCase):
    # {
    #   "責務": {"test_matches_registry_fixture": "例の manifest の変換結果が fixture と一致することを確かめる"},
    #   "処理": ["serialize_participants の出力を fixture（C++ の試験が読み込む）と比べる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_matches_registry_fixture(self) -> None:
        text = tm.serialize_participants(_example_participants())
        self.assertEqual(text, REGISTRY_FIXTURE.read_bytes().decode("utf-8"))

    # {
    #   "責務": {"test_identity_distinguishes_choices": "手法の版、ゲーム、設定が違えば ID が変わることを確かめる"},
    #   "処理": ["同じ指定は同じ ID、1項目だけ変えた指定は別の ID になることと、入力を変更しないことを確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_identity_distinguishes_choices(self) -> None:
        manifest = TechniqueManifestTest._valid()
        manifest["applicable_games"] = ["shogi", "othello"]
        original = copy.deepcopy(manifest)
        options = {"game": "shogi", "variant": "cpu_light", "kind": "classical", "layer": "raw"}
        base = tm.to_participant(manifest, **options)["id"]
        self.assertEqual(tm.to_participant(manifest, **options)["id"], base)
        self.assertNotEqual(tm.to_participant(manifest, **{**options, "game": "othello"})["id"], base)
        self.assertNotEqual(tm.to_participant(manifest, **options, time_control_config={"ms": "1"})["id"], base)
        self.assertEqual(manifest, original)
        manifest["version"] = "1.0.1"
        self.assertNotEqual(tm.to_participant(manifest, **options)["id"], base)

    # {
    #   "責務": {"test_rejects_invalid_requests": "manifest や登録の規則に合わない指定を拒否することを確かめる"},
    #   "処理": ["game、variant、kind、layer、checkpoint、設定の型と予約キー、token、重複 ID の違反を確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_rejects_invalid_requests(self) -> None:
        manifest = TechniqueManifestTest._valid()
        options = {"game": "shogi", "variant": "cpu_light", "kind": "classical", "layer": "raw"}
        for change in (
            {"game": "tetris"},
            {"variant": "gpu_heavy"},
            {"kind": "official"},
            {"layer": None},
            {"layer": "any"},
            {"model_id": "weights", "model_version": "1"},
            {"search_config": {"depth": 4}},
            {"search_config": {"game": "othello"}},
        ):
            with self.subTest(change=change), self.assertRaises(ValueError):
                tm.to_participant(manifest, **{**options, **change})

        with self.assertRaises(ValueError):
            tm.to_participant({**manifest, "license": ""}, **options)
        with self.assertRaises(ValueError):
            tm.to_participant({**manifest, "layer": "full"}, **options)

        trained = {**manifest, "checkpoint_support": {"supported": True, "format": "kadoka.weights"}}
        with self.assertRaises(ValueError):
            tm.to_participant(trained, **options)
        with self.assertRaises(ValueError):
            tm.to_participant(trained, **options, model_id="bad id", model_version="1")

        participant = tm.to_participant(manifest, **options)
        with self.assertRaises(ValueError):
            tm.serialize_participants([participant, participant])


if __name__ == "__main__":
    unittest.main()
