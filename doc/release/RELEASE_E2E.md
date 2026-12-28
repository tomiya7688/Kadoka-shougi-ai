# リリース前E2E検査

- 目的: 1.0.0 のリリース候補を、配布成果物（`cmake --install` の結果）に対して検査し、release blocker（リリースを止める失敗）を判定します。
- 状態: 一部実装です。報告（Markdown と機械で読める result.json）・判定・手動 workflow、固定データの長めの学習、2 つの AI の仮対戦、対局履歴の game_id と ply の検査は実装済みです。人間対局、実データの学習、UI の full profile、Model Hub の基本フローは未接続です。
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
| 仮対戦と対局履歴の検査                                                | `release_checks.py`     | `tools/release_e2e`                    |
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

## 仮対戦と対局履歴の検査（#104）

`tools/release_e2e/release_checks.py` を実行器が呼びます。実行には Python 3 が必要です。

### 仮対戦（multi-ai-match）

- 配布成果物の `bin/kadoka_usi_engine` を、評価項目の違う 2 つの AI（`material=1,king_safety=1` と `material=1`）として、既存の対局ランナー `tools/usi_match/usi_match.py` で対局させます。
- 条件は、2 局（先後を入れ替えます）、seed 1、1 手 2000 ノード、最大 80 手です。値は仮で、品質基準が決まったら見直します（#104）。
- 開始局面は平手に固定します。このエンジンは候補手を返さず決定的に指すため、2 局より増やしても同じ対局の繰り返しになります。
- 次のどれかがあれば release blocker とします。対局ランナーの失敗、局数の不足、`timeout`・`crash`・`none`・`time_forfeit` で終わった対局、手数と指し手の記録の不一致、エンジンの標準エラーの失敗の報告、指し手を配布成果物のエンジンで再生できないことです。
- 出力先は、報告先の `match-work.*/result` です（`games.jsonl` に seed 由来の対局、指し手、終了理由、`summary.json` に参加 AI と勝敗を残します）。
- 勝敗は合否に使いません。強さと品質の判定は、品質基準の定義が必要です。

### 対局履歴（game-history）

- `kadoka_user_model_e2e` が書いた `history.jsonl`（開始局面と終局局面の 2 行）を読み、schema、version、game_id の一致、ply と手番の整合、先頭が平手の開始局面であることを確かめます。
- clock と終局結果の検査は、対局全体の履歴を出力する接続（#85）の後に足します。

### 案の比較

| 案   | 内容                           | 判断                              |
| --- | ---------------------------- | ------------------------------- |
| A   | 既存の対局ランナーと配布成果物のエンジンで対局させる   | 採用します。新しい対局処理を作らず、実際の配布物を動かせます。 |
| B   | C++ の専用の対局ツールを作る             | 対局処理が重複するため、採りません。              |
| C   | 評価対戦の Runner（#69）と画面（#99）を待つ | エンジン単体の対局は依存なしで確かめられるため、採りません。  |

実 Training test は、`training-long`（固定データと固定 seed で 30 epoch）を使います。`kadoka_training_smoke` が、有限の loss、checkpoint の再読込、推論の一致を確かめるため、[1.0.0 リリース到達条件](1.0.0.md) の学習の条件を満たします。

## 未接続（依存する Issue の実装後に繋ぐもの）

- 人間対局の基本フロー: 配布成果物に操作の入口がありません（#84、#87、#97）。
- 実データの長い学習: 実データの Pipeline と Recipe が必要です（#67、#14）。
- 学習・評価の画面を通した仮対戦と評価対戦（#69、#99）。
- GameHistory の clock と終局結果の検査（#85）。
- UI Analyzer の full profile（#103、画面は #97、#98、#99）。
- Model Hub と package の基本フロー: 配布成果物に操作の入口がありません（#40）。
- 品質基準（初心者向けモデルの対局品質）: 固定条件、対局相手、seed が未定義です（#14、#69、#98）。定義されるまで、1.0.0 の到達条件に従いリリース不可とします。

現在の error recovery は、4 つの wire 入力と、学習煙試験・ユーザーモデル E2E の欠損入力と壊れた入力を確かめます。

## テスト用 target の切り離し（実装済み）

CMake の標準オプション `BUILD_TESTING` で、テスト専用の実行ファイル（`*_test` と補助 target）と `add_test` を囲んでいます。既定は ON で、従来どおり全テストが作られます。`-DBUILD_TESTING=OFF` を指定すると、テスト用の実行ファイルは作られません。リリースの検査が使う `kadoka_wire_compat`、`kadoka_training_smoke`、`kadoka_user_model_e2e`、`kadoka_shogi` と、それらが依存するライブラリは OFF でも作られます。

## 実行器の回帰テスト（#104）

`tests/release_e2e/run_release_e2e_contract_test.sh` は、配布成果物を作らずに実行器の契約を確かめます。確かめる内容は次のとおりです。

- 引数が無い時は終了コード 2 で終わること。
- 成果物の配置が無い時は終了コード 1 で、配置の欠落を 4 件数え、`checks` を空にして報告すること。
- 前回の `result.json` を残さず置き換えること。
- 報告先を作れない時は終了コード 1 で、合格にしないこと。

`BUILD_TESTING` が ON で、かつ Windows 以外なら、CTest の `release_e2e_runner_contract_test` として実行されます。

仮対戦と対局履歴の検査の合否判定は、`tests/release_e2e/release_checks_test.py`（CTest の `release_e2e_checks_test`）で確かめます。
