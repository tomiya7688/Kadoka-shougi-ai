#!/usr/bin/env python3
"""ゲーム横断AI移植ベンチマークの実験 manifest・結果 JSON・#77 review 記録を検査する CLI（標準ライブラリのみ）。

使い方:
  python3 tools/transfer_benchmark/transfer_benchmark.py validate-manifest <manifest.json>
  python3 tools/transfer_benchmark/transfer_benchmark.py validate-result <result.json> [--manifest <manifest.json>]
  python3 tools/transfer_benchmark/transfer_benchmark.py validate-review <review.json> [--manifest <manifest.json>] [--result <result.json>]
  python3 tools/transfer_benchmark/transfer_benchmark.py hash <json>
終了コード: 0=検査に通った / 1=検査に失敗した / 2=使い方の誤り（argparse）。
実験の実行は行いません。対局や学習は別の実行器が担当します（未実装。依存: #208、#209、#210）。
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import re
import sys
from pathlib import Path

FORMAT_MANIFEST = "kadoka.transfer_experiment.v1"
FORMAT_RESULT = "kadoka.transfer_result.v1"
FORMAT_REVIEW = "kadoka.transfer_review.v1"
# 対象ゲームの game_id。設計書の初期マトリクスの表記（Shougi は shogi）に合わせる。
GAMES = ("shogi", "chess", "othello", "mahjong", "tetris")
# 計算量の単位。両方の腕で同じ単位と上限を使う。
BUDGET_UNITS = ("nodes", "playouts", "milliseconds")
# 採否の区分。移植記録（METHOD_PORTING_PROVENANCE）の判断状態と同じ語にする。
DECISIONS = ("adopt", "reject", "hold")
# 評価 seed の下限。5 未満では delta の符号が seed の偶然に左右されやすいため、この値を既定にする。
MIN_SEEDS = 5
# 結果の比較範囲。ゲーム間で rating や score を直接比べないため、差分はゲームごとに閉じる。
COMPARISON_SCOPE = "per_game_delta"
# ゲーム間の直接比較に使うと誤解を招く項目。トップレベルに置くことを禁じる。
FORBIDDEN_TOP_KEYS = ("rating", "elo", "score")
# 失敗した移植も結果として残す方針の値。
FAILURE_POLICY = "keep_failed"
# review 記録の対象 Issue。採否の記録先は #77 に固定する。
REVIEW_ISSUE = "#77"
# 浮動小数の差分を比べる許容誤差。
DELTA_TOLERANCE = 1e-9
ID_RE = re.compile(r"^[a-z][a-z0-9_]*$")
EXPERIMENT_ID_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9_.-]*$")
SHA256_RE = re.compile(r"^[0-9a-f]{64}$")
COMMIT_RE = re.compile(r"^[0-9a-f]{40}$")

MANIFEST_KEYS = (
    "format",
    "experiment_id",
    "game_id",
    "technique",
    "code_revision",
    "metric",
    "compute_budget",
    "seeds",
    "positions",
    "arms",
    "learning",
    "porting_record",
    "failure_policy",
)
RESULT_KEYS = (
    "format",
    "experiment_id",
    "manifest_sha256",
    "game_id",
    "technique",
    "code_revision",
    "runs",
    "summary",
)
SUMMARY_KEYS = ("comparison_scope", "n_seeds", "n_complete", "n_failed", "mean_delta")
REVIEW_KEYS = (
    "format",
    "review_issue",
    "experiment_id",
    "manifest_sha256",
    "result_sha256",
    "technique",
    "source_game",
    "target_game",
    "applicability",
    "expected_benefit",
    "cost",
    "game_specific_constraints",
    "license",
    "decision",
    "reason",
)
REVIEW_TEXT_KEYS = (
    "applicability",
    "expected_benefit",
    "cost",
    "game_specific_constraints",
    "license",
    "reason",
)


# {
#   "責務": {"TransferBenchmarkError": "manifest・結果・review 記録の検査に失敗したことを、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"TransferBenchmarkError": "検査に失敗したとき送出される"}
# }
class TransferBenchmarkError(Exception):
    pass


# {
#   "責務": {"_reject_constant": "JSON の NaN や Infinity を、読み込み時に拒否する"},
#   "処理": ["値を受け取ったら ValueError を送出する"],
#   "引数": {"name": "読み込み中に見つかった定数名（NaN, Infinity など）"},
#   "戻り値": {},
#   "エラー": {"ValueError": "常に送出される"}
# }
def _reject_constant(name: str):
    raise ValueError(f"JSON に使えない値です: {name}")


# {
#   "責務": {"canonical_json": "オブジェクトを、キー順と区切りを固定した JSON 文字列にする"},
#   "処理": ["キーを昇順に並べる", "区切り文字を固定する", "非ASCII文字をそのまま残す"],
#   "引数": {"obj": "JSON に変換できる辞書"},
#   "戻り値": {"text": "正規化された JSON 文字列"},
#   "エラー": {}
# }
def canonical_json(obj) -> str:
    return json.dumps(obj, sort_keys=True, separators=(",", ":"), ensure_ascii=False)


# {
#   "責務": {"canonical_sha256": "同じ内容なら同じ値になる SHA-256 を求める（manifest の固定と結果・review の紐付けに使う）"},
#   "処理": ["canonical_json の結果を UTF-8 のバイト列にする", "SHA-256 の16進文字列を求める"],
#   "引数": {"obj": "JSON に変換できる辞書"},
#   "戻り値": {"digest": "64文字の16進文字列"},
#   "エラー": {}
# }
def canonical_sha256(obj) -> str:
    return hashlib.sha256(canonical_json(obj).encode("utf-8")).hexdigest()


# {
#   "責務": {"load_json": "JSON ファイルを読み、オブジェクトとして返す"},
#   "処理": ["UTF-8 として開く", "NaN と Infinity を拒否して JSON を読む", "結果がオブジェクトか検査する"],
#   "引数": {"path": "読み込む JSON ファイルのパス"},
#   "戻り値": {"data": "読み込んだ辞書"},
#   "エラー": {"TransferBenchmarkError": "読めない、JSON でない、またはオブジェクトでないとき"}
# }
def load_json(path: Path) -> dict:
    try:
        with open(path, encoding="utf-8") as f:
            data = json.load(f, parse_constant=_reject_constant)
    except OSError as error:
        raise TransferBenchmarkError(f"ファイルを読めません: {path} ({error})") from error
    except ValueError as error:
        raise TransferBenchmarkError(f"JSON として読めません: {path} ({error})") from error
    if not isinstance(data, dict):
        raise TransferBenchmarkError(f"オブジェクトではありません: {path}")
    return data


# {
#   "責務": {"_require_keys": "必須の項目が揃っているか、余分な項目がないかを検査する"},
#   "処理": ["必須の項目が無ければエラーにする", "定義にない項目があればエラーにする"],
#   "引数": {"obj": "検査する辞書", "keys": "定義された項目名の並び", "where": "エラー文に出す場所"},
#   "戻り値": {},
#   "エラー": {"TransferBenchmarkError": "項目が不足・余分のとき"}
# }
def _require_keys(obj: dict, keys: tuple, where: str) -> None:
    if not isinstance(obj, dict):
        raise TransferBenchmarkError(f"{where} がオブジェクトではありません")
    missing = [key for key in keys if key not in obj]
    if missing:
        raise TransferBenchmarkError(f"{where} に項目がありません: {', '.join(missing)}")
    extra = [key for key in obj if key not in keys]
    if extra:
        raise TransferBenchmarkError(f"{where} に定義のない項目があります: {', '.join(extra)}")


# {
#   "責務": {"_require_no_forbidden_keys": "ゲーム間の直接比較に使う項目を、トップレベルに置いていないか検査する"},
#   "処理": ["禁止された項目名が含まれていればエラーにする"],
#   "引数": {"obj": "検査するトップレベルの辞書", "where": "エラー文に出す場所"},
#   "戻り値": {},
#   "エラー": {"TransferBenchmarkError": "禁止された項目があるとき"}
# }
def _require_no_forbidden_keys(obj: dict, where: str) -> None:
    for key in FORBIDDEN_TOP_KEYS:
        if key in obj:
            raise TransferBenchmarkError(f"{where} に、ゲーム間で直接比較する項目 {key} は置けません")


# {
#   "責務": {"_require_text": "空でない文字列か検査する"},
#   "処理": ["文字列か確かめる", "前後の空白を除いて空でないか見る"],
#   "引数": {"value": "検査する値", "where": "エラー文に出す場所"},
#   "戻り値": {"text": "検査した文字列"},
#   "エラー": {"TransferBenchmarkError": "文字列でない、または空のとき"}
# }
def _require_text(value, where: str) -> str:
    if not isinstance(value, str) or not value.strip():
        raise TransferBenchmarkError(f"{where} は空でない文字列にしてください")
    return value


# {
#   "責務": {"_require_int": "下限以上の整数か検査する（bool は整数として扱わない）"},
#   "処理": ["bool を除外する", "int 型か確かめる", "下限と比べる"],
#   "引数": {"value": "検査する値", "where": "エラー文に出す場所", "minimum": "許す最小値"},
#   "戻り値": {"number": "検査した整数"},
#   "エラー": {"TransferBenchmarkError": "整数でない、または下限より小さいとき"}
# }
def _require_int(value, where: str, minimum: int = 0) -> int:
    if isinstance(value, bool) or not isinstance(value, int) or value < minimum:
        raise TransferBenchmarkError(f"{where} は {minimum} 以上の整数にしてください")
    return value


# {
#   "責務": {"_require_number": "有限の数値（整数または小数）か検査する"},
#   "処理": ["bool を除外する", "int か float か確かめる", "NaN と無限大を拒否する"],
#   "引数": {"value": "検査する値", "where": "エラー文に出す場所"},
#   "戻り値": {"number": "float にした値"},
#   "エラー": {"TransferBenchmarkError": "数値でない、または有限でないとき"}
# }
def _require_number(value, where: str) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
        raise TransferBenchmarkError(f"{where} は有限の数値にしてください")
    return float(value)


# {
#   "責務": {"_require_seeds": "seed の並びが、件数の下限を満たし、重複のない非負整数か検査する"},
#   "処理": ["件数の下限を見る", "各要素を非負整数として検査する", "重複がないか見る"],
#   "引数": {"seeds": "seed の並び", "where": "エラー文に出す場所", "minimum": "必要な最少件数"},
#   "戻り値": {"seeds": "検査した整数の並び"},
#   "エラー": {"TransferBenchmarkError": "並びでない、件数不足、非整数、重複のとき"}
# }
def _require_seeds(seeds, where: str, minimum: int) -> list:
    if not isinstance(seeds, list) or len(seeds) < minimum:
        raise TransferBenchmarkError(f"{where} は {minimum} 件以上の配列にしてください")
    checked = [_require_int(seed, f"{where}[{index}]") for index, seed in enumerate(seeds)]
    if len(set(checked)) != len(checked):
        raise TransferBenchmarkError(f"{where} に重複した seed があります")
    return checked


# {
#   "責務": {"_require_positions": "両腕で共通に使う固定局面の並びが、1件以上で重複のない文字列か検査する"},
#   "処理": ["空でない配列か見る", "各要素を空でない文字列として検査する", "重複がないか見る"],
#   "引数": {"positions": "局面の文字列表現（将棋は SFEN など、形式はゲームごと）の並び"},
#   "戻り値": {},
#   "エラー": {"TransferBenchmarkError": "配列でない、空、文字列でない、重複のとき"}
# }
def _require_positions(positions) -> None:
    if not isinstance(positions, list) or not positions:
        raise TransferBenchmarkError("positions は1件以上の配列にしてください")
    for index, position in enumerate(positions):
        _require_text(position, f"positions[{index}]")
    if len(set(positions)) != len(positions):
        raise TransferBenchmarkError("positions に重複した局面があります")


# {
#   "責務": {"_check_format": "format の値が期待する版と一致するか検査する"},
#   "処理": ["format の項目を読む", "期待する文字列と比べる"],
#   "引数": {"obj": "検査する辞書", "expected": "期待する format の値"},
#   "戻り値": {},
#   "エラー": {"TransferBenchmarkError": "一致しないとき"}
# }
def _check_format(obj: dict, expected: str) -> None:
    if obj.get("format") != expected:
        raise TransferBenchmarkError(f"format が {expected} ではありません: {obj.get('format')!r}")


# {
#   "責務": {"_check_game": "game_id が対象ゲームの一覧にあるか検査する"},
#   "処理": ["GAMES に含まれるか見る"],
#   "引数": {"value": "検査する game_id", "where": "エラー文に出す場所"},
#   "戻り値": {},
#   "エラー": {"TransferBenchmarkError": "対象外のゲームのとき"}
# }
def _check_game(value, where: str) -> None:
    if value not in GAMES:
        raise TransferBenchmarkError(f"{where} は {', '.join(GAMES)} のいずれかにしてください: {value!r}")


# {
#   "責務": {"_check_technique": "手法の ID と版を検査する"},
#   "処理": ["technique_id と technique_version の項目を確かめる", "technique_id を小文字の識別子として検査する", "technique_version を空でない文字列として検査する"],
#   "引数": {"technique": "technique_id と technique_version を持つ辞書", "where": "エラー文に出す場所"},
#   "戻り値": {},
#   "エラー": {"TransferBenchmarkError": "項目が不足、または値が不正のとき"}
# }
def _check_technique(technique, where: str) -> None:
    _require_keys(technique, ("technique_id", "technique_version"), where)
    technique_id = _require_text(technique["technique_id"], f"{where}.technique_id")
    if not ID_RE.match(technique_id):
        raise TransferBenchmarkError(f"{where}.technique_id は小文字・数字・_ の識別子にしてください: {technique_id!r}")
    _require_text(technique["technique_version"], f"{where}.technique_version")


# {
#   "責務": {"_check_experiment_id": "experiment_id が英数字で始まる識別子か検査する"},
#   "処理": ["空でない文字列か見る", "識別子の形式に合うか見る"],
#   "引数": {"value": "検査する experiment_id"},
#   "戻り値": {},
#   "エラー": {"TransferBenchmarkError": "空、または形式が合わないとき"}
# }
def _check_experiment_id(value) -> None:
    text = _require_text(value, "experiment_id")
    if not EXPERIMENT_ID_RE.match(text):
        raise TransferBenchmarkError(f"experiment_id の形式が合いません: {text!r}")


# {
#   "責務": {"_check_budget": "計算量の単位と上限を検査する"},
#   "処理": ["unit と limit の項目を確かめる", "unit が許された単位か見る", "limit を1以上の整数として見る"],
#   "引数": {"budget": "unit と limit を持つ辞書", "where": "エラー文に出す場所"},
#   "戻り値": {},
#   "エラー": {"TransferBenchmarkError": "項目が不正、単位が未許可、上限が1未満のとき"}
# }
def _check_budget(budget, where: str) -> None:
    _require_keys(budget, ("unit", "limit"), where)
    if budget["unit"] not in BUDGET_UNITS:
        raise TransferBenchmarkError(f"{where}.unit は {', '.join(BUDGET_UNITS)} のいずれかにしてください")
    _require_int(budget["limit"], f"{where}.limit", minimum=1)


# {
#   "責務": {"_check_learning": "学習の有無と、学習に関する項目の組み合わせを検査する"},
#   "処理": ["学習が必要な時は学習 seed・計算量・checkpoint ID・データ源を要求する", "学習 seed は評価 seed と重ならないことを確かめる", "学習が不要な時は学習の項目が空であることを確かめる"],
#   "引数": {"learning": "学習の項目を持つ辞書", "seeds": "評価 seed の並び"},
#   "戻り値": {},
#   "エラー": {"TransferBenchmarkError": "組み合わせが不正なとき（評価と学習の seed が重なる場合を含む）"}
# }
def _check_learning(learning, seeds: list) -> None:
    _require_keys(
        learning,
        ("training_required", "training_seeds", "training_budget", "checkpoint_id", "data_sources"),
        "learning",
    )
    required = learning["training_required"]
    if not isinstance(required, bool):
        raise TransferBenchmarkError("learning.training_required は true か false にしてください")
    if required:
        training_seeds = _require_seeds(learning["training_seeds"], "learning.training_seeds", 1)
        # 学習に使った対局を評価に使うと、学習の成果を過大に見積もるため、seed を分ける。
        if set(training_seeds) & set(seeds):
            raise TransferBenchmarkError("学習 seed と評価 seed が重なっています（評価の独立性が保てません）")
        _check_budget(learning["training_budget"], "learning.training_budget")
        _require_text(learning["checkpoint_id"], "learning.checkpoint_id")
        sources = learning["data_sources"]
        if not isinstance(sources, list) or not sources:
            raise TransferBenchmarkError("learning.data_sources は1件以上の配列にしてください")
        for index, source in enumerate(sources):
            _require_text(source, f"learning.data_sources[{index}]")
        return
    if learning["training_seeds"] != [] or learning["training_budget"] is not None:
        raise TransferBenchmarkError("学習を使わない manifest に学習の seed や計算量があります")
    if learning["checkpoint_id"] is not None or learning["data_sources"] != []:
        raise TransferBenchmarkError("学習を使わない manifest に checkpoint やデータ源があります")


# {
#   "責務": {"validate_manifest": "実験 manifest が、固定すべき項目を全部持ち、矛盾がないか検査する"},
#   "処理": ["format と禁止項目を確かめる", "項目の過不足を見る", "実験・対象・手法・版・計算量・seed・固定局面・両腕・学習・移植記録を検査する", "失敗の扱いが keep_failed であることを確かめる"],
#   "引数": {"manifest": "読み込んだ manifest の辞書"},
#   "戻り値": {},
#   "エラー": {"TransferBenchmarkError": "どれか1つでも不正なとき"}
# }
def validate_manifest(manifest: dict) -> None:
    where = "manifest"
    _check_format(manifest, FORMAT_MANIFEST)
    _require_no_forbidden_keys(manifest, where)
    _require_keys(manifest, MANIFEST_KEYS, where)
    _check_experiment_id(manifest["experiment_id"])
    _check_game(manifest["game_id"], "game_id")
    _check_technique(manifest["technique"], "technique")
    code_revision = _require_text(manifest["code_revision"], "code_revision")
    if not COMMIT_RE.match(code_revision):
        raise TransferBenchmarkError("code_revision は 40 桁の commit SHA にしてください")
    metric = manifest["metric"]
    _require_keys(metric, ("name", "higher_is_better"), "metric")
    _require_text(metric["name"], "metric.name")
    if not isinstance(metric["higher_is_better"], bool):
        raise TransferBenchmarkError("metric.higher_is_better は true か false にしてください")
    _check_budget(manifest["compute_budget"], "compute_budget")
    seeds = _require_seeds(manifest["seeds"], "seeds", MIN_SEEDS)
    _require_positions(manifest["positions"])
    arms = manifest["arms"]
    _require_keys(arms, ("baseline", "technique"), "arms")
    for arm_name in ("baseline", "technique"):
        arm = arms[arm_name]
        _require_keys(arm, ("name", "config"), f"arms.{arm_name}")
        _require_text(arm["name"], f"arms.{arm_name}.name")
        if not isinstance(arm["config"], dict):
            raise TransferBenchmarkError(f"arms.{arm_name}.config はオブジェクトにしてください")
    _check_learning(manifest["learning"], seeds)
    porting_record = manifest["porting_record"]
    if porting_record is not None:
        _require_text(porting_record, "porting_record")
    if manifest["failure_policy"] != FAILURE_POLICY:
        raise TransferBenchmarkError(f"failure_policy は {FAILURE_POLICY} にしてください（失敗した移植も保存します）")


# {
#   "責務": {"_check_arm": "1つの腕（baseline または technique）の1 seed 分の結果を検査する"},
#   "処理": ["項目の過不足を見る", "budget_used を非負整数として見る", "ok なら value を数値、error を null にする", "failed なら value を null、error を文字列にする"],
#   "引数": {"arm": "腕の結果の辞書", "where": "エラー文に出す場所"},
#   "戻り値": {},
#   "エラー": {"TransferBenchmarkError": "状態と値の組み合わせが不正なとき"}
# }
def _check_arm(arm: dict, where: str) -> None:
    _require_keys(arm, ("status", "value", "budget_used", "error"), where)
    _require_int(arm["budget_used"], f"{where}.budget_used")
    status = arm["status"]
    if status == "ok":
        _require_number(arm["value"], f"{where}.value")
        if arm["error"] is not None:
            raise TransferBenchmarkError(f"{where} は ok の時 error を null にしてください")
    elif status == "failed":
        if arm["value"] is not None:
            raise TransferBenchmarkError(f"{where} は failed の時 value を null にしてください")
        _require_text(arm["error"], f"{where}.error")
    else:
        raise TransferBenchmarkError(f"{where}.status は ok か failed にしてください: {status!r}")


# {
#   "責務": {"validate_result": "1回の実験結果が、manifest の固定条件と整合し、集計が正しいか検査する"},
#   "処理": ["format と禁止項目を確かめる", "各 seed の腕を検査する", "manifest が渡された時は、ハッシュ・識別子・seed の順・計算量の上限を照合する", "summary を runs から再計算して一致を確かめる"],
#   "引数": {"result": "読み込んだ結果の辞書", "manifest": "照合に使う manifest の辞書（省略可）"},
#   "戻り値": {},
#   "エラー": {"TransferBenchmarkError": "どれか1つでも不正・不一致のとき"}
# }
def validate_result(result: dict, manifest: dict | None = None) -> None:
    where = "result"
    _check_format(result, FORMAT_RESULT)
    _require_no_forbidden_keys(result, where)
    _require_keys(result, RESULT_KEYS, where)
    _check_experiment_id(result["experiment_id"])
    if not SHA256_RE.match(str(result["manifest_sha256"])):
        raise TransferBenchmarkError("manifest_sha256 は 64 桁の16進数にしてください")
    _check_game(result["game_id"], "game_id")
    _check_technique(result["technique"], "technique")
    if not COMMIT_RE.match(str(result["code_revision"])):
        raise TransferBenchmarkError("code_revision は 40 桁の commit SHA にしてください")
    runs = result["runs"]
    if not isinstance(runs, list) or not runs:
        raise TransferBenchmarkError("runs は1件以上の配列にしてください")
    for index, run in enumerate(runs):
        run_where = f"runs[{index}]"
        _require_keys(run, ("seed", "baseline", "technique"), run_where)
        _require_int(run["seed"], f"{run_where}.seed")
        _check_arm(run["baseline"], f"{run_where}.baseline")
        _check_arm(run["technique"], f"{run_where}.technique")
    if manifest is not None:
        _check_against_manifest(result, manifest)
    _check_summary(result["summary"], runs)


# {
#   "責務": {"_check_against_manifest": "結果が manifest から作られたものか照合する"},
#   "処理": ["manifest の正規化ハッシュを比べる", "experiment_id・対象ゲーム・手法・commit を比べる", "seed の並びが manifest と同じか比べる", "各腕の budget_used が上限以下か確かめる"],
#   "引数": {"result": "検査する結果の辞書", "manifest": "照合する manifest の辞書"},
#   "戻り値": {},
#   "エラー": {"TransferBenchmarkError": "どれか1つでも一致しないとき"}
# }
def _check_against_manifest(result: dict, manifest: dict) -> None:
    validate_manifest(manifest)
    if result["manifest_sha256"] != canonical_sha256(manifest):
        raise TransferBenchmarkError("manifest_sha256 が manifest と一致しません（別の設定の結果です）")
    if result["experiment_id"] != manifest["experiment_id"]:
        raise TransferBenchmarkError("experiment_id が manifest と一致しません")
    if result["game_id"] != manifest["game_id"]:
        raise TransferBenchmarkError("game_id が manifest と一致しません")
    if result["technique"] != manifest["technique"]:
        raise TransferBenchmarkError("technique が manifest と一致しません")
    if result["code_revision"] != manifest["code_revision"]:
        raise TransferBenchmarkError("code_revision が manifest と一致しません")
    seeds = [run["seed"] for run in result["runs"]]
    if seeds != manifest["seeds"]:
        raise TransferBenchmarkError("runs の seed の並びが manifest の seeds と一致しません（失敗した seed も残す必要があります）")
    limit = manifest["compute_budget"]["limit"]
    for run in result["runs"]:
        for arm_name in ("baseline", "technique"):
            if run[arm_name]["budget_used"] > limit:
                raise TransferBenchmarkError(
                    f"seed {run['seed']} の {arm_name} が計算量の上限 {limit} を超えています（両腕を揃える条件を破っています）"
                )


# {
#   "責務": {"_check_summary": "summary の値が runs から再計算した値と一致するか検査する"},
#   "処理": ["項目の過不足を見る", "comparison_scope が既定の値か見る", "完了・失敗の件数を runs から数えて照合する", "完了した seed の差分の平均を再計算して照合する"],
#   "引数": {"summary": "summary の辞書", "runs": "runs の配列"},
#   "戻り値": {},
#   "エラー": {"TransferBenchmarkError": "summary の値が runs と一致しないとき"}
# }
def _check_summary(summary: dict, runs: list) -> None:
    _require_keys(summary, SUMMARY_KEYS, "summary")
    if summary["comparison_scope"] != COMPARISON_SCOPE:
        raise TransferBenchmarkError(f"comparison_scope は {COMPARISON_SCOPE} にしてください")
    complete = [
        run
        for run in runs
        if run["baseline"]["status"] == "ok" and run["technique"]["status"] == "ok"
    ]
    # 完了していない seed は、どちらかの腕が失敗した seed として数える。
    failed = [
        run
        for run in runs
        if run["baseline"]["status"] != "ok" or run["technique"]["status"] != "ok"
    ]
    if summary["n_seeds"] != len(runs):
        raise TransferBenchmarkError("summary.n_seeds が runs の件数と一致しません")
    if summary["n_complete"] != len(complete) or summary["n_failed"] != len(failed):
        raise TransferBenchmarkError("summary の完了・失敗の件数が runs と一致しません")
    if not complete:
        if summary["mean_delta"] is not None:
            raise TransferBenchmarkError("完了した seed が無いのに mean_delta があります")
        return
    expected = sum(
        run["technique"]["value"] - run["baseline"]["value"] for run in complete
    ) / len(complete)
    actual = _require_number(summary["mean_delta"], "summary.mean_delta")
    if abs(actual - expected) > DELTA_TOLERANCE:
        raise TransferBenchmarkError(f"summary.mean_delta が runs から再計算した値 {expected} と一致しません")


# {
#   "責務": {"validate_review": "#77 の review 記録が、必要な項目を全部持ち、紐付け先と一致するか検査する"},
#   "処理": ["format と禁止項目、項目の過不足を見る", "review_issue が #77 か確かめる", "判断・文章項目・ハッシュを検査する", "source_game と target_game が別のゲームか確かめる", "manifest・結果が渡された時は、ハッシュと対象を照合する", "結果が渡された時は結果そのものも検査し、完了した seed が無ければ hold 以外を拒否する"],
#   "引数": {"review": "読み込んだ review 記録の辞書", "manifest": "照合に使う manifest（省略可）", "result": "照合に使う結果（省略可）"},
#   "戻り値": {},
#   "エラー": {"TransferBenchmarkError": "どれか1つでも不正・不一致のとき"}
# }
def validate_review(review: dict, manifest: dict | None = None, result: dict | None = None) -> None:
    where = "review"
    _check_format(review, FORMAT_REVIEW)
    _require_no_forbidden_keys(review, where)
    _require_keys(review, REVIEW_KEYS, where)
    if review["review_issue"] != REVIEW_ISSUE:
        raise TransferBenchmarkError(f"review_issue は {REVIEW_ISSUE} にしてください")
    _check_experiment_id(review["experiment_id"])
    for key in ("manifest_sha256", "result_sha256"):
        if not SHA256_RE.match(str(review[key])):
            raise TransferBenchmarkError(f"{key} は 64 桁の16進数にしてください")
    _check_technique(review["technique"], "technique")
    _check_game(review["source_game"], "source_game")
    _check_game(review["target_game"], "target_game")
    if review["source_game"] == review["target_game"]:
        raise TransferBenchmarkError("source_game と target_game が同じです（横展開の記録になりません）")
    for key in REVIEW_TEXT_KEYS:
        _require_text(review[key], key)
    if review["decision"] not in DECISIONS:
        raise TransferBenchmarkError(f"decision は {', '.join(DECISIONS)} のいずれかにしてください")
    if manifest is not None:
        validate_manifest(manifest)
        if review["manifest_sha256"] != canonical_sha256(manifest):
            raise TransferBenchmarkError("review の manifest_sha256 が manifest と一致しません")
        if review["experiment_id"] != manifest["experiment_id"]:
            raise TransferBenchmarkError("review の experiment_id が manifest と一致しません")
        if review["target_game"] != manifest["game_id"]:
            raise TransferBenchmarkError("review の target_game が manifest の game_id と一致しません")
        if review["technique"] != manifest["technique"]:
            raise TransferBenchmarkError("review の technique が manifest と一致しません")
    if result is not None:
        # ハッシュが一致しても壊れた結果に採否を付けないよう、結果そのものも検査する。
        validate_result(result, manifest)
        if result["summary"]["n_complete"] == 0 and review["decision"] != "hold":
            raise TransferBenchmarkError("完了した seed が無い結果の decision は hold にしてください")
        if review["result_sha256"] != canonical_sha256(result):
            raise TransferBenchmarkError("review の result_sha256 が結果と一致しません")
        if review["experiment_id"] != result["experiment_id"]:
            raise TransferBenchmarkError("review の experiment_id が結果と一致しません")


# {
#   "責務": {"build_parser": "transfer_benchmark の CLI 引数を定義する"},
#   "処理": ["検査の種類ごとに副コマンドを作る", "照合用のオプションを定義する"],
#   "引数": {},
#   "戻り値": {"parser": "argparse.ArgumentParser"},
#   "エラー": {}
# }
def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="ゲーム横断AI移植ベンチマークの manifest・結果・review を検査します。")
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("validate-manifest", help="実験 manifest を検査する").add_argument("path", type=Path)
    result_parser = commands.add_parser("validate-result", help="結果 JSON を検査する")
    result_parser.add_argument("path", type=Path)
    result_parser.add_argument("--manifest", type=Path, help="照合する manifest")
    review_parser = commands.add_parser("validate-review", help="#77 の review 記録を検査する")
    review_parser.add_argument("path", type=Path)
    review_parser.add_argument("--manifest", type=Path, help="照合する manifest")
    review_parser.add_argument("--result", type=Path, help="照合する結果 JSON")
    commands.add_parser("hash", help="JSON の正規化 SHA-256 を表示する").add_argument("path", type=Path)
    return parser


# {
#   "責務": {"main": "副コマンドに応じて検査を行い、終了コードを返す"},
#   "処理": ["引数を読む", "必要な JSON を読み込む", "検査または hash を実行する", "エラーは標準エラーに出して終了コード1を返す"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "0 は成功、1 は検査の失敗"},
#   "副作用": {"標準出力・標準エラー": "結果またはエラーを表示する"},
#   "エラー": {"TransferBenchmarkError": "内部で捕まえ、終了コード1として表示する"}
# }
def main(argv: list | None = None) -> int:
    args = build_parser().parse_args(argv)
    try:
        if args.command == "validate-manifest":
            validate_manifest(load_json(args.path))
        elif args.command == "validate-result":
            manifest = load_json(args.manifest) if args.manifest else None
            validate_result(load_json(args.path), manifest)
        elif args.command == "validate-review":
            manifest = load_json(args.manifest) if args.manifest else None
            result = load_json(args.result) if args.result else None
            validate_review(load_json(args.path), manifest, result)
        else:
            print(canonical_sha256(load_json(args.path)))
            return 0
    except TransferBenchmarkError as error:
        print(f"エラー: {error}", file=sys.stderr)
        return 1
    print(f"検査に通りました: {args.path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
