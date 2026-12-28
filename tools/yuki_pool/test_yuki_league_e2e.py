#!/usr/bin/env python3
"""ユキムラの登録から League の USI 対局記録と同一 compute 判定までの通し試験（#517）。

引数に kadoka_yuki_league_record の実行ファイルを渡す。エンジンは偽 USI エンジンで、実重みと実対局ではない。
"""

from __future__ import annotations

import contextlib
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

_HERE = os.path.dirname(os.path.abspath(__file__))
_ROOT = os.path.dirname(os.path.dirname(_HERE))
# -I（隔離モード）でも同じ階層と usi_match を読めるように、import 経路を明示する。
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.join(_ROOT, "tools", "usi_match"))

import usi_match
import yuki_pool
import yuki_same_compute

FAKE_ENGINE = os.path.join(_ROOT, "tests", "usi_match", "fake_usi_engine.py")
# 合成の設定 hash（実値ではない）。
CONFIG_HASH = "sha256:" + "1" * 64
# League 記録 CLI の実行ファイル。main が引数から設定する。
RECORDER = ""


# {
#   "責務": {"YukiLeagueE2eTest": "登録、USI 対局、League 記録、判定、2件目の登録を順に確かめる"},
#   "処理": ["合成の重みと偽エンジンを一時ディレクトリで使う"]
# }
class YukiLeagueE2eTest(unittest.TestCase):
    # {
    #   "責務": {"register": "yuki_pool の CLI で合成の重みを登録簿へ追記し、登録記録を返す"},
    #   "処理": ["重みと manifest を書く", "CLI を呼び、出力を読む"],
    #   "引数": {"root": "作業ディレクトリ", "name": "版の名前", "extra": "追加の引数"},
    #   "戻り値": {"result": "終了コードと登録記録（失敗時は None）"}
    # }
    def register(self, root: Path, name: str, extra: tuple[str, ...] = ()) -> tuple[int, dict | None]:
        weight = root / f"{name}.bin"
        weight.write_bytes(name.encode())
        manifest = root / "manifest.json"
        manifest.write_text("{}", encoding="utf-8")
        argv = [str(weight), "--manifest", str(manifest), "--registry", str(root / "pool_registry.json")]
        for option in ("--search-config-hash", "--orchestrator-config-hash", "--time-control-config-hash"):
            argv += [option, CONFIG_HASH]
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = yuki_pool.main(argv + list(extra))
        return code, json.loads(out.getvalue()) if code == 0 else None

    # {
    #   "責務": {"test_register_match_record_and_judge": "登録した版で USI 対局を行い、rating の記録と判定と次の登録を確かめる"},
    #   "処理": [
    #     "初回を登録し、2件目が判定なしで拒否されることを確かめる",
    #     "偽エンジンの対局（b が投了）を実行する",
    #     "400 局の判定を作り、採用なら 2 件目を登録する",
    #     "League へ記録し、二重の記録が拒否されることを確かめる"
    #   ]
    # }
    def test_register_match_record_and_judge(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            code, baseline = self.register(root, "v1")
            self.assertEqual(code, 0)
            self.assertIn("manifest_sha256", baseline)
            self.assertEqual(self.register(root, "v2")[0], 1)

            engine = {"command": sys.executable, "options": {"Threads": 1, "USI_Hash": 16}}
            candidate_path = self.write(root / "v2.bin", b"v2")
            candidate = yuki_pool.sha256_of_file(candidate_path)
            a_args = [FAKE_ENGINE, "--weights", str(candidate_path)]
            b_args = [FAKE_ENGINE, "--mode", "resign", "--weights", str(root / "v1.bin")]
            cfg = usi_match.validate_config(
                {
                    "engines": {
                        "a": dict(engine, name="candidate", args=a_args),
                        "b": dict(engine, name="adopted", args=b_args),
                    },
                    "match": {"games": 400, "seed": 1, "go": {"nodes": 1}, "opening_plies": 0, "jobs": 1},
                }
            )
            # 対局ランナーの出力を少ない局数で得て、判定の局数の条件は記録を複製して確かめる。
            small = json.loads(json.dumps(cfg))
            small["match"]["games"] = 2
            usi_match.run_match(small, str(root / "out"), 1)
            games_path = root / "out" / "games.jsonl"
            games = [json.loads(line) for line in games_path.read_text(encoding="utf-8").splitlines()]
            self.assertEqual({game["result"] for game in games}, {"a_win"})

            few = yuki_same_compute.judge_same_compute(small, games_path, candidate, baseline["weight_sha256"])
            self.assertFalse(few["adopted"])
            full_path = self.write(
                root / "full.jsonl",
                "".join(json.dumps(dict(games[i % 2], game=i)) + "\n" for i in range(400)).encode(),
            )
            verdict = yuki_same_compute.judge_same_compute(cfg, full_path, candidate, baseline["weight_sha256"])
            self.assertTrue(verdict["adopted"])
            # 重みの指定が無い、別の版、相対パスの設定は、判定に使えない。
            for bad_args in ([FAKE_ENGINE], b_args, [FAKE_ENGINE, "--weights", "v2.bin"], a_args + a_args[1:]):
                bad = json.loads(json.dumps(cfg))
                bad["engines"]["a"]["args"] = bad_args
                with self.assertRaises(ValueError):
                    yuki_same_compute.judge_same_compute(bad, full_path, candidate, baseline["weight_sha256"])
            verdict_path = self.write(root / "verdict.json", json.dumps(verdict).encode())
            code, adopted = self.register(root, "v2", ("--verdict", str(verdict_path)))
            self.assertEqual(code, 0)

            command = [RECORDER, "--pool", str(root / "pool_registry.json"), "--candidate", adopted["model_version"]]
            command += ["--opponent", baseline["model_version"], "--games", str(games_path)]
            command += ["--state", str(root / "league")]
            first = subprocess.run(command, capture_output=True, text=True, check=False)
            self.assertEqual(first.returncode, 0, first.stderr)
            rating = (root / "league" / "rating.txt").read_text(encoding="utf-8")
            self.assertEqual(sum(line.startswith("G\t") for line in rating.splitlines()), 2)
            again = subprocess.run(command, capture_output=True, text=True, check=False)
            self.assertEqual(again.returncode, 1)
            self.assertEqual((root / "league" / "rating.txt").read_text(encoding="utf-8"), rating)

    # {
    #   "責務": {"write": "内容を書いてパスを返す"},
    #   "処理": ["バイト列を書く"],
    #   "引数": {"path": "書き込み先", "content": "内容"},
    #   "戻り値": {"path": "書いたパス"}
    # }
    def write(self, path: Path, content: bytes) -> Path:
        path.write_bytes(content)
        return path

    # {
    #   "責務": {"test_different_compute_is_rejected": "資源や持ち時間が違う設定は同一 compute と認めないことを確かめる"},
    #   "処理": ["Threads の不一致と byoyomi 指定を拒否する"]
    # }
    def test_different_compute_is_rejected(self) -> None:
        engines = {side: {"options": {"Threads": 1}} for side in ("a", "b")}
        with self.assertRaises(ValueError):
            yuki_same_compute.check_same_compute({"engines": engines, "match": {"go": {"byoyomi_ms": 1}}})
        engines["b"]["options"] = {"Threads": 2}
        with self.assertRaises(ValueError):
            yuki_same_compute.check_same_compute({"engines": engines, "match": {"go": {"nodes": 1}}})


if __name__ == "__main__":
    RECORDER = sys.argv.pop(1)
    unittest.main()
