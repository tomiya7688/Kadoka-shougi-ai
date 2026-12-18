#!/usr/bin/env python3
"""真昼のほうき星（#308）の分布 Value を、局の記録から学習・校正・比較する CLI。

入力は usi_match の games.jsonl（複数可）。局単位で train・valid・test に分け、
valid で学習率と重み減衰を選び、valid で校正（Platt）し、test で結果を測る。
標準ライブラリと numpy だけを使う。結果は JSON の報告とチェックポイントとして保存する。
"""

from __future__ import annotations

import argparse
import hashlib
import itertools
import json
import math
import sys
import time
from pathlib import Path
from typing import Any, Optional

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import calibration as cal  # noqa: E402
import game_replay as gr  # noqa: E402
import learner as ln  # noqa: E402
from benchmark import BENCH_LEVELS  # noqa: E402

# valid で選ぶ学習率・重み減衰の候補（#308 に値が無いため、精度が高くなる方を valid で選ぶ）
LR_GRID = (0.01, 0.02, 0.05, 0.1, 0.2)
L2_GRID = (1e-5, 1e-4, 1e-3, 1e-2)
# Platt 校正の探索範囲（傾きと切片）。valid の対数損失が最小の組を使う
PLATT_SLOPES = (0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 2.5, 3.0, 4.0, 5.0)
PLATT_BIASES = tuple(round(-1.0 + 0.1 * i, 2) for i in range(21))
# 遅延測定で単一局面を呼ぶ回数
LATENCY_CALLS = 2000
# 既定の出力先（リポジトリ内）
DEFAULT_CHECKPOINT_DIR = HERE / "checkpoints"
DEFAULT_REPORT_PATH = HERE / "reports" / "value_v1_report.json"
DEFAULT_MANIFEST_PATH = HERE / "manifest.json"


class TrainError(ValueError):
    """入力が学習できない形の時に送出される例外。"""


# {
#   "責務": {"combined_digest": "複数の入力ファイルを順に連結した内容の SHA-256 を返す（版の追跡用）"},
#   "処理": ["ファイルを指定順に読んで SHA-256 に流し込む"],
#   "引数": {"paths": "入力ファイルのパス列"},
#   "戻り値": {"digest": "SHA-256 の 16 進文字列"}
# }
def combined_digest(paths: list[Path]) -> str:
    digest = hashlib.sha256()
    for path in paths:
        digest.update(Path(path).read_bytes())
    return digest.hexdigest()


# {
#   "責務": {"categorical_quantiles": "カテゴリ分布の確率から、指定水準の分位点（逆分布関数）を求める"},
#   "処理": ["支持点の累積和を求める", "各水準について、累積和が水準以上になる最初の支持点を選ぶ"],
#   "引数": {"probs": "局面 × 支持点の確率行列", "levels": "分位の水準の列"},
#   "戻り値": {"quantiles": "局面 × 水準の分位点行列"}
# }
def categorical_quantiles(probs: np.ndarray, levels: tuple[float, ...]) -> np.ndarray:
    cdf = np.cumsum(probs, axis=1)
    out = np.zeros((probs.shape[0], len(levels)))
    for j, level in enumerate(levels):
        idx = np.argmax(cdf >= level - 1e-12, axis=1)
        out[:, j] = ln.SUPPORT[idx]
    return out


# {
#   "責務": {"mean_pinball": "分位点の予測と実際の値から、水準ごとの pinball 損失の平均を返す"},
#   "処理": ["水準の予測値を、分位点の並びから線形補間で求める", "各水準の pinball 損失を平均する"],
#   "引数": {"quantile_levels": "予測の水準の列（昇順）", "predicted": "局面 × 水準の予測値", "actual": "実際の値", "levels": "評価する水準の列"},
#   "戻り値": {"loss": "水準の pinball 損失の平均"}
# }
def mean_pinball(quantile_levels: np.ndarray, predicted: np.ndarray, actual: np.ndarray, levels: tuple[float, ...]) -> float:
    losses = []
    for level in levels:
        pred_at = np.array([np.interp(level, quantile_levels, row) for row in predicted])
        diff = actual - pred_at
        losses.append(np.mean(np.maximum(level * diff, (level - 1.0) * diff)))
    return float(np.mean(losses))


# {
#   "責務": {"soft_cross_entropy": "カテゴリ分布の確率と、結果（-1・0・1 を 0・0.5・1 へ写した値）から交差エントロピーを返す"},
#   "処理": ["目標値を支持点へ配分した確率と予測確率の交差エントロピーを平均する"],
#   "引数": {"probs": "局面 × 支持点の確率行列", "targets": "目標値の列（-1 から 1）"},
#   "戻り値": {"loss": "平均交差エントロピー"}
# }
def soft_cross_entropy(probs: np.ndarray, targets: np.ndarray) -> float:
    two_hot = ln._two_hot(targets)
    return float(-np.mean(np.sum(two_hot * np.log(probs + ln.EPS), axis=1)))


# {
#   "責務": {"fit_platt": "valid の期待勝率を、傾きと切片のロジスティック変換で校正する値を探す"},
#   "処理": ["期待勝率を logit にする", "傾き・切片の候補を総当たりし、valid の対数損失が最小の組を選ぶ"],
#   "引数": {"win": "期待勝率の列（0 から 1）", "outcomes": "結果の列（0・0.5・1）"},
#   "戻り値": {"slope": "選ばれた傾き", "bias": "選ばれた切片", "loss": "その対数損失"}
# }
def fit_platt(win: np.ndarray, outcomes: np.ndarray) -> dict[str, float]:
    logit = np.log(np.clip(win, 1e-6, 1 - 1e-6) / (1 - np.clip(win, 1e-6, 1 - 1e-6)))
    best: dict[str, float] | None = None
    for slope, bias in itertools.product(PLATT_SLOPES, PLATT_BIASES):
        calibrated = _sigmoid(slope * logit + bias)
        loss = cal.log_loss(calibrated.tolist(), outcomes.tolist())
        if best is None or loss < best["loss"]:
            best = {"slope": slope, "bias": bias, "loss": loss}
    assert best is not None
    return best


# {
#   "責務": {"_sigmoid": "実数をロジスティック関数で 0 から 1 へ写す"},
#   "処理": ["1 / (1 + exp(-x)) を数値的に安定に計算する"],
#   "引数": {"x": "実数の配列"},
#   "戻り値": {"y": "0 から 1 の配列"}
# }
def _sigmoid(x: np.ndarray) -> np.ndarray:
    return 1.0 / (1.0 + np.exp(-x))


# {
#   "責務": {"apply_platt": "期待勝率に校正の傾きと切片を当てる"},
#   "処理": ["logit にして傾きと切片を当て、シグモイドで戻す"],
#   "引数": {"win": "期待勝率の列", "fit": "fit_platt の結果"},
#   "戻り値": {"calibrated": "校正後の期待勝率の列"}
# }
def apply_platt(win: np.ndarray, fit: dict[str, float]) -> np.ndarray:
    clipped = np.clip(win, 1e-6, 1 - 1e-6)
    logit = np.log(clipped / (1 - clipped))
    return _sigmoid(fit["slope"] * logit + fit["bias"])


# {
#   "責務": {"win_metrics": "期待勝率と結果から、Brier・対数損失・ECE を求める"},
#   "処理": ["結果を 0・0.5・1 の値にそろえる", "cal モジュールの指標を求める"],
#   "引数": {"win": "期待勝率の列", "outcomes": "結果の列（0・0.5・1）"},
#   "戻り値": {"metrics": "brier、log_loss、ece を含む辞書"}
# }
def win_metrics(win: np.ndarray, outcomes: np.ndarray) -> dict[str, float]:
    probs = win.tolist()
    return {
        "brier": cal.brier_score(probs, outcomes.tolist()),
        "log_loss": cal.log_loss(probs, outcomes.tolist()),
        "ece": cal.expected_calibration_error(probs, outcomes.tolist()),
    }


# {
#   "責務": {"select_hyperparameters": "valid の交差エントロピーが最小になる学習率と重み減衰を選ぶ"},
#   "処理": ["LR_GRID と L2_GRID の組を順に学習する", "valid の交差エントロピーを測る", "最小の組を選ぶ（同点は先に並ぶ組）"],
#   "引数": {"train": "学習の (特徴量, 目標値)", "valid": "検証の (特徴量, 目標値)", "feature_dim": "特徴量の次元", "epochs": "更新回数"},
#   "戻り値": {"best": "選ばれた学習率・重み減衰と valid の交差エントロピー", "trials": "全組の結果の列"}
# }
def select_hyperparameters(train: tuple[np.ndarray, np.ndarray], valid: tuple[np.ndarray, np.ndarray], feature_dim: int, epochs: int) -> dict[str, Any]:
    trials = []
    for lr, l2 in itertools.product(LR_GRID, L2_GRID):
        model = ln.DistValueModel(feature_dim)
        model.fit(train[0], train[1], epochs=epochs, learning_rate=lr, l2=l2)
        valid_ce = soft_cross_entropy(model.predict_probs(valid[0]), valid[1])
        trials.append({"learning_rate": lr, "l2": l2, "valid_cross_entropy": valid_ce})
    best = min(trials, key=lambda t: t["valid_cross_entropy"])
    return {"best": best, "trials": trials}


# {
#   "責務": {"run_pipeline": "局の記録から学習・選択・校正・比較を行い、結果の辞書を返す"},
#   "処理": ["局の記録を読んで局単位で分割する（holdout 指定時は、その局だけを test にする）", "valid でハイパーパラメータを選ぶ", "選んだ設定で train 全体を学習する", "valid で Platt 校正を選ぶ", "test で校正前後・表現の比較・遅延・局面の分類を測る"],
#   "引数": {"paths": "games.jsonl のパス列", "seed": "分割と初期化の乱数種", "epochs": "更新回数", "holdout": "未知の対局相手として評価に使う games.jsonl（省略可）"},
#   "戻り値": {"report": "報告の辞書", "model": "学習済みモデル", "platt": "校正の係数"},
#   "エラー": {"TrainError": "局が無い、または分割できない時に送出される"}
# }
def run_pipeline(paths: list[Path], seed: int, epochs: int, holdout: Optional[Path] = None) -> dict[str, Any]:
    started = time.time()
    records: list[dict[str, Any]] = []
    for path in paths:
        records.extend(gr.load_games(path))
    if len(records) < 10:
        raise TrainError("局の数が少なすぎます（10 局以上が必要です）")
    if holdout is None:
        splits = gr.build_dataset(records, seed=seed)
    else:
        # 対局相手（ファイル）を未知にする評価。holdout の局は test にだけ使い、残りを train・valid に分ける
        held = gr.load_games(holdout)
        rest = []
        for path in paths:
            if Path(path).resolve() != Path(holdout).resolve():
                rest.extend(gr.load_games(path))
        if not held or not rest:
            raise TrainError("holdout の局と残りの局の両方が必要です")
        rest_games = gr.featurize(rest)
        groups = gr.split_indices(len(rest_games), seed, (0.85, 0.15))
        splits = {
            "train": gr.stack(rest_games, groups["train"]),
            "valid": gr.stack(rest_games, groups["valid"]),
            "test": gr.build_dataset(held, seed=seed)["train"],
        }
    x_tr, y_tr, _ = splits["train"]
    x_va, y_va, _ = splits["valid"]
    x_te, y_te, _ = splits["test"]
    if x_tr.shape[0] == 0 or x_va.shape[0] == 0 or x_te.shape[0] == 0:
        raise TrainError("train・valid・test のどれかが空です")
    feature_dim = x_tr.shape[1]
    selection = select_hyperparameters((x_tr, y_tr), (x_va, y_va), feature_dim, epochs)
    best = selection["best"]
    model = ln.DistValueModel(feature_dim, seed=seed)
    history = model.fit(x_tr, y_tr, epochs=epochs, learning_rate=best["learning_rate"], l2=best["l2"])
    digest = combined_digest(paths)
    model.data_sha256 = digest
    # 校正は valid だけで決める（test には触れない）
    va_win = ln.DistValueModel.win_probability(model.predict_probs(x_va))
    va_outcomes = (y_va + 1.0) / 2.0
    platt = fit_platt(va_win, va_outcomes)
    # test で評価する（生の確率と校正後）
    te_probs = model.predict_probs(x_te)
    te_win = ln.DistValueModel.win_probability(te_probs)
    te_outcomes = (y_te + 1.0) / 2.0
    raw_metrics = win_metrics(te_win, te_outcomes)
    cal_metrics = win_metrics(apply_platt(te_win, platt), te_outcomes)
    # 分位点の被覆率（予測の分位点と実際の結果）
    te_quant = model.predict_quantiles(x_te)
    coverage = cal.quantile_coverage(ln.QUANTILE_LEVELS.tolist(), te_quant.tolist(), y_te.tolist())
    # 表現の比較（同じ学習データ・同じ test）
    buckets = risk_buckets(apply_platt(te_win, platt), te_probs, y_te)
    cat_q = categorical_quantiles(te_probs, BENCH_LEVELS)
    cat_mean = te_probs @ ln.SUPPORT
    quant_mean = te_quant.mean(axis=1)
    scalar_mean = _scalar_baseline(x_tr, y_tr, x_te)
    representations = {
        "categorical": {
            "pinball_mean": _pinball_from_quantiles(cat_q, y_te, BENCH_LEVELS),
            "mae_mean": float(np.mean(np.abs(cat_mean - y_te))),
            "cross_entropy": soft_cross_entropy(te_probs, y_te),
            "parameters": int(model.w_cat.size + model.b_cat.size),
        },
        "quantile": {
            "pinball_mean": mean_pinball(ln.QUANTILE_LEVELS, te_quant, y_te, BENCH_LEVELS),
            "mae_mean": float(np.mean(np.abs(quant_mean - y_te))),
            "parameters": int(model.w_q.size + model.b_q.size),
        },
        "scalar_baseline": {
            "mae_mean": float(np.mean(np.abs(scalar_mean - y_te))),
        },
    }
    latency = _latency(model, x_te)
    report = {
        "issue": 308,
        "data": {
            "files": [str(p.name) for p in paths],
            "sha256": digest,
            "games": len(records),
            "positions": {"train": int(x_tr.shape[0]), "valid": int(x_va.shape[0]), "test": int(x_te.shape[0])},
            "split_seed": seed,
            "holdout_file": None if holdout is None else holdout.name,
        },
        "training": {
            "epochs": epochs,
            "seed": seed,
            "selected": best,
            "trials": selection["trials"],
            "final_train_loss": history[-1],
            "first_train_loss": history[0],
        },
        "calibration": {"method": cal.CALIBRATION_VERSION, "platt": platt},
        "test": {
            "raw": raw_metrics,
            "calibrated": cal_metrics,
            "quantile_coverage": {str(k): v for k, v in coverage.items()},
        },
        "representations": representations,
        "risk_buckets": buckets,
        "latency": latency,
        "elapsed_s": round(time.time() - started, 2),
    }
    return {"report": report, "model": model, "platt": platt}


# {
#   "責務": {"risk_buckets": "校正後の期待勝率で局面を優勢・互角・劣勢に分け、下振れの予測と実測を比べる"},
#   "処理": ["期待勝率が 0.6 以上を優勢、0.4 未満を劣勢、その間を互角とする", "各区分で、予測の下振れ確率（値が -0.5 未満）の平均と、実際に負けた局面の割合を求める", "実測の勝率は勝ち 1、引き分け 0.5 として平均する（予測の期待勝率と同じ定義）"],
#   "引数": {"win": "校正後の期待勝率の列", "probs": "カテゴリ分布の確率行列", "targets": "結果（-1 から 1）の列"},
#   "戻り値": {"buckets": "区分名から指標の辞書への辞書"}
# }
def risk_buckets(win: np.ndarray, probs: np.ndarray, targets: np.ndarray) -> dict[str, dict[str, float]]:
    tail_mask = ln.SUPPORT < -0.5
    tail = probs[:, tail_mask].sum(axis=1)
    observed_loss = (targets < -0.5).astype(float)
    # 引き分けは勝率の計算で 0.5 勝として数える（予測の期待勝率と同じ定義にそろえる）
    observed_win = (targets > 0.5).astype(float) + 0.5 * (targets == 0.0).astype(float)
    labels = np.where(win >= 0.6, "優勢", np.where(win < 0.4, "劣勢", "互角"))
    out: dict[str, dict[str, float]] = {}
    for name in ("優勢", "互角", "劣勢"):
        mask = labels == name
        count = int(mask.sum())
        if count == 0:
            out[name] = {"count": 0}
            continue
        out[name] = {
            "count": count,
            "predicted_win": float(win[mask].mean()),
            "observed_win": float(observed_win[mask].mean()),
            "predicted_tail_risk": float(tail[mask].mean()),
            "observed_loss": float(observed_loss[mask].mean()),
        }
    return out


# {
#   "責務": {"_pinball_from_quantiles": "カテゴリ分布から求めた分位点で、水準ごとの pinball 損失の平均を返す"},
#   "処理": ["各水準の分位点と実際の値の pinball 損失を平均する"],
#   "引数": {"quantiles": "局面 × 水準の分位点行列（BENCH_LEVELS の順）", "actual": "実際の値", "levels": "水準の列"},
#   "戻り値": {"loss": "pinball 損失の平均"}
# }
def _pinball_from_quantiles(quantiles: np.ndarray, actual: np.ndarray, levels: tuple[float, ...]) -> float:
    losses = []
    for j, level in enumerate(levels):
        diff = actual - quantiles[:, j]
        losses.append(np.mean(np.maximum(level * diff, (level - 1.0) * diff)))
    return float(np.mean(losses))


# {
#   "責務": {"_scalar_baseline": "従来の scalar value 相当として、最小二乗で値を 1 つだけ予測する"},
#   "処理": ["学習データで最小二乗の係数を求める", "test の値を予測する"],
#   "引数": {"x_train": "学習の特徴量", "y_train": "学習の目標値", "x_test": "評価の特徴量"},
#   "戻り値": {"pred": "test の予測値の列"}
# }
def _scalar_baseline(x_train: np.ndarray, y_train: np.ndarray, x_test: np.ndarray) -> np.ndarray:
    mean = x_train.mean(axis=0)
    scale = x_train.std(axis=0)
    scale = np.where(scale < ln.EPS, 1.0, scale)
    z_tr = np.hstack([(x_train - mean) / scale, np.ones((x_train.shape[0], 1))])
    z_te = np.hstack([(x_test - mean) / scale, np.ones((x_test.shape[0], 1))])
    coef, *_ = np.linalg.lstsq(z_tr, y_train, rcond=None)
    return z_te @ coef


# {
#   "責務": {"_latency": "学習済みモデルの推論時間（一括と 1 局面ずつ）と重みの大きさを測る"},
#   "処理": ["test 全体を一括で推論して時間を測る", "1 局面ずつ LATENCY_CALLS 回の平均時間を測る", "数値の個数からメモリ量（8 バイト換算）を求める"],
#   "引数": {"model": "学習済みモデル", "x": "test の特徴量"},
#   "戻り値": {"batch_ms_per_position": "一括推論の 1 局面あたりの時間（ミリ秒）", "single_ms": "1 局面ずつの平均時間（ミリ秒）", "parameter_bytes": "重みの大きさ（バイト）"}
# }
def _latency(model: ln.DistValueModel, x: np.ndarray) -> dict[str, float]:
    t0 = time.perf_counter()
    model.predict_probs(x)
    model.predict_quantiles(x)
    batch = (time.perf_counter() - t0) * 1000.0 / x.shape[0]
    t1 = time.perf_counter()
    for i in range(LATENCY_CALLS):
        row = x[i % x.shape[0]][None, :]
        model.predict_probs(row)
        model.predict_quantiles(row)
    single = (time.perf_counter() - t1) * 1000.0 / LATENCY_CALLS
    return {
        "batch_ms_per_position": batch,
        "single_ms": single,
        "parameter_bytes": float(model.parameter_count() * 8),
    }


# {
#   "責務": {"main": "コマンドライン引数を読み、学習・保存・manifest 更新を行う"},
#   "処理": ["引数を読む", "run_pipeline を実行する", "チェックポイントと報告を保存する", "manifest の版を更新する"],
#   "引数": {"argv": "コマンドライン引数の列（省略時は sys.argv）"},
#   "戻り値": {"status": "正常終了なら 0"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="真昼のほうき星の分布 Value を学習する")
    parser.add_argument("games", nargs="+", type=Path, help="usi_match の games.jsonl（複数可）")
    parser.add_argument("--seed", type=int, default=ln.DEFAULT_SEED)
    parser.add_argument("--epochs", type=int, default=ln.DEFAULT_EPOCHS)
    parser.add_argument("--report", type=Path, default=DEFAULT_REPORT_PATH)
    parser.add_argument("--checkpoint-dir", type=Path, default=DEFAULT_CHECKPOINT_DIR)
    parser.add_argument("--manifest", type=Path, default=DEFAULT_MANIFEST_PATH)
    parser.add_argument("--no-manifest", action="store_true")
    parser.add_argument("--holdout", type=Path, default=None, help="評価に使う未知の対局相手の games.jsonl（学習には使わない）")
    args = parser.parse_args(argv)
    result = run_pipeline(args.games, args.seed, args.epochs, args.holdout)
    model = result["model"]
    report = result["report"]
    # 版の名前は学習データと特徴量の版から作る（特徴量が変わったモデルを同じ名前にしない）。
    version = ln.version_for(hashlib.sha256(f"{model.data_sha256 or 'none'}|{gr.FEATURE_SCHEMA}".encode()).hexdigest())
    ckpt_path = args.checkpoint_dir / f"{version}.json"
    ln.save_checkpoint(model, ckpt_path, extra={"platt": result["platt"], "test": report["test"]}, version=version)
    report["checkpoint"] = {"model_version": version, "path": _repo_relative(ckpt_path)}
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(report, ensure_ascii=False, indent=1), encoding="utf-8")
    if not args.no_manifest:
        _update_manifest(args.manifest, version, ckpt_path, report)
    print(json.dumps({"model_version": version, "test_raw": report["test"]["raw"], "test_calibrated": report["test"]["calibrated"]}, ensure_ascii=False))
    return 0


# {
#   "責務": {"_repo_relative": "パスをリポジトリのルートからの相対表記にする"},
#   "処理": ["リポジトリのルートを基準に相対パスを作る", "基準外のパスはそのまま文字列にする"],
#   "引数": {"path": "絶対パス"},
#   "戻り値": {"text": "相対パスの文字列"}
# }
def _repo_relative(path: Path) -> str:
    root = HERE.parents[1]
    try:
        return str(Path(path).resolve().relative_to(root))
    except ValueError:
        return str(path)


# {
#   "責務": {"_update_manifest": "学習した予測の版と校正の版を manifest に書く"},
#   "処理": ["manifest を読む", "model_version を今回の版にする", "calibration_version を校正の版にする", "checkpoints に今回のチェックポイントを 1 件として書く"],
#   "引数": {"path": "manifest のパス", "version": "予測の版", "ckpt_path": "チェックポイントのパス", "report": "報告の辞書"},
#   "副作用": "manifest.json を書き換える"
# }
def _update_manifest(path: Path, version: str, ckpt_path: Path, report: dict[str, Any]) -> None:
    manifest = json.loads(Path(path).read_text(encoding="utf-8"))
    manifest["model_version"] = version
    manifest["calibration_version"] = cal.CALIBRATION_VERSION + "-platt-" + report["data"]["sha256"][:12]
    manifest["note"] = "分布 Value の線形学習器（局の記録から学習）。実対局の強さは未測定（#308）"
    manifest["checkpoints"] = [
        {
            "model_version": version,
            "calibration_version": manifest["calibration_version"],
            "path": _repo_relative(ckpt_path),
            "data_sha256": report["data"]["sha256"],
            "games": report["data"]["games"],
        }
    ]
    Path(path).write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    sys.exit(main())
