# 配布成果物の checksum と Artifact Attestation

- 目的: 配布成果物そのものの SHA-256 と、生成元（GitHub Actions の workflow）の検証手順を定めます。
- 状態: 一部実装です。Linux の tar.gz の checksum と attestation は実装済みです。Windows（Authenticode）と macOS（Developer ID、notarization）は証明書待ちで未実施です（#152）。
- 最終確認日: 2026-12-25
- 承認: 未承認（主担当の判断待ち）
- 関連文書: [1.0.0 リリース到達条件](1.0.0.md)、[リリース前E2E検査](RELEASE_E2E.md)、[ユーザー指示の記録](../development/USER_DIRECTIVES.md)（D-01 から D-18 の方針を含みます）

## 要約

配布する成果物は、実行ファイルだけでなく、ユーザーへ渡る最終成果物（この文書では tar.gz）も検証対象にします。CI は成果物から SHA-256 の checksum（`SHA256SUMS`）を作り、GitHub Artifact Attestation（OIDC を使う keyless な署名）を付けます。署名の名義は Tomiya です。Tomiya 名義の証明書はまだ無いため、attestation の署名者は CI の workflow（`.github/workflows/release-artifacts.yml`）です。CI は付けた attestation を `gh attestation verify` で検証し、失敗した成果物は配布しません。秘密鍵・PFX・keystore はリポジトリに置きません。

## 対象の成果物

| 成果物                                                   | 生成元の workflow                                    | checksum | attestation | 状態                             |
| ----------------------------------------------------- | ------------------------------------------------ | -------- | ----------- | ------------------------------ |
| `KadokaShougiAI-linux-x86_64.tar.gz`（Linux 配布一式）      | `.github/workflows/release-artifacts.yml`        | 実装済み     | 実装済み        | 実装済み（CI の検証を含む）                |
| `SHA256SUMS`（上記 tar.gz の checksum 一覧）                 | 同上                                               | 実装済み     | 実装済み        | 実装済み                           |
| Windows の .exe / .dll（Authenticode）                   | `.github/workflows/windows-build.yml`（開発用の成果物のみ） | 未実施      | 未実施         | 未実施・証明書待ち（#152）。公開配布の経路ではありません |
| macOS の .app / .pkg / .dmg（Developer ID、notarization） | なし                                               | 未実施      | 未実施         | 未実施・証明書待ち（#152）                |
| Android の APK / AAB、container image、Python package 等  | なし（この repo は生成していません）                            | —        | —           | 対象外（生成していないため。生成する時に #152 で追加） |

Linux の tar.gz は `cmake --install` の結果（`stage`）を、ファイル順・所有者・時刻を固定して作ります。archive の名前は `KadokaShougiAI-linux-x86_64` です。

## CI の処理

`release-artifacts.yml` は次の順で処理します。

1. `cmake` で Release 構成を build し、`cmake --install` で `build/stage` へ配置する（テストは含めない）。
1. `build/stage` を tar.gz にまとめ、`gzip -n` で gzip の時刻を消す。
1. `sha256sum` で `SHA256SUMS` を作り、`sha256sum --check` で自己検証する。
1. `actions/attest-build-provenance` で tar.gz と `SHA256SUMS` の両方に attestation を付ける（`id-token: write`、`attestations: write` を job に限って与える）。
1. `gh attestation verify --repo <このリポジトリ>` で、両方の attestation を CI 内で検証する。失敗すると job は失敗する。
1. `dist/` を workflow artifact（`kadoka-linux-distribution`、保存 30 日）として上げる。

この workflow は GitHub Release へ公開しません。公開は、主担当が検証結果を確認した後の別の作業とします。既存の release は書き換えません。

## 利用者向けの検証手順

利用者は、ダウンロードした tar.gz と `SHA256SUMS` を同じディレクトリに置いて検証します。

```bash
# 1. SHA-256 の照合（tar.gz と SHA256SUMS の内容が一致するか）
sha256sum --check SHA256SUMS

# 2. GitHub Artifact Attestation の検証（生成元がこのリポジトリの workflow か）
gh attestation verify KadokaShougiAI-linux-x86_64.tar.gz --repo tomiya7688/Kadoka-shougi-ai
gh attestation verify SHA256SUMS --repo tomiya7688/Kadoka-shougi-ai
```

`gh attestation verify` が成功すると、その成果物はこのリポジトリの GitHub Actions が作ったものだと確認できます。`sha256sum --check` が失敗した成果物は使わないでください。

## 未実施・残件（#152）

- Windows の Authenticode 署名、RFC 3161 の時刻印、CI での署名検証: 証明書と秘密鍵が必要なため、未実施です（証明書待ち）。
- macOS の Developer ID 署名と notarization、Gatekeeper の確認: 未実施です（証明書待ち）。
- 既存の公開成果物の調査と再公開: 未実施です。今回の作業では既存の release を書き換えません。
- 署名者の名義: attestation の署名者は CI の workflow です。Tomiya 名義の証明書は無いため、Tomiya は作者表記としてのみ使います。
- 承認: 未承認（主担当の判断待ち）。

## 仕様不足（#152）

次の項目は仕様が決まっていないため、推測では実装していません。主担当が決めるまで未実装のままにします。

- Windows の証明書: 公開配布に使う Code Signing Certificate の種類（OV / EV / クラウド署名）、発行元、鍵の保管場所（HSM やクラウド署名サービス）が未決です。RFC 3161 の時刻印サーバも未決です。
- macOS の証明書: Developer ID の証明書、notarization に使う資格情報の保管方法が未決です。配布形態（.app / .pkg / .dmg）も未決です。
- 署名者の名義: attestation の署名者は CI の workflow です。Tomiya 名義の証明書で署名するかは未決です。
- 公開の gate: tag push（`v*`）で自動公開するか、手動で公開するかが未決です。現在の workflow は公開しません。
- Android / Package / Container: この repo は APK / AAB、Python package、npm、container image を生成していません。生成する時の方式（Play App Signing、trusted publishing、digest 固定など）は、その作業で決めます。
- 既存の公開成果物: GitHub Release の一覧（REST API、2026-12-25 確認）は 0 件でした。公開済みの成果物が無いため、再署名・再公開の対象はありません。ただし、この確認は主担当が後で再確認します。
- 承認: 未承認です（主担当の判断待ち）。

## 関連

- ワークフロー: `.github/workflows/release-artifacts.yml`
- 回帰検査: `tests/release_artifacts_workflow_test.py`（`python3 -m unittest tests/release_artifacts_workflow_test.py`）。README.md と README.en.md から本文書へのリンクも同じ検査で確かめます。
- 利用者の入口: README.md と README.en.md の「関連」欄から本文書の検証手順へ辿れます。
- 既存の検査: [リリース前E2E検査](RELEASE_E2E.md)（配布一式の中身を検査します。checksum は行いません）
