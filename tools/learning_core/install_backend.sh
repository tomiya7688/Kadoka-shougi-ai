#!/usr/bin/env bash
# 学習基盤の PyTorch を自動導入する。GPU（nvidia-smi）の有無で版を選ぶ。Issue #428。
#
# 使い方: install_backend.sh [--venv DIR] [--cpu] [--dry-run]
#   --venv DIR  導入先の venv（既定 .venv-learning）
#   --cpu       GPU があっても CPU 版を入れる
#   --dry-run   選んだ版と実行するコマンドだけ表示する
# 終了コード: 0 成功、1 導入失敗（通信・ディスク等。理由を標準エラーに出す）、2 引数エラー
set -u

VENV=".venv-learning"
FORCE_CPU=0
DRY_RUN=0
while [ $# -gt 0 ]; do
  case "$1" in
    --venv) VENV="${2:-}"; shift 2 ;;
    --cpu) FORCE_CPU=1; shift ;;
    --dry-run) DRY_RUN=1; shift ;;
    *) echo "不明な引数: $1" >&2; exit 2 ;;
  esac
done

# GPU があれば nvidia-smi のドライバ対応 CUDA 版から wheel の版を選ぶ。
select_index() {
  if [ "$FORCE_CPU" -eq 0 ] && command -v nvidia-smi >/dev/null 2>&1 && nvidia-smi -L >/dev/null 2>&1; then
    cuda=$(nvidia-smi 2>/dev/null | sed -n 's/.*CUDA Version: \([0-9]*\)\.\([0-9]*\).*/\1.\2/p' | head -n1)
    major=${cuda%%.*}; minor=${cuda##*.}
    if [ -z "$cuda" ]; then
      echo "cu124"
    elif [ "$major" -ge 13 ] || { [ "$major" -eq 12 ] && [ "$minor" -ge 6 ]; }; then
      echo "cu126"
    elif [ "$major" -eq 12 ] && [ "$minor" -ge 4 ]; then
      echo "cu124"
    elif [ "$major" -eq 12 ]; then
      echo "cu121"
    else
      echo "cu118"
    fi
  else
    echo "cpu"
  fi
}

FLAVOR=$(select_index)
INDEX_URL="https://download.pytorch.org/whl/${FLAVOR}"
echo "選んだ版: ${FLAVOR}（${INDEX_URL}）導入先: ${VENV}"
if [ "$DRY_RUN" -eq 1 ]; then
  echo "python3 -m venv ${VENV} && ${VENV}/bin/pip install torch numpy --index-url ${INDEX_URL}"
  exit 0
fi

if [ ! -x "${VENV}/bin/python" ]; then
  python3 -m venv "${VENV}" || { echo "venv を作れません" >&2; exit 1; }
fi
# numpy は通常の索引、torch は版別の索引から入れる。
"${VENV}/bin/pip" install --quiet numpy || { echo "numpy の導入に失敗しました（通信またはディスクを確認）" >&2; exit 1; }
if ! "${VENV}/bin/pip" install --quiet torch --index-url "${INDEX_URL}"; then
  # 版別の索引へ届かない環境（社内プロキシ等）では、既定の PyPI の wheel にフォールバックする。
  # Linux の PyPI 版は CUDA 同梱で大きい（数 GB）が、GPU が無ければ CPU で動く。
  echo "版別の索引へ届きません。PyPI の torch へフォールバックします" >&2
  "${VENV}/bin/pip" install --quiet torch \
    || { echo "torch の導入に失敗しました（通信またはディスクを確認）" >&2; exit 1; }
fi
"${VENV}/bin/python" -c "import torch; print('torch', torch.__version__, 'cuda', torch.cuda.is_available())" \
  || { echo "torch の読み込み確認に失敗しました" >&2; exit 1; }
