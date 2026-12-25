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
- 未実施: CI で `pip >= 26.2.2` を保証する手順は無い。CI の pip を固定する変更は Issue #151 の範囲で別途判断する。
- 未確認: 実機の venv、実 CA bundle、OS trust store、Docker image、配布物の確認と再 build は、この環境では行っていない（#151）。
- 承認: 未承認（主担当の判断待ち）

## 完了条件の状態（2026-12-23）

| 完了条件 | 状態 | 根拠 |
| -------- | ---- | ---- |
| 利用する全Python環境でpip更新済み | 一部（クラウド環境のみ） | pip 26.3。実機・Docker は未確認 |
| certifi更新済み | 一部（クラウド環境のみ） | certifi 2026.11.20 |
| 既存インストールの実CA bundle / trust storeを確認済み | 一部（クラウド環境のみ） | `certifi.where()` を確認。OS trust store は未確認 |
| 問題対象の証明書チェーンが実利用環境で信頼されないことを確認済み | 未完了 | 仕様不足（#151）を参照 |
| uv使用箇所は更新済み、または未使用確認済み | 一部（クラウド環境のみ） | uv 0.13.12。リポジトリ内の uv 使用箇所は grep で未検出 |
| sigstore使用箇所は更新済み、または未使用確認済み | 完了（未使用） | 未インストール・リポジトリで未使用 |
| CI / build / distributionにも反映済み | 未完了 | リポジトリに版固定は無い。CI の pip 保証は仕様不足（#151） |
| テストを実行し、更新による回帰がない | 未完了 | 本作業は文書のみの変更。実機の回帰試験は未実施 |

## 仕様不足（#151）

以下は、Issue #151 の完了条件を満たすために必要な情報が Issue 本文に無いため、この文書では進めない。

- 対象の証明書: 信頼から外す対象の証明書の指紋または名称が無い。このため「問題対象の証明書チェーンが実利用環境で信頼されないこと」を確認できない。
- 信頼ストアの対応方針: eMudhra 系の `emSign Root CA - G1` を、CA bundle から除外するか、OS 側で無効化するかが決まっていない。
- CI の pip 版保証: `.github/workflows/ci.yml` の pip を `>= 26.2.2` に固定するか、setup-python 同梱の pip に任せるかが決まっていない。
- 配布物・Docker・組み込み Python: 追跡ファイルに Dockerfile や配布用 runtime が無い。対象とするか、対象外とするかが決まっていない。
- 各ローカル環境: venv と OS trust store の確認は、ローカル環境の作業として別に行う必要がある。
