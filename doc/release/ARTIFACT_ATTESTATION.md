# 配布成果物の checksum と Artifact Attestation

- 目的: 配布成果物そのものの SHA-256 と、生成元（GitHub Actions の workflow）の検証手順を定めます。
- 状態: 一部実装です。Linux の tar.gz の checksum と attestation は実装済みです。Windows（Authenticode）と macOS（Developer ID、notarization）は未実装です（#152。証明書の調達待ち）。
- 最終確認日: 2026-12-28
- 承認: 未承認（主担当の判断待ち）
- 関連文書: [1.0.0 リリース到達条件](1.0.0.md)、[リリース前E2E検査](RELEASE_E2E.md)、[ユーザー指示の記録](../development/USER_DIRECTIVES.md)（D-01 から D-18 の方針を含みます）

## 要約

配布する成果物は、実行ファイルだけでなく、ユーザーへ渡る最終成果物（この文書では tar.gz）も検証対象にします。CI は成果物から SHA-256 の checksum（`SHA256SUMS`）を作り、GitHub Artifact Attestation（OIDC を使う keyless な署名）を付けます。署名の名義は Tomiya です。Tomiya 名義の証明書はまだ無いため、attestation の署名者は CI の workflow（`.github/workflows/release-artifacts.yml`）です。CI は release gate（`tools/release_gate/release_gate.py`）で検証し、1件でも失敗した成果物は上げません。秘密鍵・PFX・keystore はリポジトリに置きません。

## 対象の成果物

| 成果物                                                       | 生成元の workflow                                    | checksum                        | attestation                     | 状態                             |
| --------------------------------------------------------- | ------------------------------------------------ | ------------------------------- | ------------------------------- | ------------------------------ |
| `KadokaShougiAI-linux-x86_64.tar.gz`（Linux 配布一式）          | `.github/workflows/release-artifacts.yml`        | 実装済み                            | 実装済み                            | 実装済み（CI の検証を含む）                |
| `SHA256SUMS`（上記 tar.gz の checksum 一覧）                     | 同上                                               | 実装済み                            | 実装済み                            | 実装済み                           |
| `VERIFY.md`（利用者向けの検証手順。Release notes にも同じ内容を使う）           | 同上                                               | 実装済み                            | 実装済み                            | 実装済み                           |
| Windows の .exe / .dll（Authenticode）                       | `.github/workflows/windows-build.yml`（開発用の成果物のみ） | 未実装（#152。Authenticode 証明書の調達待ち） | 未実装（#152。証明書の調達待ち）              | 未実装。公開配布の経路ではありません             |
| macOS の .app / .pkg / .dmg（Developer ID、notarization）     | なし                                               | 未実装（#152。Developer ID 証明書の調達待ち） | 未実装（#152。Developer ID 証明書の調達待ち） | 未実装（#152。証明書の調達待ち）             |
| Android の APK / AAB、container image、Python package 等      | なし（この repo は生成していません）                            | —                               | —                               | 対象外（生成していないため。生成する時に #152 で追加） |
| CI の試験出力（`training-smoke-output`、`user-model-e2e-output`） | `.github/workflows/ci.yml`                       | 対象外                             | 対象外                             | 配布物ではない（試験の出力）                 |
| リリース前E2E検査の報告（`release-e2e-report`）                       | `.github/workflows/release-e2e.yml`              | 対象外                             | 対象外                             | 配布物ではない（検査の報告）                 |

Linux の tar.gz は `cmake --install` の結果（`stage`）を、ファイル順・所有者・時刻を固定して作ります。archive の名前は `KadokaShougiAI-linux-x86_64` です。

## CI の処理

`release-artifacts.yml` は次の順で処理します。

1. 追跡中のファイルに秘密鍵・鍵ストアが無いことを確かめる（`release_gate.py secrets`。通常の CI でも実行する）。
2. `cmake` で Release 構成を build し、`cmake --install` で `build/stage` へ配置して tar.gz にまとめる。
3. `VERIFY.md` を `dist/` へ置き、tar.gz と `VERIFY.md` の `SHA256SUMS` を作る。
4. `actions/attest-build-provenance` で3ファイル全てに attestation を付ける（`id-token: write`、`attestations: write` は job に限る）。
5. release gate（`release_gate.py verify`）で検証する。
6. gate が成功した場合だけ、`dist/` を workflow artifact（`kadoka-linux-distribution`、保存 30 日）として上げる。

この workflow は GitHub Release へ公開しません。

## release gate の仕様

次のどれかに当てはまると、終了コード 1 で止めます。

- `SHA256SUMS` が無い、行の形式が不正、名前が重複する、ディレクトリを含む。
- `SHA256SUMS` の一覧と `dist/` のファイルに過不足がある、通常ファイル以外がある。
- archive が無い、または `.tar.gz` と `VERIFY.md` 以外の種類がある（`.exe`、`.msi`、`.apk`、`.whl`、`.dmg` などは検証方式を実装するまで拒否する）。
- SHA-256 が一致しない。
- archive の中に秘密鍵・鍵ストアがある。
- `SHA256SUMS` を含むいずれかのファイルが、`--repo` と `--signer-workflow` を指定した `gh attestation verify` に失敗する。

## 採用した案と理由

| 判断      | 採用                                      | 退けた案と理由                                                    |
| ------- | --------------------------------------- | ---------------------------------------------------------- |
| gate の形 | 1つの script にまとめて試験する                    | workflow に `gh` の行を並べる案。過不足や未対応の種類を拒否できず、試験もできない           |
| 公開の自動化  | しない。公開する場合は gate に成功した `dist/` だけを手動で使う | tag で Release を自動作成する案。`contents: write` の追加と外部公開の判断が必要になる |
| 署名者の確認  | `--signer-workflow` まで指定する              | `--repo` だけの案。同じリポジトリの別の workflow が作った成果物も通る               |
| SBOM    | 生成しない（外部の依存ライブラリを同梱していないため、対象外）         | 生成する案。生成する時に対応の検証も追加する                                     |

## Windows の検証 gate

`tools/release_gate/verify_authenticode.ps1` は、署名が有効、時刻印がある、自己署名でない、の3点を満たさないファイルを拒否します。Windows の CI で、未署名の build を拒否し、署名済みの `pwsh.exe` を通すことを確かめます。署名する処理（信頼された Code Signing Certificate と RFC 3161 の時刻印）と Windows の公開経路は未接続です（#152。証明書の調達待ち）。開発用の Windows ビルドには `UNSIGNED.txt`（未署名・検証不可）を入れます。

## 利用者向けの検証手順

手順の正本は [VERIFY.md](../../tools/release_gate/VERIFY.md) です。配布一式にも同じファイルを入れ、README からもたどれます。Release を公開する場合は、この内容を Release notes に載せます。

## 未実施・残件（#152）

- Windows の Authenticode 署名、RFC 3161 の時刻印、Publisher が表示される配布経路: 未実装（#152。Authenticode 証明書の調達待ち）。検証 gate は実装済みです。
- Windows の CI での検証 gate の自己確認: 未確認（push 後の CI 実行が必要。開発環境に `pwsh` が無いため）。
- macOS の Developer ID 署名と notarization、Gatekeeper の確認: 未実装（#152。Developer ID 証明書の調達待ち）。
- CI で本 workflow が成功すること（attestation の付与と検証）: 未確認（依存: push 後の CI 実行。主担当が確認）。
- 現行の公開成果物: 確認済み（2026-12-26、REST API の release 一覧は 0 件）。再署名・再公開の対象は無いため、既存の release は書き換えません。再現不能な古い成果物もありません。
- 署名者の名義: attestation の署名者は CI の workflow です。Tomiya 名義の証明書は無いため、Tomiya は作者表記としてのみ使います。
- 承認: 未承認（主担当の判断待ち）。

## 関連

- ワークフロー: `.github/workflows/release-artifacts.yml`
- 既存の検査: [リリース前E2E検査](RELEASE_E2E.md)（配布一式の中身を検査します。checksum は行いません）
