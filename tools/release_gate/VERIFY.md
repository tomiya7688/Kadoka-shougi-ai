# ダウンロードした配布物の検証方法

署名の名義は Tomiya です。attestation の署名者は、このリポジトリの GitHub Actions の workflow です。

全ファイル（`KadokaShougiAI-linux-x86_64.tar.gz`、`VERIFY.md`、`SHA256SUMS`）を同じディレクトリに置き、次を実行します（GitHub CLI `gh` が必要です）。

```bash
sha256sum --check SHA256SUMS
for file in KadokaShougiAI-linux-x86_64.tar.gz VERIFY.md SHA256SUMS; do
  gh attestation verify "$file" \
    --repo tomiya7688/Kadoka-shougi-ai \
    --signer-workflow tomiya7688/Kadoka-shougi-ai/.github/workflows/release-artifacts.yml
done
```

1つでも失敗した場合は、その配布物を使わないでください。

Windows と macOS の配布物はまだありません。開発用の Windows ビルドは「未署名・検証不可」です。
