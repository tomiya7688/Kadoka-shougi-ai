"""開いている非PRのIssueを全件出し、除外する理由を1件ずつ付ける検査。

除外は「実行中の担当」と「開いているPRの対象」だけに限る。枝の有無は除外理由にしない。
引数: 台帳TSV（agent_id, issue, state）。出力: Issue番号、状態、枝の数、除外理由。
"""
import json, re, subprocess, sys

REPO = "tomiya7688/Kadoka-shougi-ai"
ledger = sys.argv[1]
running = set()
with open(ledger, encoding="utf-8") as f:
    for line in f:
        p = line.rstrip("\n").split("\t")
        if len(p) == 3 and p[2] == "running":
            running.add(p[1])

def gh(path):
    return subprocess.run(["gh", "api", path, "--paginate"], capture_output=True, text=True, check=True).stdout

issues = json.loads("[" + gh(f"repos/{REPO}/issues?state=open&per_page=100").replace("][", ",") + "]")
issues = [i for i in issues[0] if "pull_request" not in i] if issues and isinstance(issues[0], list) else [i for i in issues if "pull_request" not in i]
prs = json.loads("[" + gh(f"repos/{REPO}/pulls?state=open&per_page=100").replace("][", ",") + "]")
prs = prs[0] if prs and isinstance(prs[0], list) else prs
pr_text = " ".join((pr.get("title", "") + " " + pr.get("head", {}).get("ref", "")) for pr in prs)
branches = subprocess.run(["git", "branch", "-r"], capture_output=True, text=True).stdout

rows = []
for i in issues:
    n = str(i["number"])
    nb = len(re.findall(rf"(?:^|[-/]){n}(?:[-/]|$)", branches, re.M))
    pr_open = bool(re.search(rf"(?:^|[^0-9]){n}(?:[^0-9]|$)", pr_text))
    if n in running:
        reason = "実行中"
    elif pr_open:
        reason = "開いているPRあり"
    else:
        reason = "候補"
    rows.append((int(n), nb, reason, i["title"][:60]))
for r in sorted(rows):
    print(f"#{r[0]}\t枝{r[1]}\t{r[2]}\t{r[3]}")
print(f"合計 {len(rows)} 件 / 候補 {sum(1 for r in rows if r[2] == '候補')} 件")
