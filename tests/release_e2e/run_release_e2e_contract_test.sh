#!/usr/bin/env bash
# リリース前E2E実行器の契約（使い方の誤り、成果物の配置の欠落、報告の形式）を確かめる回帰テスト（#104）。
#
# 使い方: run_release_e2e_contract_test.sh
#   ビルド済みの配布成果物は要らない。空の配布先を与えて、実行器の判定だけを見る。
#
# 終了コード:
#   0: 全ての契約が成り立つ
#   1: 契約の一部が成り立たない（失敗の内容は標準エラーに出る）

set -uo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
runner="$here/../../tools/release_e2e/run_release_e2e.sh"
work="$(mktemp -d)" || exit 1
trap 'rm -rf "$work"' EXIT
failures=0

# {
#   "責務": "1つの契約の成否を記録し、失敗なら標準エラーに理由を出す。",
#   "処理": ["条件が真なら何もしない", "偽なら失敗件数を増やし、説明を標準エラーに出す"],
#   "引数": {"ok": "条件が成り立つ時は 0、成り立たない時は 1", "説明": "失敗時に出す日本語の説明"},
#   "戻り値": "なし（失敗件数 failures を更新する）",
#   "副作用": "failures を増やす",
#   "補足": "説明は日本語で、どの契約が崩れたかを読めるようにする。"
# }
expect() {
    local ok="$1"
    local message="$2"
    if [ "$ok" -ne 0 ]; then
        failures=$((failures + 1))
        echo "契約違反: $message" >&2
    fi
}

# 1. 引数が無い時は使い方を出し、終了コード 2 で終わる。
bash "$runner" >/dev/null 2>&1
code=$?
expect $([ "$code" -eq 2 ] && echo 0 || echo 1) "引数が無い時は終了コード 2 であること（実際: $code）"

# 2. 成果物の配置が無い時は、終了コード 1 で、報告に4件の配置の欠落を数え、検査は走らせない。
stage="$work/no-such-stage"
report="$work/report-missing"
bash "$runner" "$stage" "$report" >"$work/missing.out" 2>&1
code=$?
expect $([ "$code" -eq 1 ] && echo 0 || echo 1) "配置が無い時は終了コード 1 であること（実際: $code）"
expect $(grep -F -q '"verdict":"fail"' "$report/result.json" 2>/dev/null && echo 0 || echo 1) "配置が無い時の result.json は verdict が fail であること"
expect $(grep -F -q '"release_blockers":4' "$report/result.json" 2>/dev/null && echo 0 || echo 1) "配置が無い時の release_blockers は 4 であること"
expect $(grep -F -q '"checks":[]' "$report/result.json" 2>/dev/null && echo 0 || echo 1) "配置が無い時は検査を実行せず checks が空であること"
for required in bin share/kadoka/wire_v1 share/kadoka/training_smoke share/kadoka/user_model_e2e; do
    expect $(grep -F -q "成果物の配置: $required" "$report/summary.md" 2>/dev/null && echo 0 || echo 1) "配置の欠落 $required が報告に出ること"
done

# 3. 報告の先が前回の実行の result.json を残していても、今回の結果で置き換えること。
printf 'stale\n' >"$report/result.json"
bash "$runner" "$stage" "$report" >/dev/null 2>&1
expect $(grep -F -q 'stale' "$report/result.json" && echo 1 || echo 0) "前回の result.json が残らないこと"

# 4. 報告の先が使えない（ディレクトリを作れない）時は、終了コード 1 で合格とはしない。
blocked="$work/blocked-file"
printf 'not a directory\n' >"$blocked"
bash "$runner" "$stage" "$blocked/report" >/dev/null 2>&1
code=$?
expect $([ "$code" -eq 1 ] && echo 0 || echo 1) "報告先を作れない時は終了コード 1 であること（実際: $code）"

if [ "$failures" -ne 0 ]; then
    echo "リリース前E2E実行器の契約テスト: 失敗 $failures 件" >&2
    exit 1
fi
echo "リリース前E2E実行器の契約テスト: 成功"
exit 0
