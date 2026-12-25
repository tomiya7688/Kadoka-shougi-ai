# Go-Explore型 Position Archive v1

- 状態: v1 仕様（依存しない部分のみ実装。実行系は未実装）
- 最終確認日: 2026-12-23

## 目的と使い方

学習データ生成で「珍しい」「評価エンジン間で意見が割れる」「過去の対局で弱点だった」局面を archive に保存し、優先度の高い局面を起点に合法な対局を派生させます。過去の対局を巻き戻して未来の情報を使うことはせず、保存した局面から前向きに進めます。

`PositionArchive` は [Multi-engine Relabeling](MULTI_ENGINE_RELABELING_V1.md) の再評価に先立つ候補の供給元です。`add_observation` で出典付きの観測を登録し、`select_branch_roots` で起点を選び、`plan_branch_rollouts` で派生の依頼を作ります。

## archiveの種類と登録条件

| archive                | 登録条件（既定値）                                    | 根拠                                |
| ---------------------- | --------------------------------------------- | --------------------------------- |
| rare_position          | 出現回数が2回以下                                     | 同じ局面の出現が少ないほど、データに無い局面として珍しい      |
| disagreement_position  | engine disagreementが0.5以上                      | 評価エンジン間で意見が割れる局面は、再評価の情報量が多い      |
| historical_weakness    | 損失の深刻度が0.5以上                                 | 過去の対局で大きく損をした局面は、弱点を補う学習に使える      |

閾値・重みは `ArchivePolicy` で変更できます。登録条件に当たらない局面は保存しません。同じ局面は1件にまとめます。

## 観測の統合

同一のSFEN（盤面・手番・持駒・手数の4欄）は1件にまとめます。

- 出現回数は加算します。
- engine disagreementと損失の深刻度は最大値を残します。
- 出典（`dataset_id`、`dataset_revision`、`sample_id`）は最初の観測のものを残します。

統合後の値で所属を決め直すため、出現回数が上限を超えると珍しい局面の所属を失います。他の所属も無ければ、その局面は削除されます。

## 優先度と新規性

優先度は次の式で求めます。

```text
novelty   = 1 / sqrt(1 + rollout_count)
rarity    = 1 / sqrt(occurrence_count)
priority  = novelty * (rarity_weight * rarity + disagreement_weight * max_disagreement + weakness_weight * max_loss)
```

- 新規性は、その局面からrolloutした回数で下がります。何度も選ばれた局面より、まだ広げていない局面を先に選ぶための仕組みです。
- 既定の重みは全て1です。根拠の重みを変えると、珍しさ・不一致・弱点の比重を調整できます。

## 起点選択とbranch rollout

`select_branch_roots(count)` は優先度の降順で上位 `count` 件を返します。同点は局面の辞書順で並べるため、同じ保存内容なら結果は同じです。`record_rollout(sfen)` で起点からrolloutした回数を記録すると、次回の優先度が下がります。

`plan_branch_rollouts(roots, depth, branch_count)` は起点ごとに `BranchRolloutRequest` を1件作ります。`depth` と `branch_count` は1以上が必要です。

## 件数上限

`max_entries` を超えると、優先度の最も低い局面を退避します。同点は辞書順で先頭の局面を退避します。退避は登録の直後にも起こるため、登録した局面が退避されることがあります。

## 再現性と検証

- 同じ観測の列と方針なら、保存内容と起点の順序は同じになります。
- SFENは4欄の構文だけを検査します。盤面の合法性は検査しません（依存: 局面検証API）。
- 出現回数の合計が `uint64_t` を超える統合は `overflow_error` で拒否し、保存内容を変えません。
- 値域外の閾値・重み・不正な出典は `invalid_argument` で拒否します。
- 検証は `tests/kadoka_position_archive_test.cpp` で行い、CTestの `kadoka_position_archive_test` として登録しています。

## Active Re-evaluationへの変換層

`kadoka/archive/relabel_bridge.hpp` は、archiveの保存局面を再評価の入力 `RelabelSource` へ変換します。

- `to_relabel_source` は出典（dataset_id、dataset_revision、sample_id）と局面を写します。出典が空なら `invalid_argument` で拒否します。
- 元の着手ラベルと評価ラベルは archive に保持しないため、空（nullopt）のまま残します。
- `select_relabel_sources(archive, count)` は `select_branch_roots` の優先度順に変換した一覧を返します。得た一覧は `evaluate_relabel_sample` へそのまま渡せます。

CMakeのターゲットは `kadoka_shogi_archive_relabel_bridge`、試験は CTest の `kadoka_archive_relabel_bridge_test` です。

## 未実装（依存）

- branch rolloutの実行: 合法手生成と対局の前向き進行が必要です（依存: 合法手生成API、Runtime の対局進行）。
- 再評価バッチへの投入: 変換した一覧を再評価バッチの queue へ入れ、結果を保存する統合が必要です（依存: [再評価バッチ実行 v1](RELABEL_BATCH_V1.md)）。
- 経験・結果からの調整: rolloutの結果（再評価でのdisagreementの変化など）を優先度へ戻す仕組みが必要です（依存: 再評価結果の保存、Active Re-evaluation）。現在は、rollout回数による新規性の低下だけを行います。
- 不一致・弱点の値の算出: engine disagreementと損失の深刻度は呼び出し側が与えます。算出方法は別の設計が必要です（依存: [Confidence Scorer](CONFIDENCE_SCORER_V1.md) の入力、対局結果の集計）。

## 仕様不足（#228）

Issue #228 の本文には完了条件のチェックボックスがありません。そのため、残りの要求は `doc/ai_catalog/ISSUES_251-203.md` の「本文の要求」を基にしています。

- branch rolloutの実行（#228）: 合法手生成API（`engine/include/kadoka/movegen.hpp` の `generate_legal_moves`）と、対局の前向き進行の入口（`runtime/src/turn_runner.cpp`）は、現在の作業場にあります。一方で、rolloutの深さ `depth` と `branch_count` の意味、rolloutの結果を記録する形式、保存する局面の更新方法が未定です。仕様が定まるまで実装しません。
- Active Re-evaluationへの接続（#228）: 再評価の評価関数 `evaluate_relabel_sample`（`tools/relabeler/include/kadoka/relabel/relabeler.hpp`）は現在の作業場にあります。[RELABEL_BATCH_V1](RELABEL_BATCH_V1.md) は `RelabelBatchQueue` の元sampleの順序と revision を定めています。一方で、archive から得た一覧（着手ラベルと評価ラベルが空）を queue へ入れる時の revision の決め方と、起点の選び直しを行う単位が #228 に書かれていません。仕様が定まるまで実装しません。
- 数値: rolloutの既定の深さ・分岐数、再評価の件数上限は、仕様がないため決めていません。推測による値は入れていません。
