#!/usr/bin/env python3
"""全公式AIの接続計画（plans.tsv）から設計ページと学習プロファイルを作る CLI（Issue #498）。"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PLANS_PATH = Path(__file__).resolve().parent / "plans.tsv"
DOC_PATH = ROOT / "doc" / "development" / "AI_CONNECTION_PLANS.md"
COLUMNS = ("no", "name", "issue", "family", "cls", "layer", "history",
           "learner", "metric", "module", "relation", "fixture")
CLASS_NAMES = {"E": "Engine 派生", "X": "USI 外部 adapter", "P": "候補拒否 adapter"}
LAYER_NAMES = {"r": "raw", "i": "integrated", "f": "full"}
METRIC_ALIASES = {"W": "win_rate", "D": "dangerous_move_rate", "T": "time_forfeit_rate"}
DATA_SOURCES = {
    "supervised": "出所を記録した教師データと自己対局（対局単位で分割）",
    "imitation": "棋力帯ごとに分離した人間棋譜",
    "selfplay": "自己対局とリーグ対局（外部棋譜は別 provenance）",
    "rl": "対局の結果と報酬（自己対局とリーグ対局）",
    "evolution": "固定した相手群との対局結果（fitness）",
    "online": "対局中に観測した遷移と拒否の記録",
    "meta": "課題ごとの support と query の局面",
}
INTRO = """# 全公式AIの接続計画（照合・Engine接続・登録・fixture・学習プロファイル）

- 目的: 名前付きAI、名前なし手法単体AI、追加の名前付き候補の接続計画を、1体ずつ定めます。
- 状態: 下書き（全体未承認）
- 最終確認日: 2026-12-28

> **本ページは日本語正本（canonical document）です。** 親ページは [全公式AIの実装接続仕様と設計欠落レビュー](AI_IMPLEMENTATION_CONNECTION_REVIEW.md) です。表は `tools/ai_connection_plans/plans.tsv` から生成します。直接編集せず、TSV を直して `python3 tools/ai_connection_plans/ai_connection_plans.py --write` を実行します。

## 要約

{total} 体の接続計画です。内訳は、第1次リーグの名前付き103体、名前なし手法単体59体、名簿に無い名前付き候補3体です。本ページの内容は提案であり、実装・テスト完了を意味しません。承認は主担当が行います。fixture と固有指標は、各 Issue 本文の目的の節と、名前なしの着手仕様を基に定めました。本文全体との突き合わせは、各 AI の欠落リストを作る時に行います。

## 1. 照合の結果（個別設計・重複・対象外）

| 区分 | 対象 | 扱い |
| --- | --- | --- |
| 名前付き（第1次） | 103体 | 各 Issue が個別設計です。Shougi man は #361 の1 Issue に4体、湯のみコウモリは #57 と #58 で1体です。 |
| 名前なし | 59体 | 16体は [個別設計](PURE_REFERENCE_AI_DESIGN.md)、43体は [43候補の実装着手仕様](PURE_43_CANDIDATE_SPEC.md) が個別設計です。設計の無い候補は0体です。 |
| 追加の名前付き候補 | #354、#503、#504 | 名簿に無いため、163〜165 行に追加します。名簿への反映は主担当が判断します。 |
| 重複（実装を共有） | `pure_random_avoid` と #207、`pure_median_score_random` と #354、`pure_uniform_random` と #207 の R0 | 実装は1つにし、preset の hash で個体を分けます。別々に実装する案は、同じ抽出器が2つになるため採りません。 |
| 対象外（第1次リーグ） | #550〜#559 | 第2回リーグ候補です。第1次の接続計画には含めません。 |
| 対象外（部品・技法） | #208〜#214、#219〜#293、#302、#317、#328、#332、#352、#383 | 共通部品、技法、分類の Issue です。単独の対局個体は、名前付き各 Issue と #473 の台帳で数えます。 |
| 対象外（識別子） | `pure_annealing_engine` などの18件 | engine・test・match の名前であり、候補の識別子ではありません。 |

## 2. 接続の共通計画

- **Engine**: 「Engine 派生」は `Engine` を継承します。新規の置き場所は、表の「置き場所」が `-` の時は `tools/<family>/` です。「USI 外部 adapter」は、言語が固定された本体を外部 process にします（C++ へ移植する案は、固有目的を変えるため採りません）。「候補拒否 adapter」は、違法手の提案を拒否して再試行する既存の対局側の規約を使います（合法手へ置き換える案は、人格を変えるため採りません）。
- **状態**: 1つの Engine instance は1局だけに使い、対局の開始は instance の生成で表します。共通の開始通知を追加する案は、別 Issue の承認が要るため採りません。
- **履歴**: 「要」の AI は `search(const SearchRequest&)` を override し、`history_aware()` を true にします。千日手を判定する勝利志向の AI は「要」です。
- **予算停止**: 予算の開始前に合法な fallback を1手確保し、`SearchLimits` の超過前に最良の手を返します。
- **データ形式**: 学習データは共通の TrainingRecord schema を使い、固有の値は trace に分けます。非学習型は学習データを持ちません。
- **登録**: `family` は表の値です。`kind` は、外部 process が `external`、学習型が `experimental`、他が `classical` です。`model_id` は、非学習型が `builtin.<family>`（version は `v1`）、学習型が固定 checkpoint の ID です。`search_config_hash`、`orchestrator_config_hash`、`time_control_config_hash` は、正規化した設定の SHA-256 です。単独の AI の orchestrator 設定は `{{"orchestrator":"none"}}` にします。空の `model_id` は Registry が拒否するため採りません。
- **層**: `raw` は探索の無い直接出力、`integrated` は探索や部品の合成、`full` は定跡や時間管理を含む公式AIの完成形です。

## 3. 学習プロファイルの規則

学習型は、[学習プロファイル](../training/LEARNING_PROFILE_V1.md) の項目を `python3 tools/ai_connection_plans/ai_connection_plans.py --profile <family>` で出力します。比較相手は、同じ AI の未学習版と同系の基準個体です。`min_gain` 0 と `min_games` 100 は仮の値です（#498）。非学習型には学習を強制しません。固有指標を勝率に置き換える案は、固有目的を失うため採りません。固有指標は、現行の採用判定が未対応のため、N-1 の完了まで学習の更新を採用しません。
"""
SEPARATE_ISSUES = """
## 7. 別 Issue に分離する共通機能（起票案）

GitHub への起票は主担当が行います。番号が付いたら、この表を更新します。

| 番号 | 起票する題名案 | 範囲と完了条件 | 依存する AI |
| --- | --- | --- | --- |
| N-1 | 採用判定に AI 固有の指標を追加する | `adoption_gate.METRICS` に指標の定義・向き・計測入力を追加し、未定義の指標は拒否を維持します。 | 表6で指標が win_rate、dangerous_move_rate、time_forfeit_rate 以外の AI |
| N-2 | 違法手の拒否と再試行の Player 境界を定める | 拒否の通知と再試行の契約、試行回数の扱い（#548）、canonical 局面が不変である試験を定めます。 | 6、7、20、102 |
| N-3 | 探索の中断と実行 context（seed）の共通口を定める | `SearchResult` を変えずに、中断と seed の渡し方を定めます（K-04）。 | 予算停止を持つ全 AI |
| N-4 | 予算前の合法 fallback の共通関数を用意する | 合法手があれば必ず1手を返し、無ければ終局の action を返す試験を付けます（K-05）。 | 全 AI |
| N-5 | 接続計画から Participant を作る登録 helper を作る | 第2章の登録規則で Participant を作り、ID が再現する試験を付けます（K-07）。 | 全 AI |

K-01（リーグ対局の時間切れ修正、駒損と玉の安全度のコマンド）は、[AI 構築キュー](AI_BUILD_QUEUE.md) の共通部分で管理します。
"""


# {
#   "責務": {"load_plans": "TSV の接続計画を読み、列名つきの行の一覧にする"},
#   "処理": ["コメント行と空行を除く", "TAB で分け、列数が違えば失敗にする"],
#   "引数": {"path": "TSV のパス"},
#   "戻り値": {"rows": "列名をキーにした辞書の一覧"},
#   "エラー": {"ValueError": "列数が一致しない行があるとき"}
# }
def load_plans(path: Path = PLANS_PATH) -> list[dict[str, str]]:
    rows = []
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("#"):
            continue
        values = line.split("\t")
        if len(values) != len(COLUMNS):
            raise ValueError(f"列数が違います: {line}")
        rows.append(dict(zip(COLUMNS, values)))
    return rows


# {
#   "責務": {"metric_name": "指標の略号を正式名にする"},
#   "処理": ["略号なら置き換え、他はそのまま返す"],
#   "引数": {"code": "TSV の metric 列"},
#   "戻り値": {"name": "指標名"}
# }
def metric_name(code: str) -> str:
    return METRIC_ALIASES.get(code, code)


# {
#   "責務": {"participant_kind": "接続方式と学習の有無から登録の kind を決める"},
#   "処理": ["外部 process は external", "学習型は experimental", "他は classical"],
#   "引数": {"row": "接続計画の1行"},
#   "戻り値": {"kind": "kind の名前"}
# }
def participant_kind(row: dict[str, str]) -> str:
    if row["cls"] == "X":
        return "external"
    return "classical" if row["learner"] == "none" else "experimental"


# {
#   "責務": {"learning_profile": "学習型の1行から学習プロファイルの辞書を作る"},
#   "処理": ["非学習型は None を返す", "固有指標と比較条件とデータ出所を埋める"],
#   "引数": {"row": "接続計画の1行"},
#   "戻り値": {"profile": "LEARNING_PROFILE_V1 の辞書、非学習型は None"},
#   "補足": ["min_gain と min_games は仮の値 (#498)"]
# }
def learning_profile(row: dict[str, str]) -> dict | None:
    if row["learner"] == "none":
        return None
    metric = metric_name(row["metric"])
    return {
        "ai_id": row["family"],
        "purpose": f"{row['name']}（{row['issue']}）の固有目的を {metric} で測る",
        "target_metric": metric,
        "comparison": {
            "opponents": ["同じ AI の未学習版", "同系の基準個体"],
            "conditions": "先後ペア・同一時間制御・同一局数",
        },
        "adoption": {"metric": metric, "min_gain": 0, "min_games": 100},  # 仮の値 (#498)
        "data": {"source": DATA_SOURCES[row["learner"]], "holdout": "学習に使わない対局の局面"},
        "learner": {"kind": row["learner"]},
    }


# {
#   "責務": {"table": "Markdown の表を作る"},
#   "処理": ["見出し行、区切り行、本体の順に並べる"],
#   "引数": {"header": "列名の一覧", "body": "行ごとの値の一覧"},
#   "戻り値": {"text": "表の文字列"}
# }
def table(header: list[str], body: list[list[str]]) -> str:
    lines = [header, ["---"] * len(header), *body]
    return "".join("| " + " | ".join(line) + " |\n" for line in lines)


# {
#   "責務": {"render": "接続計画の行から設計ページの本文を作る"},
#   "処理": ["前文と共通規則を置く", "照合、接続、fixture と学習の表を順に作る", "起票案を置く"],
#   "引数": {"rows": "接続計画の行の一覧"},
#   "戻り値": {"text": "Markdown の本文（整形前）"}
# }
def render(rows: list[dict[str, str]]) -> str:
    parts = [INTRO.format(total=len(rows))]
    parts.append("\n## 4. 個体の照合と置き場所\n\n" + table(
        ["No", "AI", "Issue", "重複・関係", "置き場所・再利用・依存"],
        [[r["no"], r["name"], r["issue"], r["relation"], r["module"]] for r in rows]))
    parts.append("\n## 5. Engine 接続と participant 登録\n\n" + table(
        ["No", "family", "接続", "kind", "layer", "履歴"],
        [[r["no"], f"`{r['family']}`", CLASS_NAMES[r["cls"]], participant_kind(r),
          LAYER_NAMES[r["layer"]], "要" if r["history"] == "y" else "不要"] for r in rows]))
    parts.append("\n## 6. 固有 fixture と学習プロファイル\n\n" + table(
        ["No", "固有目的の fixture（期待する結果）", "学習器", "目的指標"],
        [[r["no"], r["fixture"], "なし" if r["learner"] == "none" else r["learner"],
          "-" if r["learner"] == "none" else metric_name(r["metric"])] for r in rows]))
    parts.append(SEPARATE_ISSUES)
    return "".join(parts)


# {
#   "責務": {"cells": "整形の違いを除いて比べるために本文を正規化する"},
#   "処理": ["表の区切り行と空行を除く", "空白とエスケープを除く"],
#   "引数": {"text": "Markdown"},
#   "戻り値": {"lines": "正規化した行の一覧"}
# }
def cells(text: str) -> list[str]:
    result = []
    for line in text.splitlines():
        compact = "".join(line.split()).replace("\\", "")
        if compact and set(compact) - set("|-:"):
            result.append(compact)
    return result


# {
#   "責務": {"main": "ページの生成・差分検査・プロファイル出力を行う"},
#   "処理": ["--write は生成して保存する", "--check は保存済みと比べる", "--profile は1体の JSON を出力する"],
#   "引数": {"argv": "コマンドライン引数"},
#   "戻り値": {"code": "成功は 0、不一致や対象なしは 1"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--write", action="store_true")
    group.add_argument("--check", action="store_true")
    group.add_argument("--profile", metavar="FAMILY")
    args = parser.parse_args(argv)
    rows = load_plans()
    if args.write:
        DOC_PATH.write_text(render(rows), encoding="utf-8", newline="\n")
        return 0
    if args.check:
        if cells(DOC_PATH.read_text(encoding="utf-8")) == cells(render(rows)):
            return 0
        print("ページが plans.tsv と一致しません", file=sys.stderr)
        return 1
    for row in rows:
        profile = learning_profile(row) if row["family"] == args.profile else None
        if profile is not None:
            print(json.dumps(profile, ensure_ascii=False, indent=2))
            return 0
    print(f"学習型の family がありません: {args.profile}", file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main())
