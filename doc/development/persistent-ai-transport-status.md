# 常駐AI通信の状況

- 目的: 常駐型AIバックエンドの通信について、CIで確認済みの項目を記録します。
- 状態: 2026-09-16時点の確認結果です。
- 最終確認日: 2026-12-28

> **この文書は日本語正本（canonical document）です。** 常駐型AI通信の確認状況については、この日本語版を正として扱います。

2026-09-16時点で、Kadoka Shougi AI は `PersistentProcessAIBackend` を通じて、常駐型の `external_process` と `script` の Runtime バックエンドに対応しています。

CIで確認済みの項目は次のとおりです。

- Linux のビルド: 成功
- `process_ai_backend_test` を含む Linux の CTest: 成功
- Linux の CLI スモークテスト: 成功
- Windows のビルド: 成功
- `process_ai_backend_test` を含む Windows の CTest: 成功
- Windows の CLI スモークテスト: 成功
- Windows の開発者向け成果物のアップロード: 成功

通信は、バックエンドのインスタンスごとに子プロセスを1つ起動します。SFEN と SearchLimits の要求を stdin と stdout でやり取りし、後続の判断では同じ子プロセスを再利用します。

正本の局面は引き続き `TurnRunner` が管理します。外部の不正な指し手は、入力の Position を変更せずに拒否します。

プロトコルと Runtime の契約は [AIバックエンドの文書](../ai-runtime-backend.md) を参照してください。
