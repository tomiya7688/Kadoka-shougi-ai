#!/usr/bin/env python3
"""Joint Experience Best Response（#238）の対局データ共有と、分布ずれ対策の方式選択を行う CLI とモジュール。学習器は含まない。"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import sys
from pathlib import Path

# 比較する分布ずれ対策の方式。
MODES = ("conservative", "exploration_augmented", "hybrid")
# 学習者の役割。
ROLES = ("main", "exploiter", "specialist")
# サンプルの出自。league は League 対局の思考、exploration は定跡手（乱数で選んだ手）。
SOURCE_LEAGUE = "league"
SOURCE_EXPLORATION = "exploration"
# 対局結果の表記（usi_match の games.jsonl）。
RESULT_A_WIN = "a_win"
RESULT_B_WIN = "b_win"
RESULT_DRAW = "draw"
# 既定値。根拠は設計書 doc/training/JOINT_EXPERIENCE_BR_V1.md の「既定値と根拠」。
DEFAULT_MIN_SUPPORT = 2
DEFAULT_EXPLORATION_SHARE_CAP = 0.3
# 終了コード。合格は 0、不正な入力は 1、読み込み失敗は 2。
EXIT_OK = 0
EXIT_INVALID = 1
EXIT_READ_ERROR = 2


# {
#   "責務": {"JointExperienceError": "入力や設定の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"JointExperienceError": "設定値が範囲外、または対局行が不正なときに送出される"}
# }
class JointExperienceError(Exception):
    pass


# {
#   "責務": {"is_finite_number": "値が有限の数（bool は除く）か判定する"},
#   "処理": ["int または float か判定する（bool は数として扱わない）", "nan・inf でないか見る"],
#   "引数": {"value": "検査する値"},
#   "戻り値": {"ok": "有限の数なら True"},
#   "エラー": {}
# }
def is_finite_number(value) -> bool:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        return False
    return math.isfinite(value)


# {
#   "責務": {"check_min_support": "support の下限が 1 以上の整数か検査する"},
#   "処理": ["bool を除いた整数か見る", "1 以上か見る"],
#   "引数": {"min_support": "検査する下限"},
#   "戻り値": {},
#   "エラー": {"JointExperienceError": "整数でない、または 1 未満のとき"}
# }
def check_min_support(min_support) -> None:
    if isinstance(min_support, bool) or not isinstance(min_support, int):
        raise JointExperienceError("min_support は整数で指定してください")
    if min_support < 1:
        raise JointExperienceError("min_support は 1 以上で指定してください")


# {
#   "責務": {"check_share_cap": "探索サンプルの重み上限が 0 以上 1 未満の有限数か検査する"},
#   "処理": ["有限の数か見る", "0 以上 1 未満か見る"],
#   "引数": {"share": "検査する上限（全体の重みに対する割合）"},
#   "戻り値": {},
#   "エラー": {"JointExperienceError": "数でない、または範囲外のとき（1 以上は探索が全体を占めるため不可）"}
# }
def check_share_cap(share) -> None:
    if not is_finite_number(share):
        raise JointExperienceError("exploration_share_cap は数で指定してください")
    if not (0 <= share < 1):
        raise JointExperienceError("exploration_share_cap は 0 以上 1 未満で指定してください")


# {
#   "責務": {"prefix_key": "開始局面からの手順を、局面の同一性を表すキーにする"},
#   "処理": ["手順を改行で連結する", "sha256 の16進数を返す"],
#   "引数": {"moves": "開始局面から対象の手までの指し手列"},
#   "戻り値": {"key": "局面を表す sha256 の16進数文字列"},
#   "補足": ["同じ開始局面から同じ手順なら同じ局面になるため、局面の代わりに手順を使う"]
# }
def prefix_key(moves: list[str]) -> str:
    joined = "\n".join(moves).encode("utf-8")
    return hashlib.sha256(joined).hexdigest()


# {
#   "責務": {"trajectory_from_row": "games.jsonl の1行を、両者の手順をもつ joint trajectory にする"},
#   "処理": ["opening_moves と moves を読み、開始局面からの手順を作る", "plies が手数と一致するか見る", "結果を先手側の報酬（1・0.5・0）にする", "行が使えない時は理由を返す"],
#   "引数": {"row": "games.jsonl の1行の辞書", "a_id": "a 側の学習者 ID", "b_id": "b 側の学習者 ID", "game_id": "この局の ID"},
#   "戻り値": {"trajectory": "使える局は辞書、使えない局は None", "reason": "使えない理由（使える局は None）"},
#   "補足": ["先手は開始局面で手番を持つ（usi_match と同じ規則）"]
# }
def trajectory_from_row(row: dict, a_id: str, b_id: str, game_id: str):
    moves = row.get("moves")
    if not isinstance(moves, list) or not all(isinstance(m, str) for m in moves):
        return None, "moves_missing"
    opening = row.get("opening_moves", [])
    if not isinstance(opening, list) or not all(isinstance(m, str) for m in opening):
        return None, "opening_invalid"
    plies = row.get("plies")
    if plies is not None and (isinstance(plies, bool) or plies != len(moves)):
        return None, "plies_mismatch"
    a_is_black = row.get("a_is_black")
    if not isinstance(a_is_black, bool):
        return None, "a_is_black_missing"
    result = row.get("result")
    # 先手から見た報酬。a が先手なら a_win は 1、そうでなければ 0。
    if result == RESULT_DRAW:
        black_reward = 0.5
    elif result == RESULT_A_WIN:
        black_reward = 1.0 if a_is_black else 0.0
    elif result == RESULT_B_WIN:
        black_reward = 0.0 if a_is_black else 1.0
    else:
        return None, "result_unknown"
    trajectory = {
        "game_id": game_id,
        "a_id": a_id,
        "b_id": b_id,
        "a_is_black": a_is_black,
        "moves": list(opening) + list(moves),
        "opening_len": len(opening),
        "black_reward": black_reward,
    }
    return trajectory, None


# {
#   "責務": {"load_trajectories": "games.jsonl の行の並びから使える joint trajectory を作り、使えない行の理由を数える"},
#   "処理": ["各行を trajectory_from_row で変換する", "使えない行は理由ごとに数える", "行の順番を game_id に含める"],
#   "引数": {"rows": "games.jsonl の行の辞書の並び", "a_id": "a 側の学習者 ID", "b_id": "b 側の学習者 ID", "source": "入力の名前（game_id の接頭辞）"},
#   "戻り値": {"trajectories": "使える局の配列", "skipped": "理由ごとの除外件数"},
#   "エラー": {"JointExperienceError": "学習者 ID が空、または a と b が同じとき"}
# }
def load_trajectories(rows, a_id: str, b_id: str, source: str):
    if not isinstance(a_id, str) or not a_id.strip() or not isinstance(b_id, str) or not b_id.strip():
        raise JointExperienceError("学習者 ID は空でない文字列で指定してください")
    if a_id == b_id:
        raise JointExperienceError("a と b の学習者 ID は別にしてください")
    trajectories = []
    skipped: dict[str, int] = {}
    for index, row in enumerate(rows):
        if not isinstance(row, dict):
            skipped["not_object"] = skipped.get("not_object", 0) + 1
            continue
        game_id = f"{source}#{index}"
        trajectory, reason = trajectory_from_row(row, a_id, b_id, game_id)
        if trajectory is None:
            skipped[reason] = skipped.get(reason, 0) + 1
            continue
        trajectories.append(trajectory)
    return trajectories, skipped


# {
#   "責務": {"samples_from_trajectory": "1局の各手を、指した学習者ごとの教師サンプルにする"},
#   "処理": ["各手番の手を順に読む", "指した側の学習者と報酬を決める", "局面キーと手を記録する", "定跡手の区間は探索サンプルにする"],
#   "引数": {"trajectory": "trajectory_from_row が作った辞書"},
#   "戻り値": {"samples": "サンプル辞書の配列（手順の順）"},
#   "補足": ["報酬は指した側から見た局の結果（勝ち 1、引き分け 0.5、負け 0）", "手数の偶奇で手番を決める（先手は偶数手）"]
# }
def samples_from_trajectory(trajectory: dict) -> list[dict]:
    samples = []
    moves = trajectory["moves"]
    for ply, action in enumerate(moves):
        mover_is_black = ply % 2 == 0
        mover_is_a = mover_is_black == trajectory["a_is_black"]
        learner = trajectory["a_id"] if mover_is_a else trajectory["b_id"]
        opponent = trajectory["b_id"] if mover_is_a else trajectory["a_id"]
        black_reward = trajectory["black_reward"]
        reward = black_reward if mover_is_black else 1.0 - black_reward
        samples.append({
            "game_id": trajectory["game_id"],
            "ply": ply,
            "learner": learner,
            "opponent": opponent,
            "prefix": prefix_key(moves[:ply]),
            "action": action,
            "reward": reward,
            # 定跡手（乱数で選んだ手）の区間は探索サンプルにする。
            "source": SOURCE_EXPLORATION if ply < trajectory["opening_len"] else SOURCE_LEAGUE,
        })
    return samples


# {
#   "責務": {"build_shared_pool": "全局の joint trajectory から、全学習者が共有する1つのサンプル集合を作る"},
#   "処理": ["局ごとにサンプルを作る", "入力の順に連結する"],
#   "引数": {"trajectories": "使える局の配列"},
#   "戻り値": {"pool": "全学習者で共有するサンプルの配列"},
#   "補足": ["1局は両方の学習者のサンプルになる。これが対局データの再利用"]
# }
def build_shared_pool(trajectories) -> list[dict]:
    pool = []
    for trajectory in trajectories:
        pool.extend(samples_from_trajectory(trajectory))
    return pool


# {
#   "責務": {"support_counts": "League 対局サンプルで、局面と手の組が何回指されたかを数える"},
#   "処理": ["探索サンプルを除く", "(局面キー, 手) の出現数を数える"],
#   "引数": {"pool": "共有サンプルの配列"},
#   "戻り値": {"counts": "(局面キー, 手) をキーにした出現数の辞書"},
#   "補足": ["数えるのは全学習者の League 対局。共有データとして、どの学習者の手も支持に使う"]
# }
def support_counts(pool) -> dict:
    counts: dict[tuple[str, str], int] = {}
    for sample in pool:
        if sample["source"] != SOURCE_LEAGUE:
            continue
        key = (sample["prefix"], sample["action"])
        counts[key] = counts.get(key, 0) + 1
    return counts


# {
#   "責務": {"apply_mode": "1人の学習者のサンプルに、分布ずれ対策の方式を適用して重み付きの学習データを作る"},
#   "処理": ["学習者の League と探索のサンプルに分ける", "conservative と hybrid は支持数で League サンプルを絞る", "exploration_augmented と hybrid は探索サンプルの重みの合計を上限以下にする", "統計を作る"],
#   "引数": {"pool": "共有サンプルの配列", "learner": "学習者 ID", "mode": "MODES の1つ", "min_support": "支持数の下限", "exploration_share_cap": "全体の重みに対する探索の上限（0 以上 1 未満）"},
#   "戻り値": {"result": "samples（重み付きサンプル）と stats（件数・重み・探索の割合・支持で落とした数）を持つ辞書"},
#   "エラー": {"JointExperienceError": "方式名・下限・上限が不正なとき"},
#   "補足": ["重みの上限は探索サンプルだけに掛け、League サンプルの重みは 1 のまま", "探索サンプルが少ない時は重みを上げず、そのまま使う"]
# }
def apply_mode(pool, learner: str, mode: str, min_support: int = DEFAULT_MIN_SUPPORT, exploration_share_cap: float = DEFAULT_EXPLORATION_SHARE_CAP, counts=None) -> dict:
    if mode not in MODES:
        raise JointExperienceError(f"mode は {', '.join(MODES)} のいずれかで指定してください")
    check_min_support(min_support)
    check_share_cap(exploration_share_cap)
    if counts is None:
        counts = support_counts(pool)
    own = [s for s in pool if s["learner"] == learner]
    league = [s for s in own if s["source"] == SOURCE_LEAGUE]
    exploration = [s for s in own if s["source"] == SOURCE_EXPLORATION]

    dropped_by_support = 0
    if mode in ("conservative", "hybrid"):
        kept_league = []
        for sample in league:
            if counts.get((sample["prefix"], sample["action"]), 0) >= min_support:
                kept_league.append(sample)
            else:
                dropped_by_support += 1
    else:
        kept_league = list(league)

    kept_exploration = []
    if mode in ("exploration_augmented", "hybrid"):
        kept_exploration = list(exploration)

    # 学習者の League サンプルの重みの合計を L とし、探索の重みの合計 E が E ≤ L * cap / (1 - cap) になるように一様に縮める。
    league_weight = float(len(kept_league))
    exploration_weight_each = 1.0
    if kept_exploration:
        if exploration_share_cap == 0 or league_weight == 0:
            kept_exploration = []
        else:
            limit = league_weight * exploration_share_cap / (1 - exploration_share_cap)
            if len(kept_exploration) > limit:
                exploration_weight_each = limit / len(kept_exploration)

    weighted = []
    for sample in kept_league:
        weighted.append(dict(sample, weight=1.0))
    for sample in kept_exploration:
        weighted.append(dict(sample, weight=exploration_weight_each))
    exploration_weight = exploration_weight_each * len(kept_exploration)
    total_weight = league_weight + exploration_weight
    stats = {
        "league_total": len(league),
        "league_kept": len(kept_league),
        "exploration_total": len(exploration),
        "exploration_kept": len(kept_exploration),
        "league_weight": league_weight,
        "exploration_weight": exploration_weight,
        "exploration_share": exploration_weight / total_weight if total_weight > 0 else 0.0,
        "dropped_by_support": dropped_by_support,
        "games": len({s["game_id"] for s in own}),
    }
    return {"samples": weighted, "stats": stats}


# {
#   "責務": {"compare_modes": "同じ共有データ・同じ設定で、全学習者の全方式の統計を比べられる形にまとめる"},
#   "処理": ["支持数を1回だけ数える", "学習者ごとに全方式を apply_mode する", "重みの付いたサンプルは返さず統計だけ残す"],
#   "引数": {"pool": "共有サンプルの配列", "learners": "学習者 ID と役割の辞書", "min_support": "支持数の下限", "exploration_share_cap": "探索の上限"},
#   "戻り値": {"report": "学習者ごとに、役割と方式ごとの統計を持つ辞書"},
#   "エラー": {"JointExperienceError": "役割が ROLES にない、または設定が不正なとき"},
#   "補足": ["Main・Exploiter・Specialist の役割の差による既定値は未実装（依存: #282 の specialist / exploiter 設計）"]
# }
def compare_modes(pool, learners: dict, min_support: int = DEFAULT_MIN_SUPPORT, exploration_share_cap: float = DEFAULT_EXPLORATION_SHARE_CAP) -> dict:
    check_min_support(min_support)
    check_share_cap(exploration_share_cap)
    check_learners(learners)
    counts = support_counts(pool)
    report = {}
    for learner, role in learners.items():
        modes = {}
        for mode in MODES:
            modes[mode] = apply_mode(pool, learner, mode, min_support, exploration_share_cap, counts)["stats"]
        report[learner] = {"role": role, "modes": modes}
    return report


# {
#   "責務": {"write_mode_datasets": "学習者ごと・方式ごとの重み付きサンプルを JSONL に書き出し、学習器が読める入力にする"},
#   "処理": ["設定と役割を検査する", "支持数を1回だけ数える", "学習者を ID の昇順に並べて番号を振る", "方式ごとに apply_mode し、1行1サンプルで書く"],
#   "引数": {"pool": "共有サンプルの配列", "learners": "学習者 ID と役割の辞書", "out_dir": "出力先ディレクトリ（無ければ作る）", "min_support": "支持数の下限", "exploration_share_cap": "探索の上限"},
#   "戻り値": {"files": "書いたファイルのパスの文字列の配列（学習者番号、方式の順）"},
#   "エラー": {"JointExperienceError": "役割・設定が不正なとき"},
#   "副作用": {"ファイル": "out_dir に learner{番号}.{方式}.jsonl を書く（同名は上書き）"},
#   "補足": ["ファイル名に学習者 ID を使わない（パス区切りなどの不正文字を避けるため）。各行の learner に ID を書く", "各行は sample の項目に mode と weight を加えたもの"]
# }
def write_mode_datasets(pool, learners: dict, out_dir, min_support: int = DEFAULT_MIN_SUPPORT, exploration_share_cap: float = DEFAULT_EXPLORATION_SHARE_CAP) -> list:
    check_min_support(min_support)
    check_share_cap(exploration_share_cap)
    check_learners(learners)
    counts = support_counts(pool)
    directory = Path(out_dir)
    directory.mkdir(parents=True, exist_ok=True)
    files = []
    for index, learner in enumerate(sorted(learners), start=1):
        for mode in MODES:
            result = apply_mode(pool, learner, mode, min_support, exploration_share_cap, counts)
            path = directory / f"learner{index}.{mode}.jsonl"
            with path.open("w", encoding="utf-8") as handle:
                for sample in result["samples"]:
                    handle.write(json.dumps(dict(sample, mode=mode), ensure_ascii=False) + "\n")
            files.append(str(path))
    return files


# {
#   "責務": {"check_learners": "学習者の役割が ROLES のどれかであることを検査する"},
#   "処理": ["各学習者の役割を ROLES と照合する"],
#   "引数": {"learners": "学習者 ID と役割の辞書"},
#   "戻り値": {},
#   "エラー": {"JointExperienceError": "役割が ROLES にないとき"}
# }
def check_learners(learners: dict) -> None:
    for learner, role in learners.items():
        if role not in ROLES:
            raise JointExperienceError(f"学習者 {learner} の役割は {', '.join(ROLES)} のいずれかで指定してください")


# {
#   "責務": {"read_jsonl": "games.jsonl を1行ずつ読み、JSON の辞書の配列にする"},
#   "処理": ["ファイルを開く", "空行を飛ばす", "各行を JSON として読む"],
#   "引数": {"path": "games.jsonl のパス"},
#   "戻り値": {"rows": "行の辞書の配列"},
#   "エラー": {"JointExperienceError": "JSON として読めない行があるとき（行番号つき）"},
#   "副作用": {"ファイル": "読み取りのみ"}
# }
def read_jsonl(path: Path) -> list:
    rows = []
    with path.open(encoding="utf-8") as handle:
        for line_no, line in enumerate(handle, start=1):
            text = line.strip()
            if not text:
                continue
            try:
                rows.append(json.loads(text))
            except json.JSONDecodeError as exc:
                raise JointExperienceError(f"{path} の {line_no} 行目が JSON ではありません: {exc}") from exc
    return rows


# {
#   "責務": {"build_parser": "CLI の引数を定義する"},
#   "処理": ["--match を PATH A B の3つ組で繰り返し受ける", "--learner-role を ID=ROLE の形で繰り返し受ける", "支持数と探索の上限を受ける"],
#   "引数": {},
#   "戻り値": {"parser": "argparse の ArgumentParser"},
#   "エラー": {}
# }
def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="League 対局データを学習者間で共有し、分布ずれ対策の方式ごとの統計を出す")
    parser.add_argument("--match", nargs=3, action="append", metavar=("PATH", "A_ID", "B_ID"), required=True, help="games.jsonl と、その対局の a・b の学習者 ID（繰り返し可）")
    parser.add_argument("--learner-role", action="append", metavar="ID=ROLE", default=[], help="学習者の役割（main / exploiter / specialist）")
    parser.add_argument("--min-support", type=int, default=DEFAULT_MIN_SUPPORT, help="conservative で必要な支持数（既定 2）")
    parser.add_argument("--exploration-share-cap", type=float, default=DEFAULT_EXPLORATION_SHARE_CAP, help="探索サンプルの重みの上限（既定 0.3）")
    parser.add_argument("--out-dir", default=None, help="学習者ごと・方式ごとの学習データ（JSONL）を書く先（省略時は書かない）")
    return parser


# {
#   "責務": {"main": "CLI を実行し、方式ごとの統計を JSON で標準出力に書く"},
#   "処理": ["引数を読む", "各 games.jsonl から joint trajectory を作る", "共有サンプルを作り、compare_modes で統計を作る", "--out-dir があれば write_mode_datasets で学習データを書く", "JSON を出力する"],
#   "引数": {"argv": "コマンドライン引数の配列（None なら sys.argv）"},
#   "戻り値": {"code": "終了コード（合格 0、不正な入力 1、読み込み失敗 2）"},
#   "副作用": {"標準出力": "統計の JSON を書く"},
#   "エラー": {"JointExperienceError": "設定や対局行が不正なとき（終了コード 1）", "OSError": "ファイルを読めないとき（終了コード 2）"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        learners: dict[str, str] = {}
        for item in args.learner_role:
            learner, sep, role = item.partition("=")
            if not sep or not learner or not role:
                raise JointExperienceError("--learner-role は ID=ROLE の形で指定してください")
            learners[learner] = role
        trajectories = []
        skipped_total: dict[str, int] = {}
        for path_text, a_id, b_id in args.match:
            path = Path(path_text)
            try:
                rows = read_jsonl(path)
            except OSError as exc:
                print(f"読み込みに失敗しました: {path}: {exc}", file=sys.stderr)
                return EXIT_READ_ERROR
            loaded, skipped = load_trajectories(rows, a_id, b_id, path.name)
            trajectories.extend(loaded)
            for reason, count in skipped.items():
                skipped_total[reason] = skipped_total.get(reason, 0) + count
        # 役割の指定がない学習者は推測せず、エラーにする。
        all_ids = sorted({t["a_id"] for t in trajectories} | {t["b_id"] for t in trajectories})
        missing = [learner for learner in all_ids if learner not in learners]
        if missing:
            raise JointExperienceError("役割が指定されていない学習者があります: " + ", ".join(missing))
        pool = build_shared_pool(trajectories)
        roles = {learner: learners[learner] for learner in all_ids}
        report = compare_modes(pool, roles, args.min_support, args.exploration_share_cap)
    except JointExperienceError as exc:
        print(str(exc), file=sys.stderr)
        return EXIT_INVALID
    written = []
    if args.out_dir is not None:
        try:
            written = write_mode_datasets(pool, roles, args.out_dir, args.min_support, args.exploration_share_cap)
        except JointExperienceError as exc:
            print(str(exc), file=sys.stderr)
            return EXIT_INVALID
        except OSError as exc:
            print(f"学習データを書けませんでした: {args.out_dir}: {exc}", file=sys.stderr)
            return EXIT_READ_ERROR
    output = {
        "games": len(trajectories),
        "skipped": skipped_total,
        "samples": len(pool),
        "report": report,
        "written": written,
    }
    json.dump(output, sys.stdout, ensure_ascii=False, indent=2)
    sys.stdout.write("\n")
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
