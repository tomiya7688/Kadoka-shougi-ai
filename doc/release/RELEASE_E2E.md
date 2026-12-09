# リリース前E2E検査

- 目的: 1.0.0 のリリース候補を、ビルドして配布成果物（`cmake --install` の結果）に対して検査し、release blocker を判定する。
- 状態: 一部実装（検査の束ね、報告、判定、手動 workflow を実装。長い実 Training test・UI の full profile・Model Hub の基本フローは未実装）
- 最終確認日: 2026-12-09

## 要約

通常の C++ CI より広く・重い検査を、リリース候補ごとに手動で実行する。検査は配布成果物に対して行い、テスト専用の経路だけが成功する状態を許さない。いずれかの検査が失敗すれば release blocker とし、終了コードを 1 にする。

## 対象と責務

| 責務                                                              | 実装                      | 場所                                     |
| --------------------------------------------------------------- | ----------------------- | -------------------------------------- |
| 配布成果物の配置の確認                                                     | 実行器                     | `tools/release_e2e/run_release_e2e.sh` |
| 互換性（JSON・JSONL の round-trip、未知の任意フィールド、version、game_id+ply の結合） | `kadoka_wire_compat`    | `tools/wire_compat/main.cpp`           |
| 学習の煙試験（CI より長い実行は未実装）                                           | `kadoka_training_smoke` | `tools/reference_trainer/smoke`        |
| ユーザーモデルの作成・登録・読込・対局の通し検査                                        | `kadoka_user_model_e2e` | `tools/user_model_e2e`                 |
| CLI の起動確認                                                       | `kadoka_shogi`          | `protocol/cli`                         |
| 手動実行と報告の保存                                                      | GitHub Actions          | `.github/workflows/release-e2e.yml`    |

## 実行方法

1. `cmake --install build --prefix build/stage` で配布成果物を作る。
2. `bash tools/release_e2e/run_release_e2e.sh build/stage build/release-e2e` を実行する。
3. 報告は `build/release-e2e/summary.md`、各検査のログは同じ場所の `*.log` に出る。

GitHub では `Release E2E` を `workflow_dispatch` で手動実行する。報告は `release-e2e-report` の成果物として保存される。

## 判定

- 成果物の配置（`bin`、`share/kadoka/wire_v1`、`share/kadoka/training_smoke`、`share/kadoka/user_model_e2e`）が1つでも無ければ、release blocker とする。
- 検査のいずれかが終了コード 0 以外で終われば、release blocker とする。
- 全検査が成功した時だけ「合格（release blocker は 0 件）」とする。
- 使い方が誤っている時は終了コード 2 とする。

## 設計判断

- **既存の検査を束ねる**: 検査そのものは新しく作らず、通常CIと同じ配布成果物の検査を再利用する。重複した検査を増やして、通常CIとの差が曖昧になるのを避けるため。
- **手動実行のみ**: 重い検査を全 PR で走らせないため、`workflow_dispatch` のみにする。リリースの前に人が実行する。
- **シェル実装**: 外部ライブラリを増やさず、既存の CI と同じ道具（bash、cmake）で動かすため。
- **退けた案**: CTest に組み込む案は、通常の `ctest` が重くなり通常CIの時間を延ばすため退けた。

## 未実装（1.0.0 の完了条件に対して残るもの）

- 実 Training test（CI の煙試験より長い学習）。
- 人間対局の基本フロー、複数 AI 対局、UI Analyzer の full profile（UI の完成に依存）。
- Model Hub と package の基本フロー、crash と error recovery の検査。
- 報告の機械可読形式（現在は Markdown の要約とログ）。

関連: [1.0.0 リリース到達条件](1.0.0.md)、[1.0.0 手動リリース確認チェックリスト](1.0.0-manual-checklist.md)
