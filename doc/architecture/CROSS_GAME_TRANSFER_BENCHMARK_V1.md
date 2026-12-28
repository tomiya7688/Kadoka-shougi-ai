# ゲーム横断AI移植ベンチマーク v1

- 目的: 「他ゲームで効いた思想」が移植先でも有効かを、baseline と technique 追加版の差分でゲームごとに定量評価するための、共通の実験 manifest・結果 schema・#77 review 記録の流れを定めます。
- 状態: 一部実装（manifest・結果・review 記録の検査はテスト付き。実験の実行と手法の対応付けは未実装。依存: #208、#209、#210）
- 最終確認日: 2026-12-28

## 要約

ゲーム間で rating や score を直接比較せず、同じ seed・同じ計算量・同じ版の baseline と technique 追加版の差分を、移植先ゲームごとに測ります。実験の条件は manifest に固定し、その正規化ハッシュを結果に書きます。失敗した移植も結果として残します。結果から採否を決める記録は、#77 の review 記録として書きます。検査は `tools/transfer_benchmark/transfer_benchmark.py` が行い、テストは `tests/transfer_benchmark/transfer_benchmark_test.py` にあります。

## 方針

- rating と score はゲーム間で直接比較しません。比べるのは、同じゲームの中での baseline と technique の差分（`delta`）です。
- baseline と technique 追加版は、同じ計算量の上限（`compute_budget`）と同じ seed の並びで比べます。
- 結果は seed・config・version（commit と手法の版）を固定し、同じ manifest からやり直せるようにします。
- 失敗した移植も結果に残します。失敗した seed を取り除いた平均は、完了した seed の数を結果に明記します。

## 初期マトリクス

Issue #214 の初期マトリクスを、対象ゲームの game_id（`shogi`・`chess`・`othello`・`mahjong`・`tetris`）で書き直します。「Shougi」は `shogi` です。

| 手法（technique_id 候補）                    | 対象ゲーム                                               | 状態                             |
| -------------------------------------------- | -------------------------------------------------------- | -------------------------------- |
| Alpha-Beta（`alpha_beta`）                   | shogi、chess、othello                                    | 未実装（依存: #208、#209、#210） |
| MCTS（`mcts`）                               | shogi、othello、chess、mahjong                           | 未実装（依存: #208、#209、#210） |
| TD/Value（`td_value`）                       | 全ゲーム候補（shogi、chess、othello、mahjong、tetris）   | 未実装（依存: #208、#209、#210） |
| Uncertainty routing（`uncertainty_routing`） | 全ゲーム候補                                             | 未実装（依存: #208、#209、#210） |
| Beam+Value（`beam_value`）                   | tetris が中心。他ゲームへの応用は実験候補（未定）        | 未実装（依存: #208、#209、#210） |
| Opponent modeling（`opponent_modeling`）     | mahjong が中心。shogi、chess、othello への応用は検討候補 | 未実装（依存: #208、#209、#210） |

## 実験 manifest

1回の実験は、1つの手法を、1つの移植先ゲームで比べる単位です。manifest は次の項目を持ちます。項目の名前と形式は検査スクリプトが決めます。

| 項目             | 内容                                                                                                                                            |
| ---------------- | ----------------------------------------------------------------------------------------------------------------------------------------------- |
| `format`         | `kadoka.transfer_experiment.v1` 固定                                                                                                            |
| `experiment_id`  | 実験の識別子（英数字で始まり、`_` `-` `.` を使える）                                                                                            |
| `game_id`        | 移植先ゲーム（`shogi`・`chess`・`othello`・`mahjong`・`tetris` のいずれか）                                                                     |
| `technique`      | `technique_id`（小文字の識別子）と `technique_version`（空でない文字列）                                                                        |
| `code_revision`  | 実験に使ったコードの commit SHA（40桁）                                                                                                         |
| `metric`         | 比べる指標の `name` と `higher_is_better`。差分の向きを決めます                                                                                 |
| `compute_budget` | 計算量の `unit`（`nodes`・`playouts`・`milliseconds` のいずれか）と `limit`（1以上の整数）。両腕で同じ値です                                    |
| `seeds`          | 評価に使う seed の並び。重複なし、5件以上                                                                                                       |
| `positions`      | 両腕で共通に使う固定局面（1件以上、重複なし）。表記はゲームごと（将棋は SFEN など）で、局面の合法性は各 Game Adapter が確かめます（依存: #208） |
| `arms`           | `baseline` と `technique` の各腕の `name` と `config`（オブジェクト）                                                                           |
| `learning`       | 学習の有無（下の節を参照）                                                                                                                      |
| `porting_record` | 移植記録（[手法移植の出典・ライセンス記録](METHOD_PORTING_PROVENANCE.md)）の識別子。自作で無ければ `null`                                       |
| `failure_policy` | `keep_failed` 固定。失敗した移植を捨てない方針です                                                                                              |

manifest の正規化ハッシュ（キー順と区切りを固定した JSON の SHA-256）を、結果と review 記録に書きます。例は [alpha_beta_othello_manifest.json](../../tools/transfer_benchmark/examples/alpha_beta_othello_manifest.json) にあります。

## 学習や経験からの調整を伴う手法

TD/Value、Uncertainty routing、Opponent modeling は、対局の経験や結果から値や判断を調整します。これらも学習として扱い、次のように manifest に書きます。

- `training_required` を `true` にし、学習に使う対局の seed（`training_seeds`）を評価 seed と分けます。学習に使った対局を評価に使うと、成果を過大に見積もるためです。
- 学習の計算量（`training_budget`）、学習後に使う checkpoint の ID（`checkpoint_id`）、学習データの出どころ（`data_sources`）を書きます。学習データの出どころは、リーグ対局を本線とし、外部棋譜は知識の供給源として分けて書きます（ユーザー指示 D-46〜D-48 に従います）。
- 評価中も値が更新される手法は、更新を有効にした設定を `arms.technique.config` に明記します。
- 学習を使わない手法では、学習の項目をすべて空（`training_seeds` は `[]`、`training_budget` と `checkpoint_id` は `null`、`data_sources` は `[]`）にします。

## 結果 schema

結果は `kadoka.transfer_result.v1` の JSON です。

| 項目                                                     | 内容                                                                                                                                                                                                                                        |
| -------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `manifest_sha256`                                        | 元の manifest の正規化ハッシュ                                                                                                                                                                                                              |
| `experiment_id`、`game_id`、`technique`、`code_revision` | manifest と同じ値でなければなりません                                                                                                                                                                                                       |
| `runs`                                                   | manifest の `seeds` と同じ順に、seed ごとの `baseline` と `technique` を持ちます                                                                                                                                                            |
| 各腕                                                     | `status`（`ok` または `failed`）、`value`（ok の時の数値、failed の時は `null`）、`budget_used`（使った計算量。上限以下）、`error`（failed の時の理由。ok の時は `null`）                                                                   |
| `summary`                                                | `comparison_scope`（`per_game_delta` 固定）、`n_seeds`、`n_complete`（両腕が ok の seed 数）、`n_failed`（どちらかが failed の seed 数）、`mean_delta`（完了した seed の `technique.value - baseline.value` の平均。完了が無ければ `null`） |

結果は rating、elo、score をトップレベルに持ちません。採否は結果の中に書かず、review 記録で書きます。

## 失敗時の扱い

- 失敗した seed は `runs` に残し、`status` を `failed` にして理由を `error` に書きます。
- 失敗の件数は `n_failed` に数えます。失敗を除いた平均は、`n_complete` とともに読むものとします。
- 失敗した seed を `runs` から取り除いた結果は、検査で拒否します。

## #77 review 記録の流れ

1. 手法と移植先ゲームを決め、manifest を作ります。移植元と移植先が違うゲームであることを確かめます。
2. 実行器（未実装。依存: #208、#209、#210）が、manifest の seed ごとに baseline と technique を実行し、結果 JSON を作ります。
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
- テスト: `python3 -I tests/transfer_benchmark/transfer_benchmark_test.py`。CTest の名前は `transfer_benchmark_test` です（`CMakeLists.txt` に登録済み）。

## 案の比較

| 案                                                            | 内容                                                              | 判断                                                                     |
| ------------------------------------------------------------- | ----------------------------------------------------------------- | ------------------------------------------------------------------------ |
| JSON の記録形式と検査 CLI（Python）                           | manifest・結果・review 記録を JSON で固定し、ハッシュで紐付けます | 採用。どのゲームの言語の実行器からも出力でき、記録を保存して照合できます |
| C++ の型と集計ライブラリ（枝 `claude/w8000-i214-1798202723`） | 型・集計・Adapter の口を C++ で持ちます                           | 不採用。記録の保存形式がなく、Adapter の口は #208 の契約と二重になります |
| 両方を取り込む                                                | 同じ schema を2言語で持ちます                                     | 不採用。項目の食い違いが起きます                                         |

採否の下書きを閾値で自動判定する案は、閾値の根拠になる実験がまだ無いため採りません。完了した seed が無い結果だけは `hold` に固定します。

## 未実装（依存先）

次の依存先は main に未取込です。取り込まれるまで、該当する部分はここで止めます。

| 依存先                                         | 止めている部分                                                                                    |
| ---------------------------------------------- | ------------------------------------------------------------------------------------------------- |
| #208（Strategy / Trainer / Game Adapter 契約） | 実験の実行器（manifest の固定局面と seed で両腕を動かし、結果 JSON を作る部分）、局面の表記の検査 |
| #209（AI Technique Manifest v1）               | `technique_id`・`technique_version` と手法 manifest の照合                                        |
| #210（探索ファミリの共通 Searcher）            | Alpha-Beta・MCTS・Expectimax・Beam の腕の実装、計算量の数え方の統一                               |
| #77（横展開 Review テンプレート）              | review 記録の保存場所と正式な項目。取込後に項目名と対象ゲームを合わせます                         |
| #205（手法カタログ）                           | 手法 ID とカタログの対応付け                                                                      |

学習を伴う手法の学習実行と checkpoint の管理も、#208 の Trainer 契約の取込後です。初期マトリクスの各セルの実験は、実行器が入ってから行います。
