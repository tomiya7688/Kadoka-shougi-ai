# Pure Best-First Search の監査修正（#540）v1

- 目的: #482 の pure_best_first_search を静的差分で監査した結果（#540）を反映し、深さ・消費量・設定の識別を正しく報告する仕様を定めます。
- 状態: 実装済み（単体試験と40局の対局試験は通過。CI は未実施）
- 最終確認日: 2026-12-28
- 関連: [PURE_REFERENCE_AI_DESIGN（#482 の個別設計）](../development/PURE_REFERENCE_AI_DESIGN.md)、[競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)、Issue #482（親の設計）、#536（実装）、#505（全 AI 再監査）、#540（本件）

## 要約

#540 は、#482 の実装を監査して見つかった次の不正確さを直します。

1. `SearchResult.depth` が設定上限を返しており、予算で止まった時の実際の深さと一致しない。
2. `nodes`（展開回数）に、生成・評価・終局の数が無く、消費量の意味が分からない。
3. 合法手が無く閉じただけの葉も展開回数に数えていた。
4. 参加者の設定 hash に `incremental_repetition` が入らず、判定方式が違う個体が同じ ID になり得た。

修正後は、`depth` を完全探索深度（全ての深さ以下が解決済みの最大）にし、設定上限・最大生成深度・最大展開深度・評価数・終局数を `info` に書きます。設定 hash には判定方式を入れます。探索の手の選び方は変えません。既存の対局試験（`kadoka_pure_best_first_match_test`）は、変更後も通ります。

## 対象と範囲

- 対象: `tools/pure_best_first_search`（純粋な探索核、Core の Engine 派生、Registry 参加者の設定 hash）と、その試験。
- 対象外:
  - 共通の `shogi::SearchResult` の型や契約（共通 API）は変えません。
  - 評価関数は固定の `MaterialEvaluator` のままです。
  - 既定値（深さ上限 4、展開回数 2000）は #482 の比較で見直します（暫定の値。#482）。
  - 学習や、数値をリーグで自動調整する仕組みは作りません。#540 がそれを求めていないためです。
  - 時間の計測は探索内で行いません。時間の比較は対局の試験で行います。

## 深さの定義

| 名前     | 意味                          | 報告先                                              |
| ------ | --------------------------- | ------------------------------------------------ |
| 設定上限   | 設定と制限の小さい方の深さ上限             | `info` の `max_depth`                             |
| 最大生成深度 | 作成したノードの最大の深さ               | `info` の `max_created_depth`                     |
| 最大展開深度 | 子を作った葉の最大の深さ（展開なしは0）        | `info` の `max_expanded_depth`                    |
| 完全探索深度 | 全ての深さ以下のノードが展開済みか閉じている最大の深さ | `SearchResult.depth` と `info` の `complete_depth` |

完全探索深度の求め方は次のとおりです。

- 未展開かつ閉じていないノードが1つも無ければ、最大生成深度を使います。
- 残っていれば、その最も浅い深さの1つ手前を使います。
- 根の子がまだ展開されていない時は0になります。

完全探索深度を `depth` にしたのは、予算や時間で止まった後でも必ず成り立つ値だからです。

共通の `shogi::SearchResult.depth` の契約も確認しました。型（`engine/include/kadoka/engine.hpp`）には意味の注記がありません。反復深化を使う探索（`tools/alpha_beta`、`tools/population` の PVS と、その `depth_reached` を写す CMA-ES などの呼び出し側）は、完了した深さを入れます。完全探索深度はこの意味と一致するため、共通APIは変えません。1手読みの探索は固定値を入れていて、本件の対象外です。

退けた案:

- 最大展開深度を `depth` にする案は、途中まで展開した深さを完全な探索と誤読させるため退けました。
- 設定上限のままにする案は、予算切れの時に実際と一致しないため退けました。

## 消費量の数え方

| 名前     | 数え方                            | 報告先                                        |
| ------ | ------------------------------ | ------------------------------------------ |
| 展開回数   | 子を実際に作った葉の数。合法手が無く閉じただけの葉は含まない | `SearchResult.nodes`、`info` の `expansions` |
| 作成ノード数 | 作成した全ノード（根の子、終局、深さ上限の葉を含む）     | `info` の `nodes_created`                   |
| 評価数    | 静的評価を行ったノード数                   | `info` の `evaluations`                     |
| 終局数    | 終局と判定したノード数                    | `info` の `terminal_nodes`                  |

`nodes` は展開回数のままにします。作成ノード数と評価数は `info` に書きます。

## 停止理由と比較の意味

停止理由は `info` の `stop` に書きます（`exhausted` / `node_budget` / `deadline` / `cancelled`）。

- 同一予算の比較: 展開回数を揃えます。ただし1回の展開は子の生成と評価を含むため、作成ノード数は揃いません。結果表の単位は「展開」と書きます。
- 同一時間の比較: 時間を揃えます。時間は対局の試験（`kadoka_pure_best_first_match_test`）が測り、1手の消費量と p95 時間を記録します。探索内の時間は `info` に入れません（同じ入力でも変わるため）。

## 設定の識別

`make_registry_participant` の `search_config_hash` に `incremental_repetition` を加えます。他の設定（`max_depth`、`expansion_budget`、`seed`、`evaluator`）は従来どおりです。

- 既定値の `expansion_budget`（2000、暫定。#482）と `max_depth`（4、暫定。#482）は、設定 hash に含まれます。
- 制限で上書きされた値（要求の `node_limit` や `depth_limit`）は、設定 hash に入りません。`info` の `max_depth` と `expansion_budget` で確かめます。
- 永続の Registry 文書は無いため（[#482 の登録先](../development/PURE_REFERENCE_AI_DESIGN.md)）、個体 ID の変更による移行は必要ありません。

## 千日手の差分判定

差分判定（`incremental_repetition`、既定 true）と履歴全体の判定（false）は、同じ最善手・評価値・展開回数になることを求めます。`kadoka_pure_best_first_core_test` の次の試験で確かめます。

| 履歴 | 試験 |
|---|---|
| 60手の履歴 | `test_incremental_repetition_reduces_full_checks`（判定回数の減少も確認） |
| 8・24・40手の接頭辞 × 200・600ノード | `test_incremental_repetition_equivalence_on_several_histories` |
| 連続王手の循環（先手・後手が反則側） | `test_perpetual_check_loser_is_avoided` |
| 王手の無い千日手（引き分け）の循環 | `test_draw_repetition_equivalence` |

設定 hash と ID が判定方式で変わることは `test_registry_id_reflects_repetition_mode` で確かめます。

## 回帰試験

| 条件 | 試験 |
|---|---|
| 早期停止・根のみ | `test_mated_root_has_no_move`、合成木の `test_depth_and_counter_reporting`（根の即詰み） |
| 深さ上限到達 | `test_depth_limit_reached`（深さ1と2）、合成木の完全探索 |
| 千日手 | 上の表の循環の2件 |
| 短時間制限 | `test_limits_mapping`（0ミリ秒）、`test_short_time_limit`（1ミリ秒） |

`test_short_time_limit` の1ミリ秒は試験用の小さい値です（#540）。初期局面の深さ4の探索はこの時間では終わりません。

## 実行結果（2026-12-28）

Release ビルド、`taskset -c 0`、`-j1` で実行しました。実行中のマシンは他の作業で高負荷（load average 約15、4コア）でした。このため時間の値は比較に使いません。

| 試験 | 終了コード |
|---|---:|
| `kadoka_pure_best_first_search_test` | 0 |
| `kadoka_pure_best_first_core_test` | 0 |
| `kadoka_pure_best_first_match_test`（初手3手おき、40局） | 0 |

対局の試験の結果（基準は同じ評価器の αβ 深さ2。合法性違反は0）:

| 比較 | Best-First の勝率 | 悪手率 | 1手の消費量 | 時間の扱い |
|---|---:|---:|---|---|
| 同一予算（120） | 0.75 | 0.0043 | 展開120 | 参考外（高負荷） |
| 同一時間（10ミリ秒） | 0.25 | 0.074 | 展開1.7 | 参考外（高負荷。10ミリ秒でほとんど展開できていない） |

同一予算の勝率は #482 の測定（60局、0.750）と同じです。同一時間の結果は負荷の影響を受けるため、時間の比較には #482 の測定値を使います。

## 残り（未解決事項）

- CI の確認（PR 作成後）。
- 既定値（深さ上限4、展開回数2000。暫定、#482）の見直しは #482 で扱います。
- #505 の全 AI 再監査での扱いは #505 で扱います。

## 承認

- 承認: 未承認（主担当の判断待ち）
