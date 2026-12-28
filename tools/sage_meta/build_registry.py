"""全公式AIカタログ(#205)から賢者メリースライムの受入 registry を作る (#443)。"""

# {"責務":"カタログの全 Issue に経路と判定と理由を付けた TSV を作る","引数":{"--check":"保存済みと一致するかだけを調べる"},"戻り値":"一致または書込成功は0、不一致は1"}
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
OUTPUT = pathlib.Path(__file__).resolve().parent / "registry" / "sage_registry.tsv"
# Issue #443 の本文が経路を名指しした番号
ROUTES = {
    "A": (305, 307, 308, 312, 435, 436),
    "B": (313, 316, 319, 397, 398, 399, 400, 401, 402, 403, 404, 406, 416, 418, 419, 433, 439, 440, 444, 445),
    "C": (203, 216, 310, 441),
}
# この実装で portfolio に接続済みの部品
WIRED = {
    55: "NearBestRandomizer を着手確定に接続",
    56: "InferenceStopPolicy を追加 expert の実行前に接続",
    73: "WeightedFusion を系統間の統合に接続",
    74: "OpeningProvider を prior に接続",
}


# {"責務":"1件の経路と判定と理由を決める","引数":{"number":"Issue番号","category":"カタログの分類","done":"完了済み条件の有無"},"戻り値":"(route, decision, reason)"}
def decide(number: int, category: str, done: bool) -> tuple[str, str, str]:
    route = next((name for name, numbers in ROUTES.items() if number in numbers), "-")
    if number in WIRED:
        return "B", "adopted", WIRED[number]
    if route == "C":
        return route, "hold", "データ供給。合法性と勝利目的を確認し再ラベル後に使う"
    if route != "-":
        note = "接続口はあるが実装の接続が未了" if route == "A" else "shadow 評価と ablation が未実施"
        return route, "hold", note
    if category.startswith("強さ＋"):
        return "C", "hold", "目的が勝利だけでないため着手は正解扱いせず再ラベル素材にする"
    if category.startswith("強さ以外"):
        return "-", "rejected", "勝利を目的としないため実戦 expert にしない"
    if category.startswith("基盤"):
        return "-", "rejected", "着手を出す成果ではない（基盤として利用するだけ）"
    return "A" if done else "-", "hold", "実装ありだが同一条件の評価が未実施" if done else "未実装"


# {"責務":"カタログを読み TSV 本文を作る","引数":{},"戻り値":"TSV 本文"}
def build() -> str:
    rows = {}
    for path in sorted((ROOT / "doc" / "ai_catalog").glob("ISSUES_*.md")):
        blocks = re.split(r"^### #", path.read_text(encoding="utf-8"), flags=re.M)[1:]
        for block in blocks:
            head = re.match(r"(\d+)\s+(.*)", block)
            category = re.search(r"^- 分類[:：]\s*(.+)$", block, re.M)
            number = int(head.group(1))
            route, decision, reason = decide(number, category.group(1) if category else "", "[x]" in block)
            title = head.group(2).strip().replace("\t", " ")
            rows[number] = f"#{number}\t{route}\t{decision}\t{reason}\t{title}"
    # カタログに無い番号でも、#443 が名指しした成果は判定を残す
    for numbers in ROUTES.values():
        for number in numbers:
            if number not in rows:
                route, decision, reason = decide(number, "", False)
                rows[number] = f"#{number}\t{route}\t{decision}\t{reason}\t(カタログ未収載)"
    header = "# build_registry.py が生成する。手で編集しない。列: id route decision reason title\n"
    return header + "".join(rows[number] + "\n" for number in sorted(rows))


if __name__ == "__main__":
    text = build()
    if "--check" in sys.argv:
        sys.exit(0 if OUTPUT.read_text(encoding="utf-8") == text else 1)
    OUTPUT.write_text(text, encoding="utf-8")
