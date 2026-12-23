#!/usr/bin/env bash
# 役割: 重い学習・推論を一度に1件だけ、指定コアに固定して実行する。
# 使い方: tools/heavy_job/run_heavy_slot.sh [--core N] [--wait-sec S] -- <command...>
# 終了コード: 実行したコマンドの終了コード。枠の取得に失敗したら 75。
# 補足: 既定のロックは環境変数 KADOKA_HEAVY_LOCK で変えられる（共有の枠を1つにするため同じ場所を使う）。

set -u

CORE=0
WAIT_SEC=""
while [ $# -gt 0 ]; do
  case "$1" in
    --core) CORE="$2"; shift 2 ;;
    --wait-sec) WAIT_SEC="$2"; shift 2 ;;
    --) shift; break ;;
    *) echo "不明な引数: $1" >&2; exit 2 ;;
  esac
done

if [ $# -eq 0 ]; then
  echo "実行するコマンドがありません" >&2
  exit 2
fi

LOCK="${KADOKA_HEAVY_LOCK:-${TMPDIR:-/tmp}/kadoka-heavy-slot.lock}"
mkdir -p "$(dirname "$LOCK")"

# 枠の取得: 待ち時間の指定があれば、その秒数まで待つ。無ければ空いたら待つ。
exec 9>"$LOCK"
if [ -n "$WAIT_SEC" ]; then
  if ! flock -w "$WAIT_SEC" 9; then
    echo "重い学習の枠を ${WAIT_SEC} 秒待っても取得できませんでした" >&2
    exit 75
  fi
else
  flock 9
fi

echo "枠を取得: core=${CORE} lock=${LOCK}" >&2
taskset -c "$CORE" nice -n 19 "$@"
status=$?
echo "枠を解放: 終了コード=${status}" >&2
exit "$status"
