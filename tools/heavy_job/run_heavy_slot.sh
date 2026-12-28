#!/bin/sh
# {
#   "責務": "学習ジョブを同時に1件だけ実行する入口。flock でスロットを取り、heavy_slot.py へ渡す",
#   "処理": ["ロックファイルを開く（KADOKA_HEAVY_SLOT_LOCK、既定は TMPDIR の kadoka_heavy_slot.lock）", "flock -n でロックを取る（取れなければ終了コード 75）", "heavy_slot.py に job.json を渡して実行する", "heavy_slot.py の終了コードをそのまま返す"],
#   "引数": {"job.json": "job.json のパス（第1引数、必須）"},
#   "戻り値": {"exit_code": "0 は成功。75 はロック取得失敗（別の学習ジョブが実行中）。それ以外は heavy_slot.py の終了コード"},
#   "副作用": {"ファイル": "ロックファイルを作る（中身は空）", "プロセス": "heavy_slot.py を1つ起動する（ロックを保持したまま待つ）"},
#   "エラー": {"ロック取得失敗": "終了コード 75 と標準エラーの案内"},
#   "補足": ["ロックは heavy_slot.py へ継承させない（9>&- で閉じる）", "学習コマンドは heavy_slot.py が taskset -c 0 で1コアに固定する"]
# }
set -eu

if [ "$#" -ne 1 ]; then
  echo "使い方: run_heavy_slot.sh <job.json>" >&2
  exit 2
fi

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
job=$1
lock=${KADOKA_HEAVY_SLOT_LOCK:-${TMPDIR:-/tmp}/kadoka_heavy_slot.lock}

# ロックファイルを fd 9 で開き、排他ロックを非待機で取る
exec 9>"$lock"
if ! flock -n 9; then
  echo "別の学習ジョブが実行中のため開始しません: $lock" >&2
  exit 75
fi

# 子プロセスへロック fd を渡さず、heavy_slot.py の終了までロックを保持する
python3 "$here/heavy_slot.py" "$job" 9>&-
