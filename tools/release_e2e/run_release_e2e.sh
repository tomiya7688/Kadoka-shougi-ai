#!/usr/bin/env bash
# リリース前の自動E2E検査を、インストール済みの配布成果物に対して順に実行し、報告書を作る。
#
# 使い方: run_release_e2e.sh <stage-dir> <report-dir>
#   stage-dir: cmake --install で作った配布成果物の場所（bin/ と share/kadoka/ を含む）
#   report-dir: 報告書とログを書き出す場所。同じ場所で同時に実行しない（ロックで拒否する）。
#
# 終了コード:
#   0: 全検査が成功
#   1: release blocker（いずれかの検査が失敗、成果物の配置が不正、または報告を書けない）
#   2: 使い方が誤っている

set -uo pipefail

if [ "$#" -ne 2 ]; then
    echo "usage: $0 <stage-dir> <report-dir>" >&2
    exit 2
fi

stage="$1"
report="$2"
summary="$report/summary.md"
result="$report/result.json"
blockers=0
# 機械で読める報告（result.json）の checks 要素を、検査の実行順に溜める。
checks=()

# 報告への書き込みを1回ずつ確かめる。書けない時は合否を出せないので、終了コード 1 にする。
put() {
    printf "$@" >>"$summary" || {
        echo "報告を書けません: $summary" >&2
        exit 1
    }
}

mkdir -p "$report" || {
    echo "報告用の場所を作れません: $report" >&2
    exit 1
}

# 同じ報告先の同時実行を拒否する。ロックは終了時に外す。
if ! mkdir "$report/.lock" 2>/dev/null; then
    echo "同じ報告先で別の実行が進行中です: $report" >&2
    exit 1
fi
trap 'rmdir "$report/.lock" 2>/dev/null' EXIT

: >"$summary" || {
    echo "報告を書けません: $summary" >&2
    exit 1
}

# 前回の実行で残った result.json は、今回の判定と混ざらないよう消す。
rm -f "$result"

# 1. 検査の実行と報告。失敗は release blocker として数える。
# 引数: name（報告の名前）、残りは実行するコマンド。ログは報告先の直下に置き、報告では相対名で示す。
run_check() {
    local name="$1"
    shift
    local log="$report/${name}.log"
    if "$@" >"$log" 2>&1; then
        put '| %s | 成功 | %s |\n' "$name" "${name}.log"
        checks+=("{\"name\":\"$name\",\"status\":\"pass\",\"exit_code\":0,\"log\":\"${name}.log\"}")
    else
        local code=$?
        blockers=$((blockers + 1))
        put '| %s | 失敗（終了コード %s） | %s |\n' "$name" "$code" "${name}.log"
        checks+=("{\"name\":\"$name\",\"status\":\"fail\",\"exit_code\":$code,\"log\":\"${name}.log\"}")
    fi
}

# {
#   "責務": "終了コード 0 に加えて、標準出力だけに想定の文言（固定文字列）が含まれることを判定する。",
#   "処理": "標準出力は ${name}.log、標準エラー出力は ${name}.err.log に分けて保存する。標準エラーに出た文言は判定に使わない。",
#   "引数": {
#     "name": "報告の名前（ログ名の接頭辞）",
#     "text": "標準出力のログに含まれているべき固定文字列",
#     "残り": "実行するコマンドとその引数"
#   },
#   "戻り値": "なし（合否は表・checks・blockers に反映する）",
#   "副作用": "report 配下にログを書き、put・checks・blockers を更新する",
#   "補足": "標準出力と標準エラーを別のログに分け、標準出力だけを grep する。標準エラーの文言では通らない。"
# }
run_check_stdout_with_text() {
    local name="$1"
    local text="$2"
    shift 2
    local log="$report/${name}.log"
    local err_log="$report/${name}.err.log"
    "$@" >"$log" 2>"$err_log"
    local code=$?
    if [ "$code" -eq 0 ] && grep -F -q -- "$text" "$log"; then
        put '| %s | 成功（終了コード 0、標準出力に想定文言あり） | %s |\n' "$name" "${name}.log"
        checks+=("{\"name\":\"$name\",\"status\":\"pass\",\"exit_code\":0,\"log\":\"${name}.log\"}")
    else
        blockers=$((blockers + 1))
        put '| %s | 失敗（終了コード %s、想定は 0、標準出力に想定文言なし） | %s |\n' "$name" "$code" "${name}.log"
        checks+=("{\"name\":\"$name\",\"status\":\"fail\",\"exit_code\":$code,\"log\":\"${name}.log\"}")
    fi
}

# 1b. 不正な入力で、正常な終了コード（1）で失敗すること。クラッシュ（信号による終了）は失敗として数える。
# 引数: name（報告の名前）、残りは実行するコマンド。
run_expect_failure() {
    local name="$1"
    shift
    local log="$report/${name}.log"
    "$@" >"$log" 2>&1
    local code=$?
    if [ "$code" -eq 1 ]; then
        put '| %s | 成功（想定どおり終了コード 1 で失敗） | %s |\n' "$name" "${name}.log"
        checks+=("{\"name\":\"$name\",\"status\":\"pass\",\"exit_code\":1,\"log\":\"${name}.log\"}")
    else
        blockers=$((blockers + 1))
        put '| %s | 失敗（終了コード %s、想定は 1） | %s |\n' "$name" "$code" "${name}.log"
        checks+=("{\"name\":\"$name\",\"status\":\"fail\",\"exit_code\":$code,\"log\":\"${name}.log\"}")
    fi
}

# 1c. 不正な入力で、終了コード 1 かつ想定の文言（固定文字列）を含むログで失敗すること。
# 終了コード 1 だけでは別の原因の失敗と区別できないため、ログに text が含まれることも求める。
# 引数: name（報告の名前）、text（ログに含まれているべき固定文字列）、残りは実行するコマンド。
# 戻り値: なし（合否は表・checks・blockers に反映する）。
run_expect_failure_with_text() {
    local name="$1"
    local text="$2"
    shift 2
    local log="$report/${name}.log"
    "$@" >"$log" 2>&1
    local code=$?
    if [ "$code" -eq 1 ] && grep -F -q -- "$text" "$log"; then
        put '| %s | 成功（想定どおり終了コード 1 で失敗、想定文言あり） | %s |\n' "$name" "${name}.log"
        checks+=("{\"name\":\"$name\",\"status\":\"pass\",\"exit_code\":1,\"log\":\"${name}.log\"}")
    else
        blockers=$((blockers + 1))
        put '| %s | 失敗（終了コード %s、想定は 1、想定文言なし） | %s |\n' "$name" "$code" "${name}.log"
        checks+=("{\"name\":\"$name\",\"status\":\"fail\",\"exit_code\":$code,\"log\":\"${name}.log\"}")
    fi
}

# 1d. 使い方の誤り（未知のオプションなど）で、終了コード 2 かつ使い方の文言（usage: kadoka_shogi）を含むログで失敗すること。
# 使い方の誤りは終了コード 2 と定める。終了コード 1 や信号による終了は release blocker として数える。
# 引数: name（報告の名前）、残りは実行するコマンド。
# 戻り値: なし（合否は表・checks・blockers に反映する）。
run_expect_usage_error() {
    local name="$1"
    shift
    local log="$report/${name}.log"
    "$@" >"$log" 2>&1
    local code=$?
    if [ "$code" -eq 2 ] && grep -F -q -- "usage: kadoka_shogi" "$log"; then
        put '| %s | 成功（想定どおり終了コード 2 で失敗、usage あり） | %s |\n' "$name" "${name}.log"
        checks+=("{\"name\":\"$name\",\"status\":\"pass\",\"exit_code\":2,\"log\":\"${name}.log\"}")
    else
        blockers=$((blockers + 1))
        put '| %s | 失敗（終了コード %s、想定は 2、usage なし） | %s |\n' "$name" "$code" "${name}.log"
        checks+=("{\"name\":\"$name\",\"status\":\"fail\",\"exit_code\":$code,\"log\":\"${name}.log\"}")
    fi
}

# 報告 result.json を一時ファイルに書いてから mv で置き換える。途中で壊れたファイルを残さない。
# 戻り値: 書けた時は 0、書けない時は 1。
write_result() {
    local verdict="fail"
    if [ "$blockers" -eq 0 ]; then
        verdict="pass"
    fi
    # 要素の区切りに , を使う。name・log は固定の文字列で、" や \ を含まない。
    local joined
    local IFS=,
    joined="${checks[*]}"
    local tmp
    tmp="$(mktemp "$report/result.json.XXXXXX")" || return 1
    chmod 644 "$tmp" 2>/dev/null
    # 置き換え先がディレクトリだと mv は中へ移すだけになるため、先に拒否する。
    if [ ! -d "$result" ] &&
        printf '{"verdict":"%s","release_blockers":%s,"checks":[%s]}\n' "$verdict" "$blockers" "$joined" >"$tmp" &&
        mv -f "$tmp" "$result"; then
        return 0
    fi
    rm -f "$tmp"
    return 1
}

put '# リリース前E2E報告\n\n- 配布成果物: `%s`\n\n| 検査 | 結果 | ログ |\n| --- | --- | --- |\n' "$stage"

# 2. 配布成果物の配置を確かめる。足りなければ以降の検査は意味がない。
for required in bin share/kadoka/wire_v1 share/kadoka/training_smoke share/kadoka/user_model_e2e; do
    if [ ! -e "$stage/$required" ]; then
        blockers=$((blockers + 1))
        put '| 成果物の配置: %s | 失敗（無い） | - |\n' "$required"
    fi
done

if [ "$blockers" -eq 0 ]; then
    # 検査ごとの作業ディレクトリは、この実行で新しく作る。既存のデータは消さない。
    training_work="$(mktemp -d "$report/training-work.XXXXXX")" || exit 1
    training_long_work="$(mktemp -d "$report/training-long-work.XXXXXX")" || exit 1
    user_work="$(mktemp -d "$report/user-model-work.XXXXXX")" || exit 1
    run_check "wire-compat" "$stage/bin/kadoka_wire_compat" "$stage/share/kadoka/wire_v1"
    run_check "training-smoke" "$stage/bin/kadoka_training_smoke" "$stage/share/kadoka/training_smoke" "$training_work"
    run_check "training-long" "$stage/bin/kadoka_training_smoke" "$stage/share/kadoka/training_smoke" "$training_long_work" 30
    run_check "user-model-e2e" "$stage/bin/kadoka_user_model_e2e" "$stage/share/kadoka/user_model_e2e" "$user_work"
    # 2 つの AI の仮対戦と、対局履歴の game_id・ply の整合性を確かめる（#104）。
    match_work="$(mktemp -d "$report/match-work.XXXXXX")" || exit 1
    checks_script="$(cd "$(dirname "$0")" && pwd)/release_checks.py"
    run_check "multi-ai-match" python3 -B "$checks_script" match "$stage" "$match_work"
    run_check "game-history" python3 -B "$checks_script" history "$user_work/history.jsonl"
    run_check "cli-smoke" "$stage/bin/kadoka_shogi"
    # CLI の引数の契約: --help は終了コード 0、未知のオプションは使い方を出して終了コード 2。
    run_check_stdout_with_text "cli-help" "usage: kadoka_shogi" "$stage/bin/kadoka_shogi" --help
    run_expect_usage_error "cli-unknown-option" "$stage/bin/kadoka_shogi" --no-such-option
    run_expect_failure "error-recovery-missing-input" "$stage/bin/kadoka_wire_compat" "$report/no-such-fixture"
    # 壊れた fixture を配布成果物の複製に作り、検査が正常に失敗することを確かめる（配布物本体は変えない）。
    corrupt_work="$(mktemp -d "$report/error-recovery-work.XXXXXX")" || exit 1
    if cp -r "$stage/share/kadoka/wire_v1" "$corrupt_work/wire_v1" 2>/dev/null; then
        printf '{}\n' >"$corrupt_work/wire_v1/player_action_move.json"
        run_expect_failure "error-recovery-corrupt-fixture" "$stage/bin/kadoka_wire_compat" "$corrupt_work/wire_v1"
    else
        blockers=$((blockers + 1))
        put '| error-recovery-corrupt-fixture | 失敗（作業用の複製を作れない） | - |\n'
    fi
    # 切り詰めた fixture を配布成果物の複製に作り、検査が正常に失敗することを確かめる（配布物本体は変えない）。
    truncated_work="$(mktemp -d "$report/error-recovery-work.XXXXXX")" || exit 1
    if cp -r "$stage/share/kadoka/wire_v1" "$truncated_work/wire_v1" 2>/dev/null \
        && head -c 5 "$truncated_work/wire_v1/player_action_move.json" >"$truncated_work/truncated.tmp" \
        && mv "$truncated_work/truncated.tmp" "$truncated_work/wire_v1/player_action_move.json"; then
        run_expect_failure "error-recovery-truncated-fixture" "$stage/bin/kadoka_wire_compat" "$truncated_work/wire_v1"
    else
        blockers=$((blockers + 1))
        put '| error-recovery-truncated-fixture | 失敗（作業用の切り詰め fixture を作れない） | - |\n'
    fi
    # 空の fixture を配布成果物の複製に作り、検査が正常に失敗することを確かめる（配布物本体は変えない）。
    empty_work="$(mktemp -d "$report/error-recovery-work.XXXXXX")" || exit 1
    if cp -r "$stage/share/kadoka/wire_v1" "$empty_work/wire_v1" 2>/dev/null \
        && : >"$empty_work/wire_v1/player_action_move.json"; then
        run_expect_failure "error-recovery-empty-fixture" "$stage/bin/kadoka_wire_compat" "$empty_work/wire_v1"
    else
        blockers=$((blockers + 1))
        put '| error-recovery-empty-fixture | 失敗（作業用の空 fixture を作れない） | - |\n'
    fi
    # 学習煙試験に存在しない学習データを渡し、検査が正常に失敗（終了コード 1）することを確かめる。
    run_expect_failure_with_text "error-recovery-missing-training-dataset" "cannot be opened" "$stage/bin/kadoka_training_smoke" "$report/no-such-dataset" "$training_work"
    # ユーザーモデル E2E に存在しないデータを渡し、検査が正常に失敗（終了コード 1）することを確かめる。
    run_expect_failure_with_text "error-recovery-missing-user-model-dataset" "cannot open move dataset" "$stage/bin/kadoka_user_model_e2e" "$report/no-such-dataset" "$user_work"
    # 学習煙試験の fixture を「{」だけの内容に差し替えた複製を作り、データが無いとして終了コード 1 で失敗することを確かめる（配布物本体は変えない）。
    brace_training_work="$(mktemp -d "$report/error-recovery-work.XXXXXX")" || exit 1
    brace_training_run="$(mktemp -d "$report/error-recovery-work.XXXXXX")" || exit 1
    if cp -r "$stage/share/kadoka/training_smoke" "$brace_training_work/training_smoke" 2>/dev/null \
        && printf '{' >"$brace_training_work/training_smoke/tiny_linear.csv"; then
        run_expect_failure_with_text "error-recovery-brace-training-dataset" "training smoke dataset has no rows" "$stage/bin/kadoka_training_smoke" "$brace_training_work/training_smoke" "$brace_training_run"
    else
        blockers=$((blockers + 1))
        put '| error-recovery-brace-training-dataset | 失敗（作業用の「{」fixture を作れない） | - |\n'
    fi
    # ユーザーモデル E2E の fixture を「{」だけの内容に差し替えた複製を作り、データが無いとして終了コード 1 で失敗することを確かめる（配布物本体は変えない）。
    brace_user_work="$(mktemp -d "$report/error-recovery-work.XXXXXX")" || exit 1
    brace_user_run="$(mktemp -d "$report/error-recovery-work.XXXXXX")" || exit 1
    if cp -r "$stage/share/kadoka/user_model_e2e" "$brace_user_work/user_model_e2e" 2>/dev/null \
        && printf '{' >"$brace_user_work/user_model_e2e/move_targets.csv"; then
        run_expect_failure_with_text "error-recovery-brace-user-model-dataset" "move dataset has no rows" "$stage/bin/kadoka_user_model_e2e" "$brace_user_work/user_model_e2e" "$brace_user_run"
    else
        blockers=$((blockers + 1))
        put '| error-recovery-brace-user-model-dataset | 失敗（作業用の「{」fixture を作れない） | - |\n'
    fi
fi

if [ "$blockers" -eq 0 ]; then
    put '\n判定: 合格（release blocker は 0 件）\n'
else
    put '\n判定: 不合格（release blocker %s 件）\n' "$blockers"
fi

# 判定と同じ内容を機械で読める形式でも残す。書けない時は合否を出せないので、終了コード 1 にする。
if ! write_result; then
    echo "報告を書けません: $result" >&2
    exit 1
fi

cat "$summary" || exit 1
if [ "$blockers" -ne 0 ]; then
    exit 1
fi
exit 0
