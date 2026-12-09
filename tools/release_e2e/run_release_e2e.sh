#!/usr/bin/env bash
# リリース前の自動E2E検査を、インストール済みの配布成果物に対して順に実行し、報告書を作る。
#
# 使い方: run_release_e2e.sh <stage-dir> <report-dir>
#   stage-dir: cmake --install で作った配布成果物の場所（bin/ と share/kadoka/ を含む）
#   report-dir: 報告書とログを書き出す場所（空でもよい）
#
# 終了コード:
#   0: 全検査が成功
#   1: release blocker（いずれかの検査が失敗、または成果物の配置が不正）
#   2: 使い方が誤っている

set -uo pipefail

if [ "$#" -ne 2 ]; then
    echo "usage: $0 <stage-dir> <report-dir>" >&2
    exit 2
fi

stage="$1"
report="$2"
mkdir -p "$report"
summary="$report/summary.md"
blockers=0

# 1. 検査の実行と報告。失敗は release blocker として数える。
run_check() {
    local name="$1"
    shift
    local log="$report/${name}.log"
    if "$@" >"$log" 2>&1; then
        printf '| %s | 成功 | %s |\n' "$name" "$log" >>"$summary"
    else
        local code=$?
        blockers=$((blockers + 1))
        printf '| %s | 失敗（終了コード %s） | %s |\n' "$name" "$code" "$log" >>"$summary"
    fi
}

{
    echo "# リリース前E2E報告"
    echo
    echo "- 配布成果物: \`$stage\`"
    echo
    echo "| 検査 | 結果 | ログ |"
    echo "| --- | --- | --- |"
} >"$summary"

# 2. 配布成果物の配置を確かめる。足りなければ以降の検査は意味がない。
for required in bin share/kadoka/wire_v1 share/kadoka/training_smoke share/kadoka/user_model_e2e; do
    if [ ! -e "$stage/$required" ]; then
        blockers=$((blockers + 1))
        printf '| 成果物の配置: %s | 失敗（無い） | - |\n' "$required" >>"$summary"
    fi
done

if [ "$blockers" -eq 0 ]; then
    run_check "wire-compat" "$stage/bin/kadoka_wire_compat" "$stage/share/kadoka/wire_v1"
    run_check "training-smoke" "$stage/bin/kadoka_training_smoke" "$stage/share/kadoka/training_smoke" "$report/training"
    run_check "user-model-e2e" "$stage/bin/kadoka_user_model_e2e" "$stage/share/kadoka/user_model_e2e" "$report/user-model"
    run_check "cli-smoke" "$stage/bin/kadoka_shogi"
fi

{
    echo
    if [ "$blockers" -eq 0 ]; then
        echo "判定: 合格（release blocker は 0 件）"
    else
        echo "判定: 不合格（release blocker $blockers 件）"
    fi
} >>"$summary"

cat "$summary"
if [ "$blockers" -ne 0 ]; then
    exit 1
fi
exit 0
