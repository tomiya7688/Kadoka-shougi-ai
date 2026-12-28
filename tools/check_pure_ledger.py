"""名前なし Pure AI の判定台帳（#473）を検査する（外部通信なし・標準ライブラリのみ）。

使い方: python3 tools/check_pure_ledger.py [台帳TSV [台帳文書MD]]
終了コード: 0=矛盾なし / 1=矛盾あり。
"""

# モジュール: 台帳TSVの件数・判定値・対応先と、文書の59件一覧との一致を検査するCLI。

import collections
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TSV = os.path.join(ROOT, "doc", "development", "pure_ai_ledger.tsv")
DOC = os.path.join(ROOT, "doc", "development", "PURE_AI_LEDGER.md")
HEADER = ["group", "key", "source", "verdict", "target", "reason"]
GROUPS = {"id353": 353, "research": 75, "add24": 24}
VERDICTS = {"standing", "merged", "named", "preset", "learning", "component", "research", "not_shogi"}
# 353件の台帳に無い、#474〜#489 の個別 Issue を持つ基準個体
REFERENCE_16 = {
    "pure_" + name
    for name in (
        "beam_search flat_monte_carlo decision_tree random_forest gradient_boosting svm knn naive_bayes "
        "best_first_search ssstar simulated_annealing tabu_search cma_es cross_entropy_method "
        "thompson_sampling exp3"
    ).split()
}
STANDING_TOTAL = 59


# {"責務":{"parse":"台帳TSVの本文を行の辞書へ変換する"},
#  "処理":["1行目の列名を確かめる","各行をタブで分けて列名と対応させる"],
#  "引数":{"text":"TSV本文"},"戻り値":{"rows":"列名を鍵にした辞書の一覧"},
#  "エラー":["列名や列数が違う場合は ValueError"]}
def parse(text):
    lines = text.rstrip("\n").split("\n")
    if lines[0].split("\t") != HEADER:
        raise ValueError("列名が違います: " + lines[0])
    rows = []
    for number, line in enumerate(lines[1:], start=2):
        cells = line.split("\t")
        if len(cells) != len(HEADER):
            raise ValueError("%d行目の列数が違います" % number)
        rows.append(dict(zip(HEADER, cells)))
    return rows


# {"責務":{"standing_ids":"重複排除後の常設の基準個体を求める"},
#  "処理":["判定が standing の行の対象を集める","#474〜#489 の16件を加える"],
#  "引数":{"rows":"台帳の行"},"戻り値":{"ids":"識別子の集合"}}
def standing_ids(rows):
    return {row["target"] for row in rows if row["verdict"] == "standing"} | REFERENCE_16


# {"責務":{"check":"台帳の件数と対応関係の矛盾を列挙する"},
#  "処理":["区分ごとの件数と鍵の重複を確かめる","判定値と理由を確かめる",
#    "統合先と基準個体の参照先が実在するか確かめる","常設の総数と文書の一覧の一致を確かめる"],
#  "引数":{"rows":"台帳の行","doc":"台帳文書の本文"},"戻り値":{"errors":"矛盾の説明の一覧。空なら矛盾なし"}}
def check(rows, doc):
    errors = []
    counts = collections.Counter(row["group"] for row in rows)
    if dict(counts) != GROUPS:
        errors.append("区分ごとの件数が違います: %s" % dict(counts))
    keys = collections.Counter((row["group"], row["key"]) for row in rows)
    errors += ["鍵が重複しています: %s %s" % key for key, n in keys.items() if n > 1]
    standing = standing_ids(rows)
    ledger_ids = {row["key"] for row in rows if row["group"] == "id353"}
    for row in rows:
        name, verdict, target = row["key"], row["verdict"], row["target"]
        if verdict not in VERDICTS:
            errors.append("未知の判定です: %s %s" % (name, verdict))
        if not row["reason"]:
            errors.append("理由がありません: " + name)
        if verdict == "merged" and (target not in ledger_ids or target == name):
            errors.append("統合先が台帳にありません: %s -> %s" % (name, target))
        if verdict in ("preset", "learning") and target not in standing:
            errors.append("対象が常設の個体ではありません: %s -> %s" % (name, target))
        if verdict == "named" and not re.fullmatch(r"#\d+", target):
            errors.append("代表の Issue 番号がありません: " + name)
        if verdict in ("component", "research") and not (target in standing or re.fullmatch(r"#\d+", target)):
            errors.append("対象がありません: %s -> %s" % (name, target))
        if verdict == "standing" and row["group"] == "id353" and target != name:
            errors.append("常設の行の対象が自分ではありません: " + name)
    if len(standing) != STANDING_TOTAL:
        errors.append("常設の総数が違います: %d" % len(standing))
    listed = re.findall(r"^\| `(pure_\w+)`\s*\|", doc, re.M)
    if len(listed) != len(set(listed)) or set(listed) != standing:
        errors.append("文書の一覧と台帳の常設個体が一致しません: %s" % sorted(set(listed) ^ standing))
    return errors


# {"責務":{"main":"台帳と文書を読み、検査結果を表示する"},
#  "処理":["引数があればそのパスを使う","読み込みと検査を行う","矛盾を1行ずつ表示する"],
#  "引数":{"argv":"台帳TSVと台帳文書のパス（省略可）"},"戻り値":{"code":"0=矛盾なし、1=矛盾あり"}}
def main(argv):
    tsv = argv[0] if len(argv) > 0 else TSV
    doc = argv[1] if len(argv) > 1 else DOC
    try:
        with open(tsv, encoding="utf-8") as stream:
            rows = parse(stream.read())
        with open(doc, encoding="utf-8") as stream:
            errors = check(rows, stream.read())
    except (OSError, ValueError) as error:
        errors = [str(error)]
    for error in errors:
        print("ERROR: " + error)
    if not errors:
        print("OK: 452項目、常設59件")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
