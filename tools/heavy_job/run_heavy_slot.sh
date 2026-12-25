#!/usr/bin/env bash
# 役割: 重い学習・推論を一度に1件だけ、指定した1コアに固定して実行する。
# 使い方: tools/heavy_job/run_heavy_slot.sh [--core N] [--wait-sec S] -- <command...>
#   --core N     固定するコア番号（既定 0）。0 以上かつ nproc 未満のみ受け付ける。
#   --wait-sec S 枠の取得を最大 S 秒待つ（既定は空くまで無期限に待つ）。
# 終了コード:
#   実行したコマンドの終了コード（シグナルで止まった時は 128+番号）。
#   2  引数の誤り、コア番号の範囲外。
#   3  flock / taskset / nice のいずれかが無い。
#   75 --wait-sec の時間内に枠を取得できなかった（EX_TEMPFAIL。再試行できる失敗）。
# 状態記録: KADOKA_HEAVY_LOG（既定はロックと同じ場所の kadoka-heavy-slot.log）へ
#   「時刻 / pid / 状態 / core / 終了コード / コマンド」を1行ずつ追記する。
#   状態は 取得待ち・取得失敗・開始・終了 の4種類。
# 排他: KADOKA_HEAVY_LOCK（既定 ${TMPDIR:-/tmp}/kadoka-heavy-slot.lock）を flock で取る。
#   同じ場所を使う全プロセスで枠が1つになるため、共有の枠を使う時は同じ値を渡す。
# シグナル: TERM / INT / HUP は子プロセスへ転送し、子が終わるまで待ってから終了コードを返す。

set -u

CORE=0
WAIT_SEC=""
while [ $# -gt 0 ]; do
  case "$1" in
    --core)
      if [ $# -lt 2 ]; then echo "--core には値が必要です" >&2; exit 2; fi
      CORE="$2"; shift 2 ;;
    --wait-sec)
      if [ $# -lt 2 ]; then echo "--wait-sec には値が必要です" >&2; exit 2; fi
      WAIT_SEC="$2"; shift 2 ;;
    --) shift; break ;;
    *) echo "不明な引数: $1" >&2; exit 2 ;;
  esac
done

if [ $# -eq 0 ]; then
  echo "実行するコマンドがありません" >&2
  exit 2
fi

# 数字だけの値か確認する（負数・空・小数を拒否するため）。
case "$CORE" in
  ''|*[!0-9]*) echo "--core は 0 以上の整数で指定してください: $CORE" >&2; exit 2 ;;
esac
if [ -n "$WAIT_SEC" ]; then
  case "$WAIT_SEC" in
    ''|*[!0-9]*) echo "--wait-sec は 0 以上の整数で指定してください: $WAIT_SEC" >&2; exit 2 ;;
  esac
fi

# nproc は taskset の対象になるコア数（現在の affinity を反映）を返す。
NPROC="$(nproc)"
if [ "$CORE" -ge "$NPROC" ]; then
  echo "--core=${CORE} は利用可能なコア数 ${NPROC} の範囲外です" >&2
  exit 2
fi

for tool in flock taskset nice; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "必要なコマンドがありません: $tool" >&2
    exit 3
  fi
done

LOCK="${KADOKA_HEAVY_LOCK:-${TMPDIR:-/tmp}/kadoka-heavy-slot.lock}"
LOG="${KADOKA_HEAVY_LOG:-$(dirname "$LOCK")/kadoka-heavy-slot.log}"
mkdir -p "$(dirname "$LOCK")" "$(dirname "$LOG")"

# 状態を1行追記する。引数: 状態名 終了コード（開始・取得待ちなどは -）。
record_state() {
  printf '%s\t%s\t%s\tcore=%s\texit=%s\tcmd=%s\n' \
    "$(date -u +%Y-%m-%dT%H:%M:%SZ)" "$$" "$1" "$CORE" "$2" "${CMD_TEXT}" >> "$LOG"
}

CMD_TEXT="$*"
record_state 取得待ち -

# 枠の取得: 待ち時間の指定があれば、その秒数まで待つ。無ければ空くまで待つ。
exec 9>"$LOCK"
if [ -n "$WAIT_SEC" ]; then
  if ! flock -w "$WAIT_SEC" 9; then
    record_state 取得失敗 75
    echo "重い学習の枠を ${WAIT_SEC} 秒待っても取得できませんでした" >&2
    exit 75
  fi
else
  flock 9
fi

record_state 開始 -
echo "枠を取得: core=${CORE} lock=${LOCK}" >&2

taskset -c "$CORE" nice -n 19 "$@" <&0 &
child=$!
trap 'kill -TERM "$child" 2>/dev/null' TERM INT HUP

# シグナルで wait が戻るため、子が終わるまで繰り返し待つ。
wait "$child"
status=$?
while kill -0 "$child" 2>/dev/null; do
  wait "$child"
  status=$?
done

record_state 終了 "$status"
echo "枠を解放: 終了コード=${status}" >&2
exit "$status"
