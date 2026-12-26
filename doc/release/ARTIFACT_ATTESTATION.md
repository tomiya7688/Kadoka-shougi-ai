# 配布成果物の checksum と Artifact Attestation

- 目的: 配布成果物そのものの SHA-256 と、生成元（GitHub Actions の workflow）の検証手順を定めます。
- 状態: 一部実装です。Linux の tar.gz の checksum と attestation は実装済みです。Windows（Authenticode）と macOS（Developer ID、notarization）は未実装です（依存: 番号未確認。証明書の調達）。
- 最終確認日: 2026-12-26
- 承認: 未承認（主担当の判断待ち）
- 関連文書: [1.0.0 リリース到達条件](1.0.0.md)、[リリース前E2E検査](RELEASE_E2E.md)、[ユーザー指示の記録](../development/USER_DIRECTIVES.md)（D-01 から D-18 の方針を含みます）

## 要約

配布する成果物は、実行ファイルだけでなく、ユーザーへ渡る最終成果物（この文書では tar.gz）も検証対象にします。CI は成果物から SHA-256 の checksum（`SHA256SUMS`）を作り、GitHub Artifact Attestation（OIDC を使う keyless な署名）を付けます。署名の名義は Tomiya です。Tomiya 名義の証明書はまだ無いため、attestation の署名者は CI の workflow（`.github/workflows/release-artifacts.yml`）です。CI は付けた attestation を `gh attestation verify` で検証し、失敗した成果物は配布しません。秘密鍵・PFX・keystore はリポジトリに置きません。

## 対象の成果物

| 成果物                                                   | 生成元の workflow                                    | checksum | attestation | 状態                             |
| ----------------------------------------------------- | ------------------------------------------------ | -------- | ----------- | ------------------------------ |
| `KadokaShougiAI-linux-x86_64.tar.gz`（Linux 配布一式）      | `.github/workflows/release-artifacts.yml`        | 実装済み     | 実装済み        | 実装済み（CI の検証を含む）                |
| `SHA256SUMS`（上記 tar.gz の checksum 一覧）                 | 同上                                               | 実装済み     | 実装済み        | 実装済み                           |
| Windows の .exe / .dll（Authenticode）                   | `.github/workflows/windows-build.yml`（開発用の成果物のみ） | 未実装（依存: 番号未確認。Authenticode 証明書の調達） | 未実装（依存: 番号未確認。証明書の調達） | 未実装。公開配布の経路ではありません |
| macOS の .app / .pkg / .dmg（Developer ID、notarization） | なし                                               | 未実装（依存: 番号未確認。Developer ID 証明書の調達） | 未実装（依存: 番号未確認。Developer ID 証明書の調達） | 未実装（証明書待ち） |
| Android の APK / AAB、container image、Python package 等  | なし（この repo は生成していません）                            | —        | —           | 対象外（生成していないため。生成する時に #152 で追加） |
| CI の試験出力（`training-smoke-output`、`user-model-e2e-output`） | `.github/workflows/ci.yml`                  | 対象外    | 対象外       | 配布物ではない（試験の出力） |
| リリース前E2E検査の報告（`release-e2e-report`）              | `.github/workflows/release-e2e.yml`              | 対象外    | 対象外       | 配布物ではない（検査の報告） |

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

- Windows の Authenticode 署名、RFC 3161 の時刻印、CI での署名検証: 未実装（依存: 番号未確認。Authenticode 証明書の調達）。
- macOS の Developer ID 署名と notarization、Gatekeeper の確認: 未実装（依存: 番号未確認。Developer ID 証明書の調達）。
- CI で本 workflow が成功すること（attestation の付与と検証）: 未確認（依存: push 後の CI 実行。主担当が確認）。
- 現行の公開成果物: 確認済み（2026-12-26、REST API の release 一覧は 0 件）。再署名・再公開の対象は無いため、既存の release は書き換えません。再現不能な古い成果物もありません。
- 署名者の名義: attestation の署名者は CI の workflow です。Tomiya 名義の証明書は無いため、Tomiya は作者表記としてのみ使います。
- 承認: 未承認（主担当の判断待ち）。

## 関連

- ワークフロー: `.github/workflows/release-artifacts.yml`
- 既存の検査: [リリース前E2E検査](RELEASE_E2E.md)（配布一式の中身を検査します。checksum は行いません）
