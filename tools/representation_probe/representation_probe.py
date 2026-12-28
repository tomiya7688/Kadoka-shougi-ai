#!/usr/bin/env python3
"""表現診断（linear probe）v1（標準ライブラリのみ）。

モデルから書き出した内部表現と概念ラベル（mobility、risk、king_safety、holes など）を読み、
線形回帰で概念を復元できるかを測る。結果は診断情報であり、モデルや着手の正しさの判定には使わない。
仕様は doc/ai/REPRESENTATION_PROBE_V1.md を参照。

使い方:
  python3 representation_probe.py run --input dump.jsonl --output report.json [--ridge 1.0] [--seed 0]
  python3 representation_probe.py compare --base old.json --target new.json --output diff.json
"""

# {
#   "責務": "内部表現の線形probe、collapse指標、世代比較を提供する（モジュール全体）",
#   "処理": ["JSON Lines を検査して読む", "ridge回帰で概念を復元する", "対照実験と退化指標を計算する", "2世代の報告を比較する"],
#   "引数": "なし（公開関数と CLI に引数を渡す）",
#   "戻り値": "なし（モジュールまたは CLI として使う）",
#   "エラー": "不正な入力は ValueError",
#   "補足": ["標準ライブラリのみを使う", "実モデルからの表現の書き出しは含まない"]
# }
from __future__ import annotations

import argparse
import hashlib
import json
import math
import random
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Any

DUMP_SCHEMA = "kadoka.representation_dump.v1"
REPORT_SCHEMA = "kadoka.representation_probe_report.v1"
REPRESENTATION_KINDS = ("raw", "integrated")
SPLITS = ("train", "test")
DEFAULT_RIDGE = 1.0
DEFAULT_REGRESSION_THRESHOLD = 0.05  # 仮の値。実モデルの世代比較で較正する（#289）


# {
#   "責務": {"ProbeSample": "1局面分の内部表現と概念ラベルを保持する"},
#   "処理": ["読み込み時に検査した値をそのまま持つ"],
#   "フィールド": {"position_id": "局面の識別子", "split": "train または test", "representation": "内部表現の数値列", "concepts": "概念名から正解値への対応"}
# }
@dataclass(frozen=True)
class ProbeSample:
    position_id: str
    split: str
    representation: tuple[float, ...]
    concepts: dict[str, float]


# {
#   "責務": {"RepresentationDump": "1モデル1層分の表現の書き出し結果を保持する"},
#   "処理": ["由来の情報と局面ごとのサンプルをまとめる"],
#   "フィールド": {"model_id": "モデルの識別子", "generation": "世代の識別子", "kind": "raw または integrated", "layer": "表現を取り出した層の名前", "samples": "サンプルの列"}
# }
@dataclass(frozen=True)
class RepresentationDump:
    model_id: str
    generation: str
    kind: str
    layer: str
    samples: tuple[ProbeSample, ...]


# {
#   "責務": {"_number": "JSONの値が有限の数値であることを確かめて float にする"},
#   "引数": {"value": "検査する値", "where": "エラー表示用の場所"},
#   "戻り値": "float",
#   "エラー": "数値でない、真偽値、非有限値は ValueError"
# }
def _number(value: Any, where: str) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
        raise ValueError(f"{where}: 有限の数値が必要です")
    return float(value)


# {
#   "責務": {"_text": "JSONの値が空でない文字列であることを確かめる"},
#   "引数": {"value": "検査する値", "where": "エラー表示用の場所"},
#   "戻り値": "文字列",
#   "エラー": "文字列でない、または空なら ValueError"
# }
def _text(value: Any, where: str) -> str:
    if not isinstance(value, str) or not value:
        raise ValueError(f"{where}: 空でない文字列が必要です")
    return value


# {
#   "責務": {"parse_dump": "JSON Lines の行（1行目がheader、以降がsample）を検査して読む"},
#   "処理": ["schemaと種別を確かめる", "次元と概念名が全件で同じか確かめる", "局面識別子の重複（train/testの混入を含む）を拒否する"],
#   "引数": {"lines": "文字列の列（空行は無視する）"},
#   "戻り値": "RepresentationDump",
#   "エラー": "形式不正、train/testが各2件未満、重複、次元や概念の不一致は ValueError"
# }
def parse_dump(lines: list[str]) -> RepresentationDump:
    rows = [json.loads(line) for line in lines if line.strip()]
    if not rows or not all(isinstance(row, dict) for row in rows):
        raise ValueError("headerとsampleはJSONオブジェクトで指定してください")
    header = rows[0]
    if header.get("schema") != DUMP_SCHEMA:
        raise ValueError(f"header: schema は {DUMP_SCHEMA} です")
    kind = header.get("representation_kind")
    if kind not in REPRESENTATION_KINDS:
        raise ValueError("header: representation_kind は raw か integrated です")

    samples: list[ProbeSample] = []
    seen: set[str] = set()
    for index, row in enumerate(rows[1:], start=1):
        where = f"sample {index}"
        position_id = _text(row.get("position_id"), where)
        if position_id in seen:
            raise ValueError(f"{where}: position_id が重複しています")
        seen.add(position_id)
        if row.get("split") not in SPLITS:
            raise ValueError(f"{where}: split は train か test です")
        vector = row.get("representation")
        concepts = row.get("concepts")
        if not isinstance(vector, list) or not vector:
            raise ValueError(f"{where}: representation は空でない配列です")
        if not isinstance(concepts, dict) or not concepts:
            raise ValueError(f"{where}: concepts は空でないオブジェクトです")
        sample = ProbeSample(
            position_id,
            row["split"],
            tuple(_number(value, where) for value in vector),
            {name: _number(value, where) for name, value in concepts.items()},
        )
        if samples and len(sample.representation) != len(samples[0].representation):
            raise ValueError(f"{where}: representation の次元が一致しません")
        if samples and sample.concepts.keys() != samples[0].concepts.keys():
            raise ValueError(f"{where}: concepts の項目が一致しません")
        samples.append(sample)

    for split in SPLITS:
        if sum(sample.split == split for sample in samples) < 2:
            raise ValueError(f"{split} のsampleは2件以上必要です")
    return RepresentationDump(
        _text(header.get("model_id"), "header"),
        _text(header.get("generation"), "header"),
        kind,
        _text(header.get("layer"), "header"),
        tuple(samples),
    )


# {
#   "責務": {"_cholesky": "正定値対称行列を下三角行列へ分解する"},
#   "引数": {"matrix": "正定値対称行列"},
#   "戻り値": "下三角行列",
#   "エラー": "正定値でない場合は ValueError"
# }
def _cholesky(matrix: list[list[float]]) -> list[list[float]]:
    size = len(matrix)
    lower = [[0.0] * size for _ in range(size)]
    for i in range(size):
        for j in range(i + 1):
            rest = matrix[i][j] - sum(lower[i][k] * lower[j][k] for k in range(j))
            if i != j:
                lower[i][j] = rest / lower[j][j]
            elif rest > 0.0:
                lower[i][i] = math.sqrt(rest)
            else:
                raise ValueError("行列が正定値ではありません。ridge を大きくしてください")
    return lower


# {
#   "責務": {"_solve": "分解済みの下三角行列で連立方程式を解く"},
#   "引数": {"lower": "_cholesky の結果", "rhs": "右辺"},
#   "戻り値": "解の配列"
# }
def _solve(lower: list[list[float]], rhs: list[float]) -> list[float]:
    size = len(rhs)
    forward = [0.0] * size
    for i in range(size):
        forward[i] = (rhs[i] - sum(lower[i][k] * forward[k] for k in range(i))) / lower[i][i]
    result = [0.0] * size
    for i in reversed(range(size)):
        result[i] = (forward[i] - sum(lower[k][i] * result[k] for k in range(i + 1, size))) / lower[i][i]
    return result


# {
#   "責務": {"_fit_score": "trainのラベルでridge回帰を解き、testの二乗誤差とR2を返す"},
#   "処理": ["ラベルをtrain平均で中心化する", "重みを解く", "train平均を常に返す予測と比べる"],
#   "引数": {"lower": "分解済みの正規方程式の行列", "train_x": "標準化済みtrain特徴", "train_y": "学習に使うラベル", "test_x": "標準化済みtest特徴", "test_y": "testの正解", "base_mean": "比較基準の予測値（本来のtrain平均）"},
#   "戻り値": "(mse, r2)。基準の誤差が0なら r2 は None"
# }
def _fit_score(
    lower: list[list[float]],
    train_x: list[list[float]],
    train_y: list[float],
    test_x: list[list[float]],
    test_y: list[float],
    base_mean: float,
) -> tuple[float, float | None]:
    mean = math.fsum(train_y) / len(train_y)
    centered = [value - mean for value in train_y]
    rhs = [math.fsum(row[j] * y for row, y in zip(train_x, centered)) for j in range(len(lower))]
    weights = _solve(lower, rhs)
    error = math.fsum((mean + math.fsum(w * v for w, v in zip(weights, row)) - y) ** 2 for row, y in zip(test_x, test_y))
    base = math.fsum((base_mean - y) ** 2 for y in test_y)
    return error / len(test_y), None if base == 0.0 else 1.0 - error / base


# {
#   "責務": {"collapse_metrics": "表現が少数の方向へ潰れていないかを示す指標を計算する"},
#   "処理": ["次元ごとの分散を求める", "共分散の参加率 trace(C)^2 / ||C||_F^2 を有効次元として求める"],
#   "引数": {"vectors": "同じ次元の表現の列"},
#   "戻り値": "dimension、dead_dimensions（全件で同じ値の次元数）、effective_rank（全分散0なら0.0）"
# }
def collapse_metrics(vectors: list[tuple[float, ...]]) -> dict[str, Any]:
    columns = list(zip(*vectors))
    dead = sum(min(column) == max(column) for column in columns)
    centered = []
    for column in columns:
        mean = math.fsum(column) / len(column)
        centered.append([0.0] * len(column) if min(column) == max(column) else [v - mean for v in column])
    count = len(vectors)
    trace = 0.0
    frobenius = 0.0
    for i, left in enumerate(centered):
        for j in range(i + 1):
            cov = math.fsum(a * b for a, b in zip(left, centered[j])) / count
            frobenius += cov * cov * (1 if i == j else 2)
            if i == j:
                trace += cov
    return {
        "dimension": len(columns),
        "dead_dimensions": dead,
        "effective_rank": 0.0 if frobenius == 0.0 else trace * trace / frobenius,
    }


# {
#   "責務": {"run_probe": "表現から各概念を線形に復元できるかを測って報告を作る"},
#   "処理": ["trainの平均と標準偏差で特徴を標準化する", "概念ごとにridge回帰を解きtestで採点する", "trainラベルを並べ替えた対照実験を行う", "退化指標を付ける"],
#   "引数": {"dump": "parse_dump の結果", "ridge": "L2正則化の強さ（正の有限値）", "seed": "対照実験の並べ替えの種"},
#   "戻り値": "報告の辞書。use は常に diagnostic_only",
#   "エラー": "ridge が正の有限値でなければ ValueError"
# }
def run_probe(dump: RepresentationDump, ridge: float = DEFAULT_RIDGE, seed: int = 0) -> dict[str, Any]:
    if not math.isfinite(ridge) or ridge <= 0.0:
        raise ValueError("ridge は正の有限値です")
    ordered = sorted(dump.samples, key=lambda sample: sample.position_id)
    train = [sample for sample in ordered if sample.split == "train"]
    test = [sample for sample in ordered if sample.split == "test"]

    # testの統計を使うと情報が漏れるため、標準化はtrainだけで決める。
    scales: list[tuple[float, float]] = []
    for column in zip(*(sample.representation for sample in train)):
        mean = math.fsum(column) / len(column)
        std = 0.0 if min(column) == max(column) else math.sqrt(math.fsum((v - mean) ** 2 for v in column) / len(column))
        scales.append((mean, std))

    train_x, test_x = (
        [[(v - m) / s if s > 0.0 else 0.0 for v, (m, s) in zip(sample.representation, scales)] for sample in part]
        for part in (train, test)
    )
    size = len(scales)
    gram = [[math.fsum(row[i] * row[j] for row in train_x) for j in range(i + 1)] for i in range(size)]
    matrix = [[gram[max(i, j)][min(i, j)] + (ridge if i == j else 0.0) for j in range(size)] for i in range(size)]
    lower = _cholesky(matrix)

    concepts: dict[str, Any] = {}
    for name in sorted(train[0].concepts):
        train_y = [sample.concepts[name] for sample in train]
        test_y = [sample.concepts[name] for sample in test]
        base_mean = math.fsum(train_y) / len(train_y)
        shuffled = list(train_y)
        random.Random(f"{seed}:{name}").shuffle(shuffled)
        mse, r2 = _fit_score(lower, train_x, train_y, test_x, test_y, base_mean)
        _, control = _fit_score(lower, train_x, shuffled, test_x, test_y, base_mean)
        concepts[name] = {
            "test_mse": mse,
            "r2": r2,
            "control_r2": control,
            "selectivity": None if r2 is None or control is None else r2 - control,
        }

    labels = [[sample.position_id, sample.split, sorted(sample.concepts.items())] for sample in ordered]
    return {
        "schema": REPORT_SCHEMA,
        "use": "diagnostic_only",
        "model_id": dump.model_id,
        "generation": dump.generation,
        "representation_kind": dump.kind,
        "layer": dump.layer,
        "ridge": ridge,
        "seed": seed,
        "train_count": len(train),
        "test_count": len(test),
        "evaluation_set_sha256": hashlib.sha256(json.dumps(labels).encode("utf-8")).hexdigest(),
        "collapse": collapse_metrics([sample.representation for sample in ordered]),
        "concepts": concepts,
    }


# {
#   "責務": {"compare_reports": "同じ評価集合で測った2世代の報告の差を作る"},
#   "処理": ["条件の一致を確かめる", "概念ごとのR2差と退化指標の差を求める", "閾値を超えて下がった概念を negative transfer の候補に挙げる"],
#   "引数": {"base": "基準世代の報告", "target": "比較する世代の報告", "threshold": "候補にするR2の低下量（0以上）"},
#   "戻り値": "差分の辞書。候補は調査対象であり、原因の証明や採否の判定ではない",
#   "エラー": "schema、評価集合、表現種別、層、ridge、seed の不一致や閾値の不正は ValueError"
# }
def compare_reports(
    base: dict[str, Any], target: dict[str, Any], threshold: float = DEFAULT_REGRESSION_THRESHOLD
) -> dict[str, Any]:
    if not math.isfinite(threshold) or threshold < 0.0:
        raise ValueError("threshold は0以上の有限値です")
    if base.get("schema") != REPORT_SCHEMA or target.get("schema") != REPORT_SCHEMA:
        raise ValueError(f"比較できるのは {REPORT_SCHEMA} の報告です")
    for key in ("evaluation_set_sha256", "representation_kind", "layer", "ridge", "seed"):
        if base[key] != target[key]:
            raise ValueError(f"{key} が一致しないため比較できません")

    deltas: dict[str, float | None] = {}
    for name, before in base["concepts"].items():
        after = target["concepts"][name]
        missing = before["r2"] is None or after["r2"] is None
        deltas[name] = None if missing else after["r2"] - before["r2"]
    return {
        "use": "diagnostic_only",
        "base_generation": base["generation"],
        "target_generation": target["generation"],
        "r2_delta": deltas,
        "negative_transfer_candidates": sorted(
            name for name, delta in deltas.items() if delta is not None and delta < -threshold
        ),
        "regression_threshold": threshold,
        "effective_rank_delta": target["collapse"]["effective_rank"] - base["collapse"]["effective_rank"],
        "dead_dimensions_delta": target["collapse"]["dead_dimensions"] - base["collapse"]["dead_dimensions"],
    }


# {
#   "責務": {"main": "CLI引数を読み、probeの実行または世代比較の結果をJSONで書き出す"},
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": "成功は0、入力の読み取りや検査の失敗は1（引数誤りは argparse が2で終了する）",
#   "副作用": "--output のファイルを書く"
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="内部表現の linear probe 診断")
    commands = parser.add_subparsers(dest="command", required=True)
    run = commands.add_parser("run")
    run.add_argument("--input", required=True, type=Path)
    run.add_argument("--ridge", type=float, default=DEFAULT_RIDGE)
    run.add_argument("--seed", type=int, default=0)
    compare = commands.add_parser("compare")
    compare.add_argument("--base", required=True, type=Path)
    compare.add_argument("--target", required=True, type=Path)
    compare.add_argument("--threshold", type=float, default=DEFAULT_REGRESSION_THRESHOLD)
    for command in (run, compare):
        command.add_argument("--output", required=True, type=Path)
    args = parser.parse_args(argv)

    try:
        if args.command == "run":
            dump = parse_dump(args.input.read_text(encoding="utf-8").splitlines())
            result = run_probe(dump, args.ridge, args.seed)
        else:
            base, target = (json.loads(path.read_text(encoding="utf-8")) for path in (args.base, args.target))
            result = compare_reports(base, target, args.threshold)
        text = json.dumps(result, ensure_ascii=False, indent=2, allow_nan=False)
        args.output.write_text(text + "\n", encoding="utf-8")
    except (OSError, ValueError, KeyError, TypeError) as error:
        print(f"失敗しました: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
