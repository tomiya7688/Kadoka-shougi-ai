# ゲーム横断AI移植ベンチマーク v1

- 目的: 「他ゲームで効いた思想」が移植先でも有効かを、baseline と technique 追加版の差分でゲームごとに定量評価するための、共通の実験 manifest・結果 schema・#77 review 記録の流れを定めます。
- 状態: 一部実装（manifest・結果・review 記録の検査はテスト付き。実験の実行と手法の対応付けは未実装。依存: #205 の手法 manifest と各ゲームの Game Adapter）
- 最終確認日: 2026-12-25

## 要約

ゲーム間で rating や score を直接比較せず、同じ seed・同じ計算量・同じ版の baseline と technique 追加版の差分を、移植先ゲームごとに測ります。実験の条件は manifest に固定し、その正規化ハッシュを結果に書きます。失敗した移植も結果として残します。結果から採否を決める記録は、#77 の review 記録として書きます。検査は `tools/transfer_benchmark/transfer_benchmark.py` が行い、テストは `tests/transfer_benchmark/transfer_benchmark_test.py` にあります。

## 方針

- rating と score はゲーム間で直接比較しません。比べるのは、同じゲームの中での baseline と technique の差分（`delta`）です。
- baseline と technique 追加版は、同じ計算量の上限（`compute_budget`）と同じ seed の並びで比べます。
- 結果は seed・config・version（commit と手法の版）を固定し、同じ manifest からやり直せるようにします。
- 失敗した移植も結果に残します。失敗した seed を取り除いた平均は、完了した seed の数を結果に明記します。

## 初期マトリクス

Issue #214 の初期マトリクスを、対象ゲームの game_id（`shogi`・`chess`・`othello`・`mahjong`・`tetris`）で書き直します。「Shougi」は `shogi` です。

| 手法（technique_id 候補）                        | 対象ゲーム                                      | 状態                                                   |
| ------------------------------------------ | ------------------------------------------ | ---------------------------------------------------- |
| Alpha-Beta（`alpha_beta`）                   | shogi、chess、othello                        | 未実装（依存: #205 の手法 manifest、各ゲームの Game Adapter）        |
| MCTS（`mcts`）                               | shogi、othello、chess、mahjong                | 未実装（依存: #205 の手法 manifest、各ゲームの Game Adapter）        |
| TD/Value（`td_value`）                       | 全ゲーム候補（shogi、chess、othello、mahjong、tetris） | 未実装（依存: #205 の手法 manifest、学習の実行器、各ゲームの Game Adapter） |
| Uncertainty routing（`uncertainty_routing`） | 全ゲーム候補                                     | 未実装（依存: #205 の手法 manifest、各ゲームの Game Adapter）        |
| Beam+Value（`beam_value`）                   | tetris が中心。他ゲームへの応用は実験候補（未定）               | 未実装（依存: #205 の手法 manifest、tetris の Game Adapter）     |
| Opponent modeling（`opponent_modeling`）     | mahjong が中心。shogi、chess、othello への応用は検討候補  | 未実装（依存: #205 の手法 manifest、学習の実行器、各ゲームの Game Adapter） |

## 実験 manifest

1回の実験は、1つの手法を、1つの移植先ゲームで比べる単位です。manifest は次の項目を持ちます。項目の名前と形式は検査スクリプトが決めます。

| 項目               | 内容                                                                             |
| ---------------- | ------------------------------------------------------------------------------ |
| `format`         | `kadoka.transfer_experiment.v1` 固定                                             |
| `experiment_id`  | 実験の識別子（英数字で始まり、`_` `-` `.` を使える）                                               |
| `game_id`        | 移植先ゲーム（`shogi`・`chess`・`othello`・`mahjong`・`tetris` のいずれか）                     |
| `technique`      | `technique_id`（小文字の識別子）と `technique_version`（空でない文字列）                          |
| `code_revision`  | 実験に使ったコードの commit SHA（40桁）                                                     |
| `metric`         | 比べる指標の `name` と `higher_is_better`。差分の向きを決めます                                  |
| `compute_budget` | 計算量の `unit`（`nodes`・`playouts`・`milliseconds` のいずれか）と `limit`（1以上の整数）。両腕で同じ値です |
| `seeds`          | 評価に使う seed の並び。重複なし、5件以上                                                       |
| `arms`           | `baseline` と `technique` の各腕の `name` と `config`（オブジェクト）                        |
| `learning`       | 学習の有無（下の節を参照）                                                                  |
| `porting_record` | 移植記録（[手法移植の出典・ライセンス記録](METHOD_PORTING_PROVENANCE.md)）の識別子。自作で無ければ `null`       |
| `failure_policy` | `keep_failed` 固定。失敗した移植を捨てない方針です                                               |

manifest の正規化ハッシュ（キー順と区切りを固定した JSON の SHA-256）を、結果と review 記録に書きます。例は [alpha_beta_othello_manifest.json](../../tools/transfer_benchmark/examples/alpha_beta_othello_manifest.json) にあります。

## 学習や経験からの調整を伴う手法

TD/Value、Uncertainty routing、Opponent modeling は、対局の経験や結果から値や判断を調整します。これらも学習として扱い、次のように manifest に書きます。

- `training_required` を `true` にし、学習に使う対局の seed（`training_seeds`）を評価 seed と分けます。学習に使った対局を評価に使うと、成果を過大に見積もるためです。
- 学習の計算量（`training_budget`）、学習後に使う checkpoint の ID（`checkpoint_id`）、学習データの出どころ（`data_sources`）を書きます。学習データの出どころは、リーグ対局を本線とし、外部棋譜は知識の供給源として分けて書きます（ユーザー指示 D-46〜D-48 に従います）。
- 評価中も値が更新される手法は、更新を有効にした設定を `arms.technique.config` に明記します。
- 学習を使わない手法では、学習の項目をすべて空（`training_seeds` は `[]`、`training_budget` と `checkpoint_id` は `null`、`data_sources` は `[]`）にします。

## 結果 schema

結果は `kadoka.transfer_result.v1` の JSON です。

| 項目                                                    | 内容                                                                                                                                                                                                |
| ----------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `manifest_sha256`                                     | 元の manifest の正規化ハッシュ                                                                                                                                                                              |
| `experiment_id`、`game_id`、`technique`、`code_revision` | manifest と同じ値でなければなりません                                                                                                                                                                           |
| `runs`                                                | manifest の `seeds` と同じ順に、seed ごとの `baseline` と `technique` を持ちます                                                                                                                                  |
| 各腕                                                    | `status`（`ok` または `failed`）、`value`（ok の時の数値、failed の時は `null`）、`budget_used`（使った計算量。上限以下）、`error`（failed の時の理由。ok の時は `null`）                                                                    |
| `summary`                                             | `comparison_scope`（`per_game_delta` 固定）、`n_seeds`、`n_complete`（両腕が ok の seed 数）、`n_failed`（どちらかが failed の seed 数）、`mean_delta`（完了した seed の `technique.value - baseline.value` の平均。完了が無ければ `null`） |

結果は rating、elo、score をトップレベルに持ちません。採否は結果の中に書かず、review 記録で書きます。

## 失敗時の扱い

- 失敗した seed は `runs` に残し、`status` を `failed` にして理由を `error` に書きます。
- 失敗の件数は `n_failed` に数えます。失敗を除いた平均は、`n_complete` とともに読むものとします。
- 失敗した seed を `runs` から取り除いた結果は、検査で拒否します。

## #77 review 記録の流れ

1. 手法と移植先ゲームを決め、manifest を作ります。移植元と移植先が違うゲームであることを確かめます。
2. 実行器（未実装。依存: #205 と各ゲームの Game Adapter）が、manifest の seed ごとに baseline と technique を実行し、結果 JSON を作ります。
3. `validate-result` で結果を manifest と照合します。`validate-manifest` は manifest 単独の検査に使います。
4. 結果の正規化ハッシュと manifest のハッシュを使い、review 記録（`kadoka.transfer_review.v1`）を作ります。記録の項目は #77 の仕様に従い、適用可能性（applicability）、期待する効果（expected benefit）、コスト（cost）、ゲーム固有の制約（game-specific constraints）、ライセンス（license）、採否（decision: `adopt`・`reject`・`hold`）、理由（reason）です。
5. `validate-review` で review 記録を manifest と結果に照合します。通ったものを、#77 の Issue に紐付けて提出します。

採否の区分は、移植記録の「採用・不採用・保留」と同じ語を使います。`hold` は、出典、ライセンス、適用条件、効果のいずれかが確かめられていない時に使います。

## 決めた値と根拠

- 評価 seed の下限は 5 です。Issue に値がなかったため決めました。少ない seed では、差分の符号が seed の偶然に左右されやすくなります。
- 計算量の単位は `nodes`、`playouts`、`milliseconds` の3つにしました。ゲームごとに探索の単位が違うため、単位は manifest に明記させ、両腕で同じ値を使います。
- 学習 seed と評価 seed の重なりを禁じました。学習の成果を評価で過大に見積もらないためです。
- 採否の区分は移植記録と揃えました。同じ語で記録を追えるようにするためです。
- `rating`、`elo`、`score` のトップレベルへの記入を禁じました。Issue の「ゲーム間で rating を直接比較しない」という方針を、検査で守るためです。

## 検査

- `python3 tools/transfer_benchmark/transfer_benchmark.py validate-manifest <manifest.json>`: manifest を検査します。
- `python3 tools/transfer_benchmark/transfer_benchmark.py validate-result <result.json> [--manifest <manifest.json>]`: 結果を検査し、manifest があれば照合します。
- `python3 tools/transfer_benchmark/transfer_benchmark.py validate-review <review.json> [--manifest ...] [--result ...]`: review 記録を検査し、紐付け先を照合します。
- `python3 tools/transfer_benchmark/transfer_benchmark.py hash <json>`: 正規化ハッシュを表示します。
- テスト: `python3 -I -m unittest discover -s tests/transfer_benchmark -p 'transfer_benchmark_test.py' -t tests/transfer_benchmark`（ファイルパスを直接渡す起動は、モジュール名として解釈されないため使えません）

## 仕様不足（#214）

Issue #214 と #77 の要約には、次の点の具体的な仕様がありません。以下は、この設計で暫定的に決めたものです。確定には #77 の正式仕様か、関係する Issue の確認が必要です。

- #77 の review 記録の各項目（applicability、expected benefit、cost、game-specific constraints、license、decision、reason）の形式（自由記述か、区分か、必須かどうか）は #77 の仕様要約にありません。現在の検査は、項目の存在、文字列が空でないこと、採否の区分、紐付け先との一致を確かめます。項目の中身の形式は確かめません。
- 評価 seed の下限 5、計算量の単位（`nodes`・`playouts`・`milliseconds`）、採否の区分（`adopt`・`reject`・`hold`）は、Issue に値がないため、この設計で決めた暫定値です。
- 手法 ID（`technique_id`）と #205 の手法カタログの対応付け、`technique_version` の形式は #205 の仕様が必要です。
- `porting_record` の識別子の形式が [手法移植の出典・ライセンス記録](METHOD_PORTING_PROVENANCE.md) の識別子と一致するかは未確認です。
- 結果の集計は、完了した seed の差分の平均だけです。ばらつき、信頼区間、検定の扱いは未定です。
- 計算量を揃える比較について、ゲームごとの探索単位（ノード数と playout 数など）の換算は未定です。

## 未実装（依存先）

- 実験の実行器（baseline と technique を seed ごとに動かし、結果 JSON を作る部分）: 依存 #205（手法 manifest と Strategy/Trainer 共通 I/F）、各ゲームの Game Adapter。
- 手法 ID と #205 の手法カタログの対応付け: 依存 #205。
- 学習を伴う手法の学習実行と checkpoint の管理: 依存 #205 の学習 I/F と、既存の checkpoint 管理。
- 初期マトリクスの各セルの実験: 上の実行器が入ってから行います。
