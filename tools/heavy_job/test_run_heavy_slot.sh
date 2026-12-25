#!/usr/bin/env bash
# 役割: run_heavy_slot.sh の排他・1コア固定・nice・終了コード伝播・状態記録を確認する。
# 使い方: tools/heavy_job/test_run_heavy_slot.sh
# 終了コード: 全項目が通れば 0、1つでも失敗すれば 1。
# 補足: 学習本体は実行しない。すべて sleep / sh の短い試験で、一時ディレクトリを使い後始末する。

set -u

HERE="$(cd "$(dirname "$0")" && pwd)"
SLOT="${HERE}/run_heavy_slot.sh"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/heavy-slot-test.XXXXXX")"
export KADOKA_HEAVY_LOCK="${WORK}/slot.lock"
export KADOKA_HEAVY_LOG="${WORK}/slot.log"
FAILS=0

cleanup() {
  # 途中で止まった保持プロセスが残らないよう、保持中の子を止める。
  jobs -p | xargs -r kill 2>/dev/null
  rm -rf "$WORK"
}
trap cleanup EXIT

# 判定: 名前 期待値 実際値 を比べ、違えば失敗として数える。
expect_eq() {
  if [ "$2" = "$3" ]; then
    echo "OK   $1 (値=$3)"
  else
    echo "FAIL $1 期待=$2 実際=$3"
    FAILS=$((FAILS + 1))
  fi
}

# 判定: 名前 と 真偽（0=真）を受け取る。
expect_true() {
  if [ "$2" -eq 0 ]; then
    echo "OK   $1"
  else
    echo "FAIL $1"
    FAILS=$((FAILS + 1))
  fi
}

# 1. 引数の誤りは 2 を返す。
"$SLOT" >/dev/null 2>&1; expect_eq "コマンド無しは 2" 2 "$?"
"$SLOT" --bogus -- true >/dev/null 2>&1; expect_eq "不明な引数は 2" 2 "$?"
"$SLOT" --core abc -- true >/dev/null 2>&1; expect_eq "--core が数字でないと 2" 2 "$?"
"$SLOT" --core -1 -- true >/dev/null 2>&1; expect_eq "--core が負数だと 2" 2 "$?"
"$SLOT" --core >/dev/null 2>&1; expect_eq "--core に値が無いと 2" 2 "$?"
"$SLOT" --wait-sec -- true >/dev/null 2>&1; expect_eq "--wait-sec が数字でないと 2" 2 "$?"
"$SLOT" --core 99999 -- true >/dev/null 2>&1; expect_eq "コア範囲外は 2" 2 "$?"

# 2. 実行したコマンドの終了コードが伝播する。
"$SLOT" -- true >/dev/null 2>&1; expect_eq "成功は 0 を返す" 0 "$?"
"$SLOT" -- sh -c 'exit 7' >/dev/null 2>&1; expect_eq "子の終了コード 7 を返す" 7 "$?"

# 3. --core 0 で affinity が 0 になり、nice が 19 になる。
out="$("$SLOT" --core 0 -- sh -c 'taskset -pc $$; awk "{print \$19}" /proc/$$/stat' 2>/dev/null)"
affinity="$(printf '%s\n' "$out" | sed -n 's/.*current affinity list: //p')"
nice_value="$(printf '%s\n' "$out" | tail -n 1)"
expect_eq "--core 0 の affinity は 0" 0 "$affinity"
expect_eq "nice は 19" 19 "$nice_value"

# 4. コアが 2 つ以上ある環境では、--core 1 で affinity が 1 になる。
if [ "$(nproc)" -ge 2 ]; then
  affinity1="$("$SLOT" --core 1 -- sh -c 'taskset -pc $$' 2>/dev/null | sed -n 's/.*current affinity list: //p')"
  expect_eq "--core 1 の affinity は 1" 1 "$affinity1"
else
  echo "SKIP --core 1 の確認（コアが1つしかありません）"
fi

# 5. 排他: 枠を保持している間は、待ち時間付きの取得が 75 で失敗する。
"$SLOT" -- sleep 30 >/dev/null 2>&1 &
holder=$!
sleep 1
"$SLOT" --wait-sec 1 -- true >/dev/null 2>&1; expect_eq "保持中の取得は 75（待ち時間切れ）" 75 "$?"
grep -q "$(printf '\t取得失敗\t')" "$KADOKA_HEAVY_LOG"; expect_true "取得失敗が状態記録に残る" "$?"

# 6. シグナル転送: 保持側へ TERM を送ると子が止まり、枠が解放される。
kill -TERM "$holder" 2>/dev/null
wait "$holder"; expect_eq "TERM で止めた保持側は 143 を返す" 143 "$?"
"$SLOT" --wait-sec 5 -- true >/dev/null 2>&1; expect_eq "解放後は取得できる（0）" 0 "$?"

# 7. 直列化: 同時に2件起動しても、開始と終了が交互になる（2件が重ならない）。
: > "$KADOKA_HEAVY_LOG"
"$SLOT" -- sleep 1 >/dev/null 2>&1 &
p1=$!
"$SLOT" -- sleep 1 >/dev/null 2>&1 &
p2=$!
wait "$p1"; r1=$?
wait "$p2"; r2=$?
expect_eq "並列起動の1件目は 0" 0 "$r1"
expect_eq "並列起動の2件目は 0" 0 "$r2"
seq_states="$(awk -F'\t' '$3=="開始"||$3=="終了"{printf "%s ", $3}' "$KADOKA_HEAVY_LOG")"
expect_eq "開始と終了の順序（交互）" "開始 終了 開始 終了 " "$seq_states"

# 8. 状態記録: 終了行に終了コードが残る。
: > "$KADOKA_HEAVY_LOG"
"$SLOT" -- sh -c 'exit 5' >/dev/null 2>&1
end_line="$(grep "$(printf '\t終了\t')" "$KADOKA_HEAVY_LOG")"
case "$end_line" in
  *$'\texit=5\t'*) expect_true "終了行に終了コード 5 が残る" 0 ;;
  *) expect_true "終了行に終了コード 5 が残る" 1 ;;
esac

if [ "$FAILS" -ne 0 ]; then
  echo "失敗: ${FAILS} 件"
  exit 1
fi
echo "すべて成功"
exit 0
