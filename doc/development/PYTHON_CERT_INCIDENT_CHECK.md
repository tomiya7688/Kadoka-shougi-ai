# Python証明書インシデントの確認記録

- 目的: Issue #151（pip・certifi・uv・sigstore の更新と信頼ストアの確認）の仕様、検査方法、確認結果を記録します。
- 状態: 現行（クラウド環境と CI 定義は対応済み。各ローカル環境は未確認）
- 最終確認日: 2026-12-28

## 要約

- `tools/python_trust_check/script/python_trust_check.py` で、版と信頼ストアを同じ手順で確認できます。
- Python を使う CI の各ジョブは、`tools/requirements-security.txt` の下限版へ更新してから版を検査します。
- クラウド環境の pip・certifi・uv は下限版以上です。sigstore は未導入で、リポジトリでも使っていません。
- 通信で実際に使う設定先（環境変数の CA bundle、OpenSSL の既定、OS の信頼ストア）に emSign の root はありません。
- `certifi.where()` と pip 同梱の certifi には `emSign Root CA - G1` が残っています。このため、対象チェーンを信頼しないという完了条件は未達です。

## 対象の証明書の決め方

Issue 本文には対象の指紋がありません。そこで PyPI の certifi 各版を比べました。

| certifi の版 | 収録されている emSign の root       |
| ---------- | --------------------------- |
| 2026.7.22  | G1、ECC G3、C1、ECC C3（4件）     |
| 2026.10.18 | なし                          |
| 2026.10.19 | G1、C1、ECC C3（ECC G3 以外が戻った） |
| 2026.10.23 | G1                          |
| 2026.11.20 | G1                          |

| 案                    | 内容            | 判断                                       |
| -------------------- | ------------- | ---------------------------------------- |
| A: emSign の4件すべてを対象  | 残っていれば不合格にします | 採用。Issue の「eMudhra / emSign 系」を狭めず、安全側です |
| B: 最新 certifi が外した3件 | G1 を許します      | 不採用。emSign の信頼経路が残ります                    |
| C: 版の下限だけを確認         | 信頼ストアの中身を見ません | 不採用。Issue は実際の CA bundle の確認を求めています      |

- 対象の4件の SHA-256 指紋は、検査スクリプトの `TARGET_ROOTS` にあります。
- 下限の certifi 2026.10.19 は emSign の root を3件含みます。版の更新だけでは条件を満たせません。
- 判定は root の有無で行います。別の信頼された認証局による相互署名の経路は、この検査では分かりません。

## 検査の使い方

```text
python tools/python_trust_check/script/python_trust_check.py
python tools/python_trust_check/script/python_trust_check.py --scan <venvを含むディレクトリ>
python tools/python_trust_check/script/python_trust_check.py --python <別のpython>
python tools/python_trust_check/script/python_trust_check.py --versions-only --require pip --require certifi
```

- 終了コードは、0 が合格、1 が違反あり、2 が入力の誤りです。
- 出力の JSON には、実行ファイル、版、uv の信頼元、CA bundle の実ファイルと件数を残します。
- 読めない bundle、証明書の無い bundle、確認できない Python は合格にしません。
- uv が同梱 root を使う設定は、中身を検査できないため不合格にします。`UV_SYSTEM_CERTS=1` を指定してください。
- macOS のキーチェーンは読みません。macOS では別に確認してください。
- Docker image などの成果物は、このスクリプトをその中で実行して確認します。

### 対象 root が残る場合の対処

```text
python tools/python_trust_check/script/python_trust_check.py --write-filtered-bundle <元のbundle> <出力先>
```

- 対象の4件を除いた bundle を別ファイルに作ります。元のファイルは変更しません。
- 出力先は `SSL_CERT_FILE`、`REQUESTS_CA_BUNDLE`、`PIP_CERT` に指定します。`certifi.where()` を直接読むコードには効きません。
- OS の信頼ストアは、OS の管理手順で無効化してください。このスクリプトは信頼ストアを変更しません。
- 対処の後は、もう一度検査を実行します。

## CI と配布物

- `.github/workflows/ci.yml`、`cpp-safety.yml`（2ジョブ）、`windows-build.yml` に、下限版への更新と版の検査を追加しました。
- CI では版だけを判定します。最新の certifi が G1 を含むため、信頼ストアの判定を必須にすると常に失敗するためです。
- `release-e2e.yml` と `pr-metadata.yml` は pip で何も導入しないため、変更していません。
- 追跡ファイルに Dockerfile、lock、constraints、組み込み Python はありません。`cmake --install` の対象にも Python の実行環境はありません。
- `tools/learning_core/install_backend.sh` は版を固定していません。作成した venv は `--python` で確認してください。

## 確認結果（クラウド環境、2026-12-28）

| 項目       | 必須            | 確認値           |
| -------- | ------------- | ------------- |
| Python   | -             | 3.13.18       |
| pip      | >= 26.2.2     | 26.3          |
| certifi  | >= 2026.10.19 | 2026.11.20    |
| uv       | >= 0.13.4     | 0.13.12       |
| sigstore | >= 4.5.1      | 未導入・リポジトリで未使用 |

`/usr/local/bin/python3` と `/usr/bin/python3` は同じ結果でした。`--scan .` でリポジトリ内に venv は見つかりませんでした。

| 利用元                                         | 件数  | emSign の root |
| ------------------------------------------- | --- | ------------- |
| `certifi.where()`（ユーザー site-packages）       | 113 | G1            |
| pip 同梱の certifi                             | 118 | G1            |
| 環境変数の CA bundle（`PIP_CERT` など）と OpenSSL の既定 | 121 | なし            |
| OS（`/etc/ssl/certs/ca-certificates.crt`）    | 120 | なし            |

uv は `UV_NATIVE_TLS=true` のため OS の信頼ストアを使います。
`--write-filtered-bundle` で `certifi.where()` から1件を除くと、OpenSSL で112件を読み込めることを確認しました。

## 完了条件の状態

| Issue #151 の完了条件                  | 状態  | 根拠                                  |
| --------------------------------- | --- | ----------------------------------- |
| 利用する全Python環境で pip 更新済み           | 残り  | クラウドと CI 定義は対応。ローカル環境は未確認           |
| certifi 更新済み                      | 残り  | 同上                                  |
| 既存インストールの実 CA bundle / 信頼ストアを確認済み | 残り  | クラウドは確認済み。ローカル環境は未確認                |
| 問題対象の証明書チェーンが信頼されないことを確認済み        | 残り  | certifi と pip 同梱 certifi に G1 があります |
| uv 使用箇所は更新済み、または未使用確認済み           | 達成  | 0.13.12。リポジトリ内に使用箇所はありません           |
| sigstore 使用箇所は更新済み、または未使用確認済み     | 達成  | 未使用です                               |
| CI / build / distribution にも反映済み  | 達成  | 上の「CI と配布物」。CI の実行結果は push 後に確認します  |
| テストを実行し、更新による回帰がない                | 残り  | 追加した試験は成功。全試験は CI で確認します            |

## 残る確認

- 各ローカル環境で検査を実行し、結果をこの文書に追記します（#151）。
- G1 を含む certifi を使う環境は、除外した bundle への切り替えと再検証が必要です（#151）。
- G1 を許す判断をする場合は、`TARGET_ROOTS` とこの文書を一緒に変更します（#151）。
