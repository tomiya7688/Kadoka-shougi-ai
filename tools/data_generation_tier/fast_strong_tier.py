#!/usr/bin/env python3
"""データ生成リーグの高速強豪層（#549）の参加者設定を検査し、対局の組み方・予算の照合・Pareto frontier を求める CLI。

対局結果で振る舞いや数値を自動で変えません。採用は、この CLI の出力を見た人が決めます。
"""

from __future__ import annotations

import argparse
import json
import math
import sys
from pathlib import Path

# 高速強豪層の手法（#549 の候補）。
METHODS = (
    "incremental_handcrafted_pvs",  # 差分更新の手作り評価＋反復 PVS・TT・SEE・qsearch
    "light_nnue_search",  # 軽量 NNUE＋探索
    "light_policy_value_search",  # 軽量 Policy/Value＋少数探索
    "mate_endgame_assisted_search",  # 高速な詰み・寄せ補助付き探索
)
# 学習済みの版（model_version）が必要な手法。
MODEL_METHODS = frozenset({"light_nnue_search", "light_policy_value_search"})
# 1 手あたりの CPU 時間の候補（ms）。#549 仮の値、実測で決定
TIME_BUDGETS_MS = (1, 5, 20)
# 参加者の所属。strong は高速強豪層、existing は既存60体、weak は弱い個体。
TIERS = ("strong", "existing", "weak")
# 状態。planned は対局に組まない候補、ready は実装と版が揃い対局に組める参加者。
STATUSES = ("planned", "ready")
# 参加者設定の必須項目。
REQUIRED_KEYS = (
    "participant_id",
    "tier",
    "method",
    "status",
    "cpu_ms_per_move",
    "node_budget",
    "memory_limit_mb",
    "uses_external_engine",
    "engine_version",
    "model_version",
)
# 対局の組み方の別 quota。同じ組み方の中だけで対局数を数える。
GROUPS = ("strong_vs_strong", "strong_vs_existing", "weak_vs_weak")
# 所属の組（並べ替え後）から quota の名前への対応。ここに無い組は対局に組まない。
GROUP_BY_TIERS = {
    ("strong", "strong"): "strong_vs_strong",
    ("existing", "strong"): "strong_vs_existing",
    ("weak", "weak"): "weak_vs_weak",
}


# {
#   "責務": {"_is_int": "値が bool を除く整数か判定する"},
#   "処理": ["bool を除外して int か調べる"],
#   "引数": {"value": "判定する値"},
#   "戻り値": {"is_int": "整数なら True"},
#   "エラー": {}
# }
def _is_int(value) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


# {
#   "責務": {"_is_non_empty_str": "値が空でない文字列か判定する"},
#   "処理": ["文字列か調べる", "空白だけでないか調べる"],
#   "引数": {"value": "判定する値"},
#   "戻り値": {"ok": "空でない文字列なら True"},
#   "エラー": {}
# }
def _is_non_empty_str(value) -> bool:
    return isinstance(value, str) and value.strip() != ""


# {
#   "責務": {"_check_entry": "1 件の参加者設定の項目と値を検査する"},
#   "処理": ["必須の項目の有無を見る", "値の型と範囲を見る", "ready の必須項目を見る", "外部エンジンへの委譲が無いかを見る"],
#   "引数": {"entry": "参加者設定の dict", "label": "エラー文に付ける位置の表示"},
#   "戻り値": {"errors": "問題の説明の一覧（問題が無ければ空）"},
#   "エラー": {}
# }
def _check_entry(entry: dict, label: str) -> list[str]:
    missing = [key for key in REQUIRED_KEYS if key not in entry]
    if missing:
        return [f"{label}: 必須の項目がありません: {', '.join(missing)}"]
    errors: list[str] = []
    if not _is_non_empty_str(entry["participant_id"]):
        errors.append(f"{label}: participant_id は空でない文字列にしてください")
    if entry["tier"] not in TIERS:
        errors.append(f"{label}: tier は {TIERS} のいずれかにしてください")
    if entry["method"] not in METHODS:
        errors.append(f"{label}: method は {METHODS} のいずれかにしてください")
    if entry["status"] not in STATUSES:
        errors.append(f"{label}: status は {STATUSES} のいずれかにしてください")
    cpu = entry["cpu_ms_per_move"]
    if not _is_int(cpu) or cpu not in TIME_BUDGETS_MS:
        errors.append(f"{label}: cpu_ms_per_move は {TIME_BUDGETS_MS} のいずれかにしてください")
    for key in ("node_budget", "memory_limit_mb"):
        if not _is_int(entry[key]) or entry[key] <= 0:
            errors.append(f"{label}: {key} は 1 以上の整数にしてください")
    # 重い外部エンジンへの委譲は標準にしないため、true は受け付けない。
    if entry["uses_external_engine"] is not False:
        errors.append(f"{label}: uses_external_engine は false にしてください")
    for key in ("engine_version", "model_version"):
        value = entry[key]
        if value is not None and not _is_non_empty_str(value):
            errors.append(f"{label}: {key} は null か空でない文字列にしてください")
    # 版が無い参加者は対局に組めないため、ready の時だけ版を要求する。
    if entry["status"] == "ready":
        if not _is_non_empty_str(entry["engine_version"]):
            errors.append(f"{label}: ready の参加者は engine_version が必要です")
        if entry["method"] in MODEL_METHODS and not _is_non_empty_str(entry["model_version"]):
            errors.append(f"{label}: 学習済みの版を使う手法は ready の時に model_version が必要です")
    return errors


# {
#   "責務": {"validate_catalog": "参加者設定の一覧を検査し、問題を全部集める"},
#   "処理": ["配列か調べる", "各参加者を _check_entry で検査する", "participant_id の重複を見る"],
#   "引数": {"entries": "参加者設定の一覧（JSON の配列を読んだもの）"},
#   "戻り値": {"errors": "問題の説明の一覧（問題が無ければ空）"},
#   "エラー": {}
# }
def validate_catalog(entries) -> list[str]:
    if not isinstance(entries, list):
        return ["参加者設定は配列で書いてください"]
    errors: list[str] = []
    seen: set[str] = set()
    for index, entry in enumerate(entries):
        label = f"#{index}"
        if not isinstance(entry, dict):
            errors.append(f"{label}: 参加者は object で書いてください")
            continue
        errors.extend(_check_entry(entry, label))
        pid = entry.get("participant_id")
        if _is_non_empty_str(pid):
            if pid in seen:
                errors.append(f"{label}: participant_id が重複しています: {pid}")
            seen.add(pid)
    return errors


# {
#   "責務": {"load_catalog": "JSON ファイルを読む（参加者設定の一覧と、実測・効率の記録に使う）"},
#   "処理": ["ファイルを UTF-8 で読む", "JSON として解釈する"],
#   "引数": {"path": "参加者設定の JSON ファイルのパス"},
#   "戻り値": {"entries": "読み込んだ一覧（検査はしない）"},
#   "エラー": {"OSError": "読めないとき", "json.JSONDecodeError": "JSON として壊れているとき"}
# }
def load_catalog(path: Path):
    return json.loads(path.read_text(encoding="utf-8"))


# {
#   "責務": {"pair_group": "2 参加者の所属から、対局の組み方の quota 名を決める"},
#   "処理": ["所属の組を並べ替える", "対応表を引く"],
#   "引数": {"tier_a": "一方の所属", "tier_b": "他方の所属"},
#   "戻り値": {"group": "quota 名。対局に組まない組なら None"},
#   "エラー": {}
# }
def pair_group(tier_a: str, tier_b: str) -> str | None:
    return GROUP_BY_TIERS.get(tuple(sorted((tier_a, tier_b))))


# {
#   "責務": {"build_quota_plan": "ready の参加者から、所属の組ごとの対局の組み方と quota を作る"},
#   "処理": ["games_per_pair が 2 以上の偶数か検査する（先後ペア）", "一覧を検査する", "ready を participant_id 順に並べる", "対局に組む組だけ先後同数で割り当てる", "quota 名ごとの合計を数える"],
#   "引数": {"entries": "参加者設定の一覧", "games_per_pair": "1 組あたりの対局数（偶数）"},
#   "戻り値": {"plan": "pairs（組の一覧）と group_totals（quota 名ごとの合計）を持つ dict"},
#   "エラー": {"ValueError": "games_per_pair が不正、または一覧に問題があるとき"}
# }
def build_quota_plan(entries, games_per_pair: int) -> dict:
    if not _is_int(games_per_pair) or games_per_pair <= 0 or games_per_pair % 2 != 0:
        raise ValueError("games_per_pair は 2 以上の偶数の整数で指定してください（先後ペアのため）")
    errors = validate_catalog(entries)
    if errors:
        raise ValueError("; ".join(errors))
    ready = sorted(
        (entry for entry in entries if entry["status"] == "ready"),
        key=lambda entry: entry["participant_id"],
    )
    half = games_per_pair // 2
    pairs = []
    totals = {group: 0 for group in GROUPS}
    for index, first in enumerate(ready):
        for second in ready[index + 1 :]:
            group = pair_group(first["tier"], second["tier"])
            if group is None:
                continue
            pairs.append(
                {
                    "group": group,
                    "a": first["participant_id"],
                    "b": second["participant_id"],
                    "games": games_per_pair,
                    "a_first": half,
                    "b_first": half,
                }
            )
            totals[group] += games_per_pair
    return {"pairs": pairs, "group_totals": totals}


# {
#   "責務": {"measure_efficiency": "棋譜数と有用な非重複局面数を、CPU 秒あたりの効率に直す"},
#   "処理": ["CPU 秒が有限の正の数か検査する", "件数が 0 以上の整数か検査する", "件数を CPU 秒で割る"],
#   "引数": {"game_count": "棋譜の件数", "useful_position_count": "有用な非重複局面の件数", "cpu_seconds": "消費した CPU 秒"},
#   "戻り値": {"efficiency": "kifu_per_cpu_second と useful_positions_per_cpu_second を持つ dict"},
#   "エラー": {"ValueError": "CPU 秒が 0 以下・有限でない、または件数が不正なとき"}
# }
def measure_efficiency(game_count: int, useful_position_count: int, cpu_seconds: float) -> dict:
    if not isinstance(cpu_seconds, (int, float)) or isinstance(cpu_seconds, bool):
        raise ValueError("cpu_seconds は数で指定してください")
    if not math.isfinite(cpu_seconds) or cpu_seconds <= 0:
        raise ValueError("cpu_seconds は 0 より大きい有限の数にしてください")
    for name, count in (("game_count", game_count), ("useful_position_count", useful_position_count)):
        if not _is_int(count) or count < 0:
            raise ValueError(f"{name} は 0 以上の整数にしてください")
    return {
        "kifu_per_cpu_second": game_count / cpu_seconds,
        "useful_positions_per_cpu_second": useful_position_count / cpu_seconds,
    }


# {
#   "責務": {"count_unique_useful_positions": "有用と判定済みの局面キーを重複無しで数える"},
#   "処理": ["各キーが空でない文字列か検査する", "集合にして件数を数える"],
#   "引数": {"position_keys": "有用と判定済みの局面キーの列（呼び出し側で有用性を判定済み）"},
#   "戻り値": {"count": "重複を除いた件数"},
#   "エラー": {"ValueError": "キーが空でない文字列でないとき"}
# }
def count_unique_useful_positions(position_keys) -> int:
    keys = set()
    for key in position_keys:
        if not _is_non_empty_str(key):
            raise ValueError("局面キーは空でない文字列にしてください")
        keys.add(key)
    return len(keys)


# {
#   "責務": {"check_run_record": "1 参加者の実測を、設定された CPU・ノード・メモリの予算と照合する"},
#   "処理": ["実測値が有限の 0 以上の数か検査する", "CPU 時間・ノード数・メモリを予算と比べる", "超えた項目を説明にする"],
#   "引数": {"entry": "検査済みの参加者設定", "measured_cpu_ms": "1 手あたりの実測 CPU 時間（ms）", "measured_nodes": "1 手あたりの実測ノード数", "measured_memory_mb": "実測メモリ（MB）"},
#   "戻り値": {"violations": "超過の説明の一覧（予算内なら空）"},
#   "エラー": {"ValueError": "実測値が数として不正なとき"}
# }
def check_run_record(entry: dict, measured_cpu_ms, measured_nodes, measured_memory_mb) -> list[str]:
    measured = {
        "measured_cpu_ms": measured_cpu_ms,
        "measured_nodes": measured_nodes,
        "measured_memory_mb": measured_memory_mb,
    }
    for name, value in measured.items():
        if not isinstance(value, (int, float)) or isinstance(value, bool) or not math.isfinite(value) or value < 0:
            raise ValueError(f"{name} は 0 以上の有限の数にしてください")
    violations: list[str] = []
    if measured_cpu_ms > entry["cpu_ms_per_move"]:
        violations.append(f"CPU 時間が予算 {entry['cpu_ms_per_move']} ms を超えています")
    if measured_nodes > entry["node_budget"]:
        violations.append(f"ノード数が予算 {entry['node_budget']} を超えています")
    if measured_memory_mb > entry["memory_limit_mb"]:
        violations.append(f"メモリが上限 {entry['memory_limit_mb']} MB を超えています")
    return violations


# {
#   "責務": {"_dominates": "候補 q が候補 p を支配するか判定する"},
#   "処理": ["全指標で q が p 以上か調べる", "1 つでも q が p より大きいか調べる"],
#   "引数": {"q": "支配する側の候補", "p": "支配される側の候補", "maximize": "大きいほど良い指標名の列"},
#   "戻り値": {"dominates": "q が p を支配するなら True"},
#   "エラー": {}
# }
def _dominates(q: dict, p: dict, maximize) -> bool:
    at_least = all(q[key] >= p[key] for key in maximize)
    strictly = any(q[key] > p[key] for key in maximize)
    return at_least and strictly


# {
#   "責務": {"pareto_frontier": "全指標で大きいほど良いとして、他に支配されない候補を残す"},
#   "処理": ["指標名が空でないか検査する", "各候補の指標が有限の数か検査する", "支配されない候補を入力の順で残す"],
#   "引数": {"points": "候補 dict の列", "maximize": "大きいほど良い指標名の列（1 つ以上）"},
#   "戻り値": {"frontier": "支配されない候補の列（入力の順）"},
#   "エラー": {"ValueError": "指標名が無い、または指標の値が有限の数でないとき"}
# }
def pareto_frontier(points, maximize) -> list[dict]:
    maximize = tuple(maximize)
    if not maximize:
        raise ValueError("指標を 1 つ以上指定してください")
    for point in points:
        for key in maximize:
            value = point.get(key)
            if not isinstance(value, (int, float)) or isinstance(value, bool) or not math.isfinite(value):
                raise ValueError(f"指標 {key} は有限の数にしてください")
    return [
        point
        for point in points
        if not any(_dominates(other, point, maximize) for other in points if other is not point)
    ]


# {
#   "責務": {"check_run_file": "1 参加者の実測記録を、同じ participant_id の ready 参加者の予算と照合する"},
#   "処理": ["記録の項目を見る", "participant_id に一致する参加者を一覧から 1 件探す", "ready でなければ拒否する", "check_run_record で予算と照合する"],
#   "引数": {"entries": "検査済みの参加者設定の一覧", "record": "participant_id と measured_cpu_ms・measured_nodes・measured_memory_mb を持つ dict"},
#   "戻り値": {"violations": "超過の説明の一覧（予算内なら空）"},
#   "エラー": {"ValueError": "記録の項目が不足・不正、参加者が 1 件でない、または ready でないとき"}
# }
def check_run_file(entries, record) -> list[str]:
    if not isinstance(record, dict):
        raise ValueError("実測記録は object で書いてください")
    required = ("participant_id", "measured_cpu_ms", "measured_nodes", "measured_memory_mb")
    missing = [key for key in required if key not in record]
    if missing:
        raise ValueError(f"実測記録に必須の項目がありません: {', '.join(missing)}")
    matches = [entry for entry in entries if entry["participant_id"] == record["participant_id"]]
    if len(matches) != 1:
        raise ValueError(f"参加者が一覧に 1 件だけ無いため照合できません: {record['participant_id']}")
    if matches[0]["status"] != "ready":
        raise ValueError(f"planned の参加者は実測を照合しません: {record['participant_id']}")
    return check_run_record(
        matches[0],
        record["measured_cpu_ms"],
        record["measured_nodes"],
        record["measured_memory_mb"],
    )


# {
#   "責務": {"efficiency_from_record": "実測記録の棋譜数・有用局面キー・CPU 秒から、CPU 秒あたりの効率を求める"},
#   "処理": ["記録の項目を見る", "useful_position_keys が配列か調べる", "count_unique_useful_positions で重複を除いて数える", "measure_efficiency で CPU 秒あたりに直す"],
#   "引数": {"record": "game_count・cpu_seconds・useful_position_keys を持つ dict"},
#   "戻り値": {"efficiency": "measure_efficiency の結果と useful_position_count を持つ dict"},
#   "エラー": {"ValueError": "記録の項目が不足・不正なとき"}
# }
def efficiency_from_record(record) -> dict:
    if not isinstance(record, dict):
        raise ValueError("効率の記録は object で書いてください")
    missing = [key for key in ("game_count", "cpu_seconds", "useful_position_keys") if key not in record]
    if missing:
        raise ValueError(f"効率の記録に必須の項目がありません: {', '.join(missing)}")
    keys = record["useful_position_keys"]
    if not isinstance(keys, list):
        raise ValueError("useful_position_keys は配列で書いてください")
    unique = count_unique_useful_positions(keys)
    result = measure_efficiency(record["game_count"], unique, record["cpu_seconds"])
    result["useful_position_count"] = unique
    return result


# {
#   "責務": {"print_json": "値を整形した JSON として標準出力に書く"},
#   "処理": ["日本語をそのまま残して整形する", "標準出力に 1 回書く"],
#   "引数": {"value": "出力する JSON にできる値"},
#   "戻り値": {},
#   "エラー": {}
# }
def print_json(value) -> None:
    print(json.dumps(value, ensure_ascii=False, indent=2))


# {
#   "責務": {"main": "参加者設定の検査、対局の組み方、実測の予算照合、効率、Pareto frontier を CLI として実行する"},
#   "処理": ["引数を読む", "efficiency と pareto は記録の JSON を読んで結果を出す", "それ以外は参加者設定を読む（失敗は終了コード 2）", "validate は検査結果を出す", "plan は quota の計画を JSON で出す", "check-run は実測を予算と照合する"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "0 は成功、1 は検査・計画・照合・計算の失敗（予算超過を含む）、2 は読み込みの失敗"},
#   "エラー": {}
# }
def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description="データ生成リーグの高速強豪層（#549）の参加者設定を検査します。")
    commands = parser.add_subparsers(dest="command", required=True)
    validate_parser = commands.add_parser("validate", help="参加者設定を検査します")
    validate_parser.add_argument("catalog", type=Path, help="参加者設定の JSON ファイル")
    plan_parser = commands.add_parser("plan", help="対局の組み方と quota を JSON で出します")
    plan_parser.add_argument("catalog", type=Path, help="参加者設定の JSON ファイル")
    plan_parser.add_argument("--games-per-pair", type=int, required=True, help="1 組あたりの対局数（偶数）")
    run_parser = commands.add_parser("check-run", help="1 参加者の実測を予算と照合します")
    run_parser.add_argument("catalog", type=Path, help="参加者設定の JSON ファイル")
    run_parser.add_argument("record", type=Path, help="実測記録の JSON ファイル（object）")
    efficiency_parser = commands.add_parser("efficiency", help="棋譜数と有用局面の効率を CPU 秒あたりで出します")
    efficiency_parser.add_argument("record", type=Path, help="効率の記録の JSON ファイル（object）")
    pareto_parser = commands.add_parser("pareto", help="支配されない候補を求めます")
    pareto_parser.add_argument("points", type=Path, help="候補の JSON ファイル（object の配列）")
    pareto_parser.add_argument("--maximize", required=True, help="大きいほど良い指標名（カンマ区切り）")
    args = parser.parse_args(argv)

    if args.command in ("efficiency", "pareto"):
        try:
            data = load_catalog(args.points if args.command == "pareto" else args.record)
        except (OSError, json.JSONDecodeError) as error:
            print(f"記録を読めません: {error}", file=sys.stderr)
            return 2
        if args.command == "efficiency":
            try:
                print_json(efficiency_from_record(data))
            except ValueError as error:
                print(error, file=sys.stderr)
                return 1
            return 0
        if not isinstance(data, list) or not all(isinstance(point, dict) for point in data):
            print("候補は object の配列で書いてください", file=sys.stderr)
            return 1
        metrics = tuple(name.strip() for name in args.maximize.split(",") if name.strip())
        try:
            print_json(pareto_frontier(data, metrics))
        except ValueError as error:
            print(error, file=sys.stderr)
            return 1
        return 0

    try:
        entries = load_catalog(args.catalog)
    except (OSError, json.JSONDecodeError) as error:
        print(f"参加者設定を読めません: {error}", file=sys.stderr)
        return 2
    if args.command == "validate":
        errors = validate_catalog(entries)
        if errors:
            for error in errors:
                print(error, file=sys.stderr)
            return 1
        print(f"検査成功: {len(entries)} 件")
        return 0
    if args.command == "check-run":
        errors = validate_catalog(entries)
        if errors:
            for error in errors:
                print(error, file=sys.stderr)
            return 1
        try:
            record = load_catalog(args.record)
        except (OSError, json.JSONDecodeError) as error:
            print(f"実測記録を読めません: {error}", file=sys.stderr)
            return 2
        try:
            violations = check_run_file(entries, record)
        except ValueError as error:
            print(error, file=sys.stderr)
            return 1
        if violations:
            for violation in violations:
                print(violation, file=sys.stderr)
            return 1
        print(f"予算内: {record['participant_id']}")
        return 0
    try:
        plan = build_quota_plan(entries, args.games_per_pair)
    except ValueError as error:
        print(error, file=sys.stderr)
        return 1
    print_json(plan)
    return 0


if __name__ == "__main__":
    sys.exit(main())
