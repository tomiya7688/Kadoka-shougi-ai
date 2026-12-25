# Python証明書インシデントの確認記録

- 目的: Issue #151（pip・certifi・uv・sigstore の更新）の確認結果を、クラウド環境での時点の記録として残します。
- 状態: 記録（2026-12-05時点の確認結果。信頼ストアの対応は未確定）
- 最終確認日: 2026-12-23

Issue #151（pip・certifi・uv・sigstore の更新）の確認結果を記録する。
この文書は、クラウド環境で確認した時点の結果である。ローカルの各環境は、同じ確認を別途行う必要がある。

## 要約

- クラウド環境では、pip・certifi・uv を対象の版以上に更新した。
- リポジトリ内に、pip・certifi・uv・sigstore の版を固定した箇所は見つからなかった。
- sigstore はこの環境に入っておらず、リポジトリでも使っていない。
- 信頼ストアには、eMudhra 系の `emSign Root CA - G1` が残っている。どの証明書を信頼から外すべきかは、インシデントの詳細（対象の証明書指紋）が必要であり、未確定である。

## 確認したバージョン（クラウド環境）

| 項目       | 必須            | 確認値                                | 結果       |
| -------- | ------------- | ---------------------------------- | -------- |
| pip      | >= 26.2.2     | 26.3（`python3 -m pip`）             | 満たす      |
| certifi  | >= 2026.10.19 | 2026.11.20                         | 満たす      |
| uv       | >= 0.13.4     | 0.13.12（`<ホーム>/.local/bin/uv` を更新） | 満たす      |
| sigstore | >= 4.5.1      | 未インストール・リポジトリで未使用                  | 未使用として記録 |

## 参照しているCA bundle

- `certifi.where()`: `<ホーム>/.local/lib/python3.13/site-packages/certifi/cacert.pem`
- 証明書の数: 113
- `emSign Root CA - G1`（Issuer・Subject ともに eMudhra Technologies Limited）が含まれている。

## 未完了

- 対象の証明書チェーンが信頼されない状態になっているかは、確認できていない。インシデントの対象証明書（指紋または名称）が必要である。
- 各ローカルのvenv、配布用Python、Docker image、CI image は、この環境では確認していない。
- 配布物の再buildと、成果物内のCA bundle確認は未実施である。

## 確認コマンド

```text
python3 --version
python3 -m pip --version
python3 -c "import certifi; print(certifi.__version__); print(certifi.where())"
uv --version
```

## リポジトリ内の grep 確認（2026-12-23）

- 対象: 追跡ファイル全体（`build/` を除く）。`git grep` で pip・certifi・uv・sigstore の版指定（`==`・`>=`・`~=` など）と install 箇所を検索した。
- 結果: 古い版固定は見つからなかった。版を更新するファイルは無い。
- install 箇所（版固定なし）:
  - `.github/workflows/ci.yml`: `python -m pip install --no-deps -r tools/requirements-format.txt`。pip 自体は固定していないため、setup-python 同梱の pip が使われる。
  - `tools/learning_core/install_backend.sh`: 案内文の `pip install torch numpy`。版固定なし。
- requirements・pyproject・lock・constraints・Dockerfile・devcontainer は追跡ファイルに無い。
- 対応済み（#151）: CI の C++ CI ワークフローに、`tools/requirements-cert.txt` で pip と certifi を更新し、`tools/check_python_cert.py` で版を検査する step を追加した。
- 未確認: 実機の venv、実 CA bundle、OS trust store、Docker image、配布物の確認と再 build は、この環境では行っていない（#151）。
- 承認: 未承認（主担当の判断待ち）

## 変更内容（#151）

- `tools/requirements-cert.txt`: pip の最低版 `>= 26.2.2` と certifi の最低版 `>= 2026.10.19` を書いた。
- `tools/check_python_cert.py`: 実行中の Python で pip と certifi の版を検査し、`certifi.where()` を表示する。不足があれば終了コード1。
- `tools/test_check_python_cert.py`: 版の変換・境界値・終了コードの回帰試験（`python3 -m unittest tools/test_check_python_cert.py`）。
- `.github/workflows/ci.yml`: format 用の依存を入れる前に、pip と certifi を更新し、検査を実行する step を追加した。

## 仕様不足（#151）

- 対象の証明書指紋または名称が Issue 本文に無い。そのため、eMudhra / emSign 系のどの証明書を信頼から外すかは決められていない。`emSign Root CA - G1` の扱いは未定。
- 既存インストールの「問題対象の証明書チェーンが信頼されない」ことの確認は、対象の指紋が無いと行えない。
- sigstore は、リポジトリとクラウド環境のどちらでも使用していないため、版の固定は対象外とした（未使用の確認のみ）。
- uv は版を確認済みだが、リポジトリの CI・スクリプトでは使っていない。CI への uv の追加は行っていない。
- 配布物（Docker image、組み込み Python、portable runtime）は、リポジトリに無いため再 build の対象が特定できない。
- ローカルの各 venv・開発環境の確認は、各環境の担当者が同じ確認を行う必要がある。

