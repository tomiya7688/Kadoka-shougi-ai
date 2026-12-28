# リリース前E2E検査

- 目的: 1.0.0 のリリース候補を、配布成果物（`cmake --install` の結果）に対して検査し、release blocker（リリースを止める失敗）を判定します。
- 状態: 一部実装です。報告（Markdown と機械で読める result.json）・判定・手動 workflow は実装済みです。長い実 Training test、UI の full profile、Model Hub の基本フローは未実装です。
- 最終確認日: 2026-12-28
- 関連文書: [1.0.0 リリース到達条件](1.0.0.md)、[1.0.0 手動リリース確認チェックリスト](1.0.0-manual-checklist.md)、[実行手順](RELEASE_E2E_RUNBOOK.md)、[ADR-0001](../adr/0001-release-e2e-runner.md)

## 要約

リリース候補ごとに、配布成果物へ既存の検査を実行します。検査は配布成果物の中身を対象にし、テスト専用の経路だけが成功する状態を許しません。いずれかの検査が失敗すると release blocker とし、終了コードを 1 にします。

この検査の対象は Linux の配布成果物だけです。Windows の配布成果物は検査しません。Windows の確認は、1.0.0 の手動リリース確認と別の作業で行います。

この検査は、通常の C++ CI（E2E: エンドツーエンド検査、つまり最初から最後まで通す検査）の代わりではありません。通常 CI が実行する `ctest` は、この検査には含まれません。両方を通して、リリース候補を判定します。

## 対象と責務

| 責務                                                         | 実装                      | 場所                                     |
| ---------------------------------------------------------- | ----------------------- | -------------------------------------- |
| 配布成果物の配置の確認                                                | 実行器                     | `tools/release_e2e/run_release_e2e.sh` |
| 互換性（JSON・JSONL の往復変換、未知の任意フィールド、version、game_id と ply の結合） | `kadoka_wire_compat`    | `tools/wire_compat/main.cpp`           |
| 学習の煙試験（CI より長い実行は未実装）                                      | `kadoka_training_smoke` | `tools/reference_trainer/smoke`        |
| ユーザーモデルの作成・登録・読込・対局の通し検査                                   | `kadoka_user_model_e2e` | `tools/user_model_e2e`                 |
| CLI の起動確認                                                  | `kadoka_shogi`          | `protocol/cli`                         |
| 手動実行と報告の保存                                                 | GitHub Actions          | `.github/workflows/release-e2e.yml`    |

## 報告と判定

- 報告は `summary.md` に表で書きます。各検査のログは同じ場所の `<検査名>.log` に置き、報告からは相対名で示します。

- 同じ内容を `result.json`（同じ報告先）にも書きます。JSON は 1 個で、キーは次のとおりです。

  ```json
  {"verdict":"pass","release_blockers":0,"checks":[{"name":"wire-compat","status":"pass","exit_code":0,"log":"wire-compat.log"}]}
  ```

  - `verdict`: `pass`（合格）または `fail`（不合格）です。
  - `release_blockers`: release blocker の件数です。
  - `checks`: 検査ごとの要素です。`name` は検査名、`status` は `pass` または `fail`、`exit_code` は終了コード、`log` は報告先からの相対パスです。
  - `checks` に入るのは、実行した検査（通常の検査と不正入力の検査）だけです。成果物の配置の不足は `release_blockers` に数えますが、`checks` には入りません。
  - 一時ファイルに書いてから置き換えます。書けない時は終了コード 1 にします。
  - 実行のたびに、前回の `result.json` を消してから書きます。

- CLI の引数の契約を確かめます。`--help` は使い方を標準出力に出して終了コード 0、未知のオプションは使い方を標準エラーに出して終了コード 2 で終わります。

- 成果物の配置（`bin`、`share/kadoka/wire_v1`、`share/kadoka/training_smoke`、`share/kadoka/user_model_e2e`）が1つでも無ければ、release blocker とします。

- 検査が終了コード 0 以外で終われば、release blocker とします。

- 不正入力の検査（error recovery）は、終了コード 1 で clean に失敗することを求めます。信号による終了（クラッシュ）や、ほかの終了コードは release blocker とします。対象は、存在しない入力と、壊れた fixture を配布成果物の複製に置いた場合です。配布物本体は変えません。

- 報告を書けない時も、合格とはせず release blocker とします。

- 全検査が成功した時だけ「合格（release blocker は 0 件）」とします。

- 使い方が誤っている時は終了コード 2 とします。

## 設計判断

- **既存の検査を束ねる**: 検査そのものは新しく作らず、通常 CI と同じ配布成果物の検査を再利用します。同じ検査を増やすと、通常 CI との差が分かりにくくなるためです。
- **手動実行のみ**: 重い検査を全 PR で走らせないため、`workflow_dispatch`（手動実行）のみにします。
- **シェル実装**: 外部の道具を増やさず、既存の CI と同じ bash と cmake で動かします。
- **同時実行を拒否する**: 同じ報告先の同時実行はロックで拒否します。ログや作業ディレクトリが混ざるのを防ぐためです。
- **作業ディレクトリは毎回新しく作る**: 既存のデータを消さないよう、検査ごとの作業ディレクトリは実行のたびに新しく作ります。

判断の理由と却下案は [ADR-0001](../adr/0001-release-e2e-runner.md) に記録しています。

## 未実装（1.0.0 の完了条件に対して残るもの）

- 実データでの長い学習（実データの学習は未実装。epoch 数を指定した長めの学習は training-long で確かめています）。
- 人間対局の基本フロー、複数 AI 対局、UI Analyzer の full profile（UI の完成に依存）。
- Model Hub と package の基本フロー。
- crash の検査（不正入力での信号終了の網羅）。現在は 4 つの wire 入力（存在しない入力、壊れた fixture、切り詰めた fixture、空の fixture）と、学習煙試験・ユーザーモデル E2E の欠損入力 2 つ（計 6 つ）を確かめています。

## テスト用 target の切り離し（実装済み）

CMake の標準オプション `BUILD_TESTING` で、テスト専用の実行ファイル（`*_test` と補助 target）と `add_test` を囲んでいます。既定は ON で、従来どおり全テストが作られます。`-DBUILD_TESTING=OFF` を指定すると、テスト用の実行ファイルは作られません。リリースの検査が使う `kadoka_wire_compat`、`kadoka_training_smoke`、`kadoka_user_model_e2e`、`kadoka_shogi` と、それらが依存するライブラリは OFF でも作られます。

## 実行器の回帰テスト（#104）

`tests/release_e2e/run_release_e2e_contract_test.sh` は、配布成果物を作らずに実行器の契約を確かめます。確かめる内容は次のとおりです。

- 引数が無い時は終了コード 2 で終わること。
- 成果物の配置が無い時は終了コード 1 で、配置の欠落を 4 件数え、`checks` を空にして報告すること。
- 前回の `result.json` を残さず置き換えること。
- 報告先を作れない時は終了コード 1 で、合格にしないこと。

`BUILD_TESTING` が ON で、かつ Windows 以外なら、CTest の `release_e2e_runner_contract_test` として実行されます。

## 仕様不足（#104）

次の項目は、1.0.0 の完了条件を検査するための仕様が無いため、実装していません。推測で検査内容や合格基準を決めず、仕様が決まるまで未実装のままにします。

- **人間対局の基本フロー**: 開始、駒移動、持ち駒、成り、違法手からの再操作、投了・終局表示を、配布成果物の上でどの入口（CLI、UI の自動操作、headless の入力列）で操作するかが未定です。 依存: 人間対局の操作入口（CLI・UI 自動操作・headless 入力列のどれか）の仕様決定と、UI 実装 未実装（依存: #97 Game UI、#87 違法手の再操作、#84 Player API。操作入口の仕様は未決定）
- **複数 AI 対局**: 局数、seed、参加させるモデルの指定方法、勝敗・中断・エラーの判定基準、出力先の形式が未定です。 依存: 局数・seed・モデル指定方法・判定基準・出力形式の仕様決定 未実装（依存: 仕様未決定。対応する Issue は無く、#96 の到達条件にも記載なし）
- **実 Training test（CI smoke より長い検査）**: `training-long` は epoch 数だけを変えた実行で、データと合格基準が未定です。有限の loss/metric の記録、checkpoint の再読込と推論を確かめる基準も未定です。 依存: 実データ、合格基準（有限の loss/metric、checkpoint 再読込）の仕様決定 未実装（依存: #99 学習・評価UI、#100 軽量 Training Smoke の通常CI化。データと合格基準の仕様は未決定）
- **UI Analyzer の full profile**: profile の名前、実行の入口、必須検査の一覧が未定です。 依存: profile の名前・入口・必須検査一覧の仕様決定と、UI Analyzer 実装 未実装（依存: #103 UI Analyzer v1。profile の仕様は未決定）
- **Model Hub と package の基本フロー**: package の形式、Model Hub の操作の入口、基本フローの手順が未定です。 依存: package 形式と Model Hub の操作入口の仕様決定 未実装（依存: #94 Model Hub・AI Package 文書、#40 download・hash 検証、#61 manifest 権限・resource schema、#63 Sandboxed AI Runner、#80 Security Profile 保存。操作入口の仕様は未決定）
- **GameHistory 整合性**: 配布成果物に対して確かめる項目（game_id と ply の結合、clock、終局結果など）の一覧が、実行器には未定です。 依存: 確かめる項目一覧（game_id と ply の結合、clock、終局結果など）の仕様決定 未実装（依存: #102 Player JSON / GameHistory JSONL 入出力回帰テスト。確かめる項目一覧は未決定）
- **品質基準（初心者向けモデル）**: 1.0.0 の到達条件は、公開された固定条件・対局相手・seed による品質基準が未定義なら、リリース不可としています。この基準が未定義のため、この検査では品質の判定をしません。 依存: 固定条件・対局相手・seed を含む品質基準の仕様決定 未実装（依存: #96 リリース到達条件に品質基準の定義が無いため、固定条件・対局相手・seed の仕様決定が必要）
