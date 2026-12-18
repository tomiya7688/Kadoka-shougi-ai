"""番犬ヌーヌーの専門モデル（specialist）の学習器。共通学習基盤（tools/learning_core）の train を使う。

責務: N 局ごとの学習の判定、学習データの元の選択（リーグ全体・自分の対局・リーグ内のランダム一部・自動選択）、
      自動選択の検証、学習の実行、結果の記録を行う。
対象外: 局面から特徴量（x・pi・v）を作る処理（将棋の adapter。依存: #217）、対局の生成（依存: #217）。
"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
import tempfile
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Tuple

import numpy as np

# 共通学習基盤は tools/ 直下の package として読む。
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from learning_core.curriculum import Group, Stage  # noqa: E402
from learning_core.dataset_stream import SOURCE_LIGHT, SOURCE_OFFICIAL, ShardSet  # noqa: E402
from learning_core.device import Device, resolve_device  # noqa: E402
from learning_core.models import KINDS, ModelSpec, build_model  # noqa: E402
from learning_core.trainer import TrainConfig, load_checkpoint, train  # noqa: E402

DATA_POLICIES = ("league_all", "self_only", "league_random_subset", "auto")
# 自動選択が比べる候補（league_all・self_only・league_random_subset のどれか）。
AUTO_CANDIDATES = ("league_all", "self_only", "league_random_subset")
RESULT_NAME = "banken_nunu_learning.json"


# {
#   "責務": {"LearnerSettings": "番犬ヌーヌーの学習の頻度・データの元・学習の大きさを保持する。既定値は実測前の初期値である（#202）"},
#   "フィールド": {
#     "every_n_games": "何局終了ごとに学習するか（1 以上）",
#     "data_policy": "データの元（league_all / self_only / league_random_subset / auto）",
#     "subset_percent": "league_random_subset で使うリーグのシャードの割合（1 以上 100 以下）",
#     "valid_percent": "検証に回すシャードの割合（0 以上 100 未満）",
#     "probe_epochs": "自動選択の試行で各候補を学習するエポック数（1 以上）",
#     "epochs": "最終学習のエポック数（1 以上）",
#     "seed": "学習と抽出の seed",
#     "kind": "モデルの種類（learning_core の KINDS）",
#     "in_shape": "入力の面 (C, H, W)",
#     "policy_dim": "方策の出力次元",
#     "width": "モデルの幅", "depth": "モデルの深さ", "heads": "注意ヘッド数"
#   },
#   "補足": ["数値の既定値は初期値で、実データでの調整は Issue #202 で行う"]
# }
@dataclass(frozen=True)
class LearnerSettings:
    every_n_games: int = 100  # 初期値、Issue #202
    data_policy: str = "auto"
    subset_percent: int = 50  # 初期値、Issue #202
    valid_percent: int = 20  # 初期値、Issue #202
    probe_epochs: int = 1  # 初期値、Issue #202
    epochs: int = 1  # 初期値、Issue #202
    seed: int = 0
    kind: str = "residual_mlp"
    in_shape: Tuple[int, int, int] = (3, 4, 4)
    policy_dim: int = 5
    width: int = 4  # 初期値、Issue #202
    depth: int = 1  # 初期値、Issue #202
    heads: int = 4  # 初期値、Issue #202


# {
#   "責務": {"validate_settings": "学習設定が範囲内かを検査する"},
#   "処理": ["データの元・種類・数値の範囲を確かめる", "違反があれば ValueError を送出する"],
#   "引数": {"settings": "学習設定"},
#   "戻り値": {"errors": "違反の説明の一覧（空なら問題なし）"}
# }
def validate_settings(settings: LearnerSettings) -> List[str]:
    errors: List[str] = []
    if settings.data_policy not in DATA_POLICIES:
        errors.append(f"data_policy は {DATA_POLICIES} のいずれかです")
    if settings.every_n_games < 1:
        errors.append("every_n_games は 1 以上にしてください")
    if not 1 <= settings.subset_percent <= 100:
        errors.append("subset_percent は 1 以上 100 以下にしてください")
    if not 0 <= settings.valid_percent < 100:
        errors.append("valid_percent は 0 以上 100 未満にしてください")
    if settings.probe_epochs < 1 or settings.epochs < 1:
        errors.append("probe_epochs と epochs は 1 以上にしてください")
    if settings.kind not in KINDS:
        errors.append(f"kind は {KINDS} のいずれかです")
    return errors


# {
#   "責務": {"configure_acceleration": "学習器の高速化を有効にし、実際に有効になった値を返す（結果 JSON に残す）"},
#   "処理": [
#     "GPU なら cuDNN の自動選択（benchmark）と TF32 を有効にする",
#     "CPU なら非正規化数の即時ゼロ化（flush denormal）を有効にする",
#     "bf16 の自動混合精度は GPU のときだけ有効にする（学習基盤の amp に従う）",
#     "有効になった設定を辞書で返す"
#   ],
#   "引数": {"device": "デバイス"},
#   "戻り値": {"effective": "有効になった高速化の設定の辞書"},
#   "副作用": {"torch の全体設定": "cuDNN・TF32・非正規化数の扱いを変える"},
#   "補足": ["学習基盤の既存の高速化（bf16 の自動混合精度、スレッド数の上限）は学習基盤の設定をそのまま使う。学習基盤に無いものは設計書 §12 に依存として書く（#428）"]
# }
def configure_acceleration(device: Device) -> Dict[str, Any]:
    torch = device.torch
    effective: Dict[str, Any] = {"device": device.name, "threads": int(torch.get_num_threads())}
    if device.name == "gpu":
        torch.backends.cudnn.benchmark = True
        torch.backends.cuda.matmul.allow_tf32 = True
        torch.backends.cudnn.allow_tf32 = True
        effective.update({"cudnn_benchmark": True, "tf32": True, "amp_bf16": True})
    else:
        torch.set_flush_denormal(True)
        effective.update({"flush_denormal": True, "amp_bf16": False})
    return effective


# {
#   "責務": {"is_training_turn": "終局数から、この時点で学習するかを決める"},
#   "処理": ["終局数が 1 以上で every_n_games の倍数なら True にする"],
#   "引数": {"settings": "学習設定", "finished_games": "終局した対局数"},
#   "戻り値": {"due": "学習するなら True"}
# }
def is_training_turn(settings: LearnerSettings, finished_games: int) -> bool:
    return finished_games >= 1 and finished_games % settings.every_n_games == 0


# {
#   "責務": {"_stable_bucket": "ファイル名から 0 以上 100 未満の固定の値を作る（検証への振り分けに使う）"},
#   "処理": ["ファイル名の SHA-256 の先頭から整数を作り 100 で割った余りを返す"],
#   "引数": {"name": "シャードのファイル名"},
#   "戻り値": {"bucket": "0 以上 100 未満の整数"}
# }
def _stable_bucket(name: str) -> int:
    return int(hashlib.sha256(name.encode("utf-8")).hexdigest()[:12], 16) % 100


# {
#   "責務": {"split_shards": "シャードを学習用と検証用に固定の規則で分ける（同じ入力なら同じ分け方）"},
#   "処理": ["ファイル名の固定の値が valid_percent 未満なら検証、それ以外は学習にする"],
#   "引数": {"paths": "シャードのパス列", "valid_percent": "検証の割合"},
#   "戻り値": {"train": "学習用のパス", "valid": "検証用のパス"}
# }
def split_shards(paths: Sequence[Path], valid_percent: int) -> Tuple[List[Path], List[Path]]:
    train_paths: List[Path] = []
    valid_paths: List[Path] = []
    for p in sorted(Path(x) for x in paths):
        (valid_paths if _stable_bucket(p.name) < valid_percent else train_paths).append(p)
    return train_paths, valid_paths


# {
#   "責務": {"random_subset": "シャードの一部を seed で決めて無作為に選ぶ（リーグ内からのランダム分割）"},
#   "処理": ["シャードを名前順に並べる", "seed で並べ替え、割合の数（1 以上）だけ取る", "取ったものを名前順に戻す"],
#   "引数": {"paths": "シャードのパス列", "percent": "取る割合（1 以上 100 以下）", "seed": "抽出の seed"},
#   "戻り値": {"subset": "選んだパスの列"}
# }
def random_subset(paths: Sequence[Path], percent: int, seed: int) -> List[Path]:
    ordered = sorted(Path(x) for x in paths)
    if not ordered:
        return []
    rng = np.random.default_rng(seed)
    order = rng.permutation(len(ordered))
    count = max(1, int(round(len(ordered) * percent / 100.0)))
    return sorted(ordered[i] for i in order[:count])


# {
#   "責務": {"DataDirs": "学習データの置き場（リーグ全体・自分の対局）を保持する"},
#   "フィールド": {"league_dir": "リーグ全体の npz の置き場（出所は official_league として扱う）", "self_dir": "自分の対局の npz の置き場（出所は light_league として扱う）"},
#   "補足": ["学習基盤の出所は light_league と official_league の2種だけです。自分の対局の来歴は結果 JSON の data_policy に残します。"]
# }
@dataclass(frozen=True)
class DataDirs:
    league_dir: Path
    self_dir: Path


# {
#   "責務": {"_groups_for": "データの元の候補から、学習に使うデータ群の並びを作る"},
#   "処理": [
#     "league_all はリーグの学習用シャードを全部使う",
#     "self_only は自分の学習用シャードを全部使う",
#     "league_random_subset はリーグの学習用シャードを seed で一部だけ使う"
#   ],
#   "引数": {"policy": "データの元", "league_train": "リーグの学習用シャード", "self_train": "自分の学習用シャード", "settings": "学習設定（seed と subset_percent を使う）"},
#   "戻り値": {"groups": "Group の並び。対象が無ければ空"}
# }
def _groups_for(policy: str, league_train: List[Path], self_train: List[Path], settings: LearnerSettings) -> List[Group]:
    if policy == "league_all":
        return [Group(ShardSet(league_train, SOURCE_OFFICIAL), 1.0)] if league_train else []
    if policy == "self_only":
        return [Group(ShardSet(self_train, SOURCE_LIGHT), 1.0)] if self_train else []
    if policy == "league_random_subset":
        subset = random_subset(league_train, settings.subset_percent, settings.seed)
        return [Group(ShardSet(subset, SOURCE_OFFICIAL), 1.0)] if subset else []
    raise ValueError(f"学習できない data_policy です: {policy}")


# {
#   "責務": {"_evaluate_loss": "学習済みモデルの検証の損失（方策の交差エントロピーと価値の二乗誤差の和）を平均で返す"},
#   "処理": [
#     "モデルを評価モードにする",
#     "検証の各シャードを塊で読み、損失を行数で重み付けして足す",
#     "行数で割って平均を返す"
#   ],
#   "引数": {"model": "学習済みモデル", "device": "デバイス", "valid_sets": "検証の ShardSet 列", "chunk_rows": "塊の行数", "value_weight": "価値項の重み", "use_amp": "GPU の bf16 自動混合精度を使うか（学習と同じ）"},
#   "戻り値": {"loss": "平均損失。検証の行が無ければ None"}
# }
def _evaluate_loss(model: Any, device: Device, valid_sets: Sequence[ShardSet], chunk_rows: int, value_weight: float, use_amp: bool = False) -> Optional[float]:
    torch = device.torch
    model.eval()
    total, rows = 0.0, 0
    with torch.inference_mode():
        for shard_set in valid_sets:
            for chunk in shard_set.iter_chunks(chunk_rows, None, 1.0):
                x = torch.from_numpy(chunk.x).to(device.torch_device)
                pi = torch.from_numpy(chunk.pi).to(device.torch_device)
                v = torch.from_numpy(chunk.v).to(device.torch_device)
                with torch.autocast(device_type=device.torch_device.type, dtype=torch.bfloat16, enabled=use_amp):
                    logits, value = model(x)
                log_probs = torch.log_softmax(logits.float(), dim=1)
                loss = -(pi * log_probs).sum(dim=1) + value_weight * ((value.float() - v) ** 2)
                total += float(loss.sum())
                rows += chunk.rows()
    return total / rows if rows else None


# {
#   "責務": {"_train_config": "学習設定からモデルと学習の設定を作る"},
#   "処理": ["ModelSpec を作る", "TrainConfig を作る（学習率などは既定値）"],
#   "引数": {"settings": "学習設定"},
#   "戻り値": {"config": "TrainConfig"}
# }
def _train_config(settings: LearnerSettings) -> TrainConfig:
    spec = ModelSpec(settings.kind, tuple(settings.in_shape), settings.policy_dim, width=settings.width, depth=settings.depth, heads=settings.heads)
    return TrainConfig(spec=spec, seed=settings.seed)


# {
#   "責務": {"probe_policies": "各候補のデータで試しに学習し、共通の検証の損失を測る（自動選択の根拠）"},
#   "処理": [
#     "候補ごとに、学習用データで probe_epochs だけ学習する（候補の一時ディレクトリに保存する）",
#     "学習済みのモデルを読み戻し、全候補で同じ検証データの損失を測る",
#     "学習用データが無い候補は記録せず除く"
#   ],
#   "引数": {"league_train": "リーグの学習用シャード", "self_train": "自分の学習用シャード", "valid_sets": "共通の検証データ", "settings": "学習設定", "device": "デバイス"},
#   "戻り値": {"losses": "候補ごとの損失の辞書"}
# }
def probe_policies(league_train: List[Path], self_train: List[Path], valid_sets: Sequence[ShardSet], settings: LearnerSettings, device: Device) -> Dict[str, float]:
    losses: Dict[str, float] = {}
    config = _train_config(settings)
    for policy in AUTO_CANDIDATES:
        groups = _groups_for(policy, league_train, self_train, settings)
        if not groups:
            continue
        with tempfile.TemporaryDirectory() as tmp:
            stages = [Stage("probe", settings.probe_epochs, tuple(groups))]
            train(config, stages, device=device, ckpt_dir=Path(tmp))
            model = build_model(config.spec).to(device.torch_device)
            opt = device.torch.optim.AdamW(model.parameters(), lr=config.lr, weight_decay=config.weight_decay)
            load_checkpoint(Path(tmp) / "checkpoint.npz", device, model, opt)
            loss = _evaluate_loss(model, device, valid_sets, config.chunk_rows, config.value_weight, use_amp=config.amp and device.name == "gpu")
        if loss is not None:
            losses[policy] = loss
    return losses


# {
#   "責務": {"choose_policy": "データの元を決める。auto は検証の損失が最小の候補を選ぶ（精度が上がる方）"},
#   "処理": [
#     "data_policy が auto 以外ならそれを返す",
#     "auto なら probe_policies で候補の損失を測り、最小を選ぶ（同点は候補の並び順）",
#     "測れた候補が無ければ ValueError にする"
#   ],
#   "引数": {"settings": "学習設定", "dirs": "置き場", "device": "デバイス"},
#   "戻り値": {"policy": "選んだデータの元", "probe": "自動選択の損失（auto 以外は空の辞書）"}
# }
def choose_policy(settings: LearnerSettings, dirs: DataDirs, device: Device) -> Tuple[str, Dict[str, float]]:
    league_train, league_valid = split_shards(_npz(dirs.league_dir), settings.valid_percent)
    self_train, self_valid = split_shards(_npz(dirs.self_dir), settings.valid_percent)
    if settings.data_policy != "auto":
        return settings.data_policy, {}
    valid_sets = [ShardSet(league_valid, SOURCE_OFFICIAL), ShardSet(self_valid, SOURCE_LIGHT)]
    valid_sets = [s for s in valid_sets if s.paths]
    if not valid_sets:
        raise ValueError("自動選択の検証データがありません（valid_percent を見直してください）")
    losses = probe_policies(league_train, self_train, valid_sets, settings, device)
    if not losses:
        raise ValueError("自動選択できる学習データがありません")
    best = min((name for name in AUTO_CANDIDATES if name in losses), key=lambda name: (losses[name], AUTO_CANDIDATES.index(name)))
    return best, losses


# {
#   "責務": {"_npz": "ディレクトリ内の npz を名前順に返す（無ければ空）"},
#   "処理": ["ディレクトリが存在すれば *.npz を名前順に集める"],
#   "引数": {"directory": "ディレクトリ"},
#   "戻り値": {"paths": "パスの列"}
# }
def _npz(directory: Path) -> List[Path]:
    directory = Path(directory)
    return sorted(directory.glob("*.npz")) if directory.is_dir() else []


# {
#   "責務": {"run_learning": "学習の時点なら、データの元を決めて専門モデルを学習し、結果を記録する"},
#   "処理": [
#     "設定を検査する",
#     "終局数が学習の時点でなければ何もしない（None を返す）",
#     "データの元を決める（auto は probe で選ぶ）",
#     "選んだ元のデータで段階 1 の学習を行い、チェックポイントを out_dir に保存する",
#     "結果と自動選択の損失を JSON（banken_nunu_learning.json）に書く"
#   ],
#   "引数": {"settings": "学習設定", "dirs": "置き場", "out_dir": "出力先", "finished_games": "終局した対局数", "territory_id": "縄張りの識別子（来歴として記録）", "device": "デバイス。None なら自動選択"},
#   "戻り値": {"record": "学習の記録。学習しない時点なら None"},
#   "副作用": {"ファイルシステム": "チェックポイントと結果 JSON を out_dir に書く"},
#   "エラー": {"ValueError": "設定が不正、または学習できるデータが無い"}
# }
def run_learning(settings: LearnerSettings, dirs: DataDirs, out_dir: Path, finished_games: int, territory_id: str, device: Optional[Device] = None) -> Optional[Dict[str, Any]]:
    errors = validate_settings(settings)
    if errors:
        raise ValueError(errors[0])
    if not is_training_turn(settings, finished_games):
        return None
    device = device or resolve_device()
    acceleration = configure_acceleration(device)
    policy, probe = choose_policy(settings, dirs, device)
    league_train, _ = split_shards(_npz(dirs.league_dir), settings.valid_percent)
    self_train, _ = split_shards(_npz(dirs.self_dir), settings.valid_percent)
    groups = _groups_for(policy, league_train, self_train, settings)
    if not groups:
        raise ValueError(f"学習データがありません: {policy}")
    config = _train_config(settings)
    out_dir = Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    result = train(config, [Stage("final", settings.epochs, tuple(groups))], device=device, ckpt_dir=out_dir)
    record = {
        "territory_id": territory_id,
        "finished_games": finished_games,
        "data_policy": policy,
        "probe_losses": probe,
        "acceleration": acceleration,
        "settings": asdict(settings),
        "result": result,
    }
    (out_dir / RESULT_NAME).write_text(json.dumps(record, ensure_ascii=False, indent=2, sort_keys=True), encoding="utf-8")
    return record


# {
#   "責務": {"main": "共通の入口の CLI。番犬ヌーヌーの学習を、学習の時点なら実行する"},
#   "処理": ["引数を読む", "run_learning を呼ぶ", "学習しない時点なら 0 で終える"],
#   "引数": {"argv": "引数列。None なら sys.argv"},
#   "戻り値": {"exit_code": "成功は 0、入力エラーは 2"}
# }
def main(argv: Optional[Sequence[str]] = None) -> int:
    p = argparse.ArgumentParser(description="番犬ヌーヌーの専門モデルを学習する")
    p.add_argument("--league-dir", type=Path, required=True)
    p.add_argument("--self-dir", type=Path, required=True)
    p.add_argument("--out-dir", type=Path, required=True)
    p.add_argument("--territory-id", required=True)
    p.add_argument("--finished-games", type=int, required=True)
    p.add_argument("--every-n-games", type=int, default=100)
    p.add_argument("--data-policy", choices=DATA_POLICIES, default="auto")
    p.add_argument("--subset-percent", type=int, default=50)
    p.add_argument("--valid-percent", type=int, default=20)
    p.add_argument("--probe-epochs", type=int, default=1)
    p.add_argument("--epochs", type=int, default=1)
    p.add_argument("--seed", type=int, default=0)
    p.add_argument("--kind", choices=KINDS, default="residual_mlp")
    p.add_argument("--in-shape", type=int, nargs=3, metavar=("C", "H", "W"), default=(3, 4, 4))
    p.add_argument("--policy-dim", type=int, default=5)
    p.add_argument("--width", type=int, default=4)
    p.add_argument("--depth", type=int, default=1)
    p.add_argument("--heads", type=int, default=4)
    args = p.parse_args(argv)
    settings = LearnerSettings(
        every_n_games=args.every_n_games,
        data_policy=args.data_policy,
        subset_percent=args.subset_percent,
        valid_percent=args.valid_percent,
        probe_epochs=args.probe_epochs,
        epochs=args.epochs,
        seed=args.seed,
        kind=args.kind,
        in_shape=tuple(args.in_shape),
        policy_dim=args.policy_dim,
        width=args.width,
        depth=args.depth,
        heads=args.heads,
    )
    try:
        record = run_learning(settings, DataDirs(args.league_dir, args.self_dir), args.out_dir, args.finished_games, args.territory_id)
    except ValueError as e:
        print(f"入力エラー: {e}", file=sys.stderr)
        return 2
    print("学習しない時点です" if record is None else f"学習しました: {record['data_policy']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
