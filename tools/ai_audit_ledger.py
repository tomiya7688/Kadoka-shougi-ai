#!/usr/bin/env python3
"""#505 の監査台帳を、既存の文書から生成して検査する。"""

import argparse
import re
import sys
from pathlib import Path

LEDGER = "doc/development/AI_AUDIT_LEDGER.md"
QUEUE = "doc/development/PURE_TECHNIQUE_AI_QUEUE.md"
DATA_LEAGUE = "doc/development/AI_AUDIT_500_DATA_LEAGUE.md"
PRESET_OVERLAP = "doc/development/AI_AUDIT_302_PRESET_OVERLAP.md"
PURE_AUDIT = "doc/development/AI_AUDIT_473_PURE.md"
AUDIT_HEADING = "## 再監査（#505）"
# 個別 Issue の番号と、監査の節を持つ文書。監査を追加したらここに足す。
ISSUE_AUDITS = {358: "doc/ai/tree/NOT_MINUS_V1.md", 359: "doc/ai/tree/DYNAMIC_MACHINE_V1.md"}
FAMILIES = (
    "material king_safety mobility control tactical balanced "
    "attack defense promotion development drop endgame"
).split()
SPECIALS = (
    "opening_mix opening_break sacrifice counterattack exchange contact_avoid "
    "comeback conversion rare_move disagreement frontier weight_mix"
).split()


# {
#   "責務": "データ生成リーグの60参加者の ID を固定順で作る",
#   "戻り値": "ID の一覧（基本48件の後に特殊12件）"
# }
def data_league_ids():
    basic = [f"dg_{family}_r{r}" for family in FAMILIES for r in range(4)]
    return basic + [f"dg_{name}" for name in SPECIALS]


# {
#   "責務": "構築キューの表から Pure 候補の識別子を取り出す",
#   "引数": { "text": "構築キューの本文" },
#   "戻り値": "出現順の識別子の一覧（重複を含む）"
# }
def pure_candidates(text):
    return re.findall(r"^\|\s*`(pure_[a-z0-9_]+)`", text, re.MULTILINE)


# {
#   "責務": "Pure 監査文書の節の見出しから、監査済みの識別子を取り出す",
#   "引数": { "text": "監査文書の本文" },
#   "戻り値": "出現順の識別子の一覧（重複を含む）"
# }
def audited_pure(text):
    return re.findall(r"^### (pure_[a-z0-9_]+)$", text, re.MULTILINE)


# {
#   "責務": "Issue カタログの本文から Issue の番号、題名、分類を取り出す",
#   "引数": { "text": "カタログ1ファイルの本文" },
#   "戻り値": "(番号, 題名, 分類) の一覧。分類の行が無い節は「不明」"
# }
def catalog_issues(text):
    issues = []
    for block in re.split(r"^(?=### #\d+ )", text, flags=re.MULTILINE):
        head = re.match(r"### #(\d+) (.+)", block)
        if not head:
            continue
        kind = re.search(r"^- 分類: ([^（\n]+)", block, re.MULTILINE)
        issues.append((int(head[1]), head[2].strip(), kind[1].strip() if kind else "不明"))
    return issues


# {
#   "責務": "リポジトリの文書を読み、監査台帳の本文を組み立てる",
#   "引数": { "root": "リポジトリのルート" },
#   "戻り値": "台帳の Markdown 本文",
#   "エラー": "監査の節や参加者の行が無い、候補や監査の節が重複する、監査の節が候補にない場合は ValueError"
# }
def build(root):
    root = Path(root)
    read = lambda rel: (root / rel).read_text(encoding="utf-8")
    for number, rel in ISSUE_AUDITS.items():
        if AUDIT_HEADING not in read(rel):
            raise ValueError(f"監査の節がありません: #{number} {rel}")
    data_doc = read(DATA_LEAGUE)
    ids = data_league_ids()
    missing = [i for i in ids if not re.search(rf"^\|\s*`{i}`\s*\|", data_doc, re.MULTILINE)]
    if missing:
        raise ValueError("監査の行がありません: " + ", ".join(missing))
    read(PRESET_OVERLAP)
    pure = pure_candidates(read(QUEUE))
    if len(pure) != len(set(pure)):
        raise ValueError("Pure 候補が重複しています")
    audited = audited_pure(read(PURE_AUDIT))
    if len(audited) != len(set(audited)) or set(audited) - set(pure):
        raise ValueError("Pure の監査の節が重複するか、候補にありません")
    issues = {}
    for path in sorted((root / "doc/ai_catalog").glob("ISSUES_*.md")):
        for number, title, kind in catalog_issues(path.read_text(encoding="utf-8")):
            issues[number] = (title, kind)
    targets = {n: v for n, v in issues.items() if v[1] != "基盤・ツール"}
    done = sum(1 for n in targets if n in ISSUE_AUDITS)

    out = [
        "# AI 全件再監査の台帳（#505）",
        "",
        "- 目的: [Issue #505](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/505) の対象と、監査済み・未監査を記録します。",
        f"- 状態: 監査中。`python3 tools/ai_audit_ledger.py` で生成します。手で編集しません。",
        "- 最終確認日: 2026-12-28",
        f"- 関連: [データ生成60参加者の監査]({Path(DATA_LEAGUE).name})、[Preset の照合]({Path(PRESET_OVERLAP).name})、[Pure 候補の監査]({Path(PURE_AUDIT).name})",
        "",
        "## 要約",
        "",
        "監査済みは、完成形を #505 の項目で文書に書いた対象です。実装や棋力の検証の完了ではありません。",
        "",
        "| 対象 | 件数 | 監査済み | 未監査 |",
        "| --- | --- | --- | --- |",
        f"| #205 系（カタログの開いている Issue。基盤・ツールを除く） | {len(targets)} | {done} | {len(targets) - done} |",
        f"| Pure / Reference 候補 | {len(pure)} | {len(audited)} | {len(pure) - len(audited)} |",
        f"| #500 データ生成参加者 | {len(ids)} | {len(ids)} | 0 |",
        "| #302 技術 Preset の照合 | 1 | 1 | 0 |",
        "",
        "## 範囲の限界",
        "",
        "- #205 系は [Issue カタログ](../README.md) の開いている Issue が元です。閉鎖した Issue と、カタログ作成後の Issue は入っていません。未監査の扱いです（#505）。",
        "- カタログの分類には、AI の個体でない Issue も含まれます。監査の時に個体かどうかを確認します（#505）。",
        "- 個別 Issue への反映（GitHub への追記）は、まだ行っていません（#505）。",
        "",
        "## Pure / Reference 候補",
        "",
        "| 識別子 | 状態 |",
        "| --- | --- |",
    ]
    out += [f"| `{name}` | {'監査済み' if name in audited else '未監査'} |" for name in pure]
    out += ["", "## #205 系の Issue", "", "| Issue | 分類 | 状態 | 題名 |", "| --- | --- | --- | --- |"]
    for number in sorted(targets):
        title, kind = targets[number]
        state = "監査済み" if number in ISSUE_AUDITS else "未監査"
        safe = title.replace("|", "\\|")
        out.append(f"| #{number} | {kind} | {state} | {safe} |")
    out += ["", "## #500 データ生成参加者", "", "| 参加者 | 状態 |", "| --- | --- |"]
    out += [f"| `{name}` | 監査済み |" for name in ids]
    return "\n".join(out) + "\n"


# {
#   "責務": "台帳の行を、整形の空白に依存しない形にそろえる",
#   "引数": { "text": "Markdown 本文" },
#   "戻り値": "表の余白と区切り線を正規化した行の一覧"
# }
def normalize(text):
    lines = []
    for line in text.splitlines():
        if line.startswith("|"):
            cells = [c.strip() for c in re.split(r"(?<!\\)\|", line)[1:-1]]
            cells = ["---" if re.fullmatch(r"-+", c) else c for c in cells]
            line = "|".join(cells)
        lines.append(line.rstrip())
    return lines


# {
#   "責務": "台帳を書き出すか、--check で最新かを検査する",
#   "引数": { "argv": "コマンドライン引数（--root と --check）" },
#   "戻り値": "成功 0、台帳が古い場合 1",
#   "副作用": "--check が無い場合は台帳を上書きする"
# }
def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", default=Path(__file__).resolve().parents[1])
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args(argv)
    path = Path(args.root) / LEDGER
    text = build(args.root)
    if args.check:
        if not path.exists() or normalize(path.read_text(encoding="utf-8")) != normalize(text):
            print("監査台帳が古いです。python3 tools/ai_audit_ledger.py を実行してください", file=sys.stderr)
            return 1
        return 0
    path.write_text(text, encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
