# Tuned Tree 探索ログの教師候補出力（v1）

- 目的: 探索木（Pure Tree）の局面ごとの探索結果を、教師候補として保存する JSON Lines 形式（`kadoka.tuned_tree_teacher.v1`）と、その出力関数（exporter）を定めます。来歴（アルゴリズム名・版・事前確率の供給元）を各行に残します。
- 状態: 実装済み（exporter・来歴・形式の検査をテスト付きで実装。学習と改善判定は未実施）
- 最終確認日: 2026-12-25
- 親ページ: [Pure Tree v1 永続形式](../ai/tree/PURE_TREE_V1.md)
- 関連: [探索戦略の交換可能な境界（UCT・PUCT）（v1）](TREE_SEARCH_STRATEGY_V1.md)、[教師データの出所と過学習の防止 v1](TRAINING_DATA_SOURCES_V1.md)、[Kadoka Best 構成manifest v1](../ai/KADOKA_BEST_MANIFEST_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

探索木の各局面について、候補の手（辺）ごとの訪問回数・平均評価値・出所別統計と、局面の探索後の値・深さ・勝敗の統計を、1局面1行の JSON Lines にします。各行には、どのアルゴリズムの版で、どの事前確率の供給元を使ったかを書きます。事前確率は木に保存されないため、呼び出し側が与えます。与えない場合は不明（`null`）と書き、0 とは書きません。

## 範囲

- 対象: `kadoka::tuned_tree::export_teacher_jsonl`（文字列へ出力）と `write_teacher_jsonl`（出力ストリームへ書き込み、失敗を例外にする）。実装は `tools/tuned_tree/`、CMake ターゲットは `kadoka_shogi_tuned_tree_export`。
- 検査: `kadoka_tuned_tree_teacher_export_test`（CTest 登録）。
- 対象外: 探索の実行（木を作る処理）、事前確率の学習、学習の実行、改善判定（下の「未実装の範囲」）。

## 出力形式（kadoka.tuned_tree_teacher.v1）

出力は UTF-8 の JSON Lines です。1行が1局面で、末尾は改行で終わります。候補（辺）を持つ局面だけを出力します。

| キー | 型 | 意味 |
| --- | --- | --- |
| `format` | 文字列 | 固定値 `kadoka.tuned_tree_teacher.v1` |
| `position` | 文字列 | 局面識別子（`PureTreeNode::position_identity`） |
| `node_id` | 文字列 | 局面ノードの識別子 |
| `depth` | 整数 | ルートからの辺の数（ルートは 0） |
| `result` | オブジェクト | 局面ノード自身の `visits`・`wins`・`losses`・`draws` |
| `post_search_value` | 数値 | 局面ノードの探索後の平均評価値（手番視点。`mean_value`） |
| `candidates` | 配列 | 局面から出る辺。木の並び順 |
| `provenance` | オブジェクト | 来歴（下の表） |

候補の要素は次のとおりです。

| キー | 型 | 意味 |
| --- | --- | --- |
| `edge_id` | 文字列 | 辺の識別子 |
| `move_usi` | 文字列 | USI 形式の着手 |
| `visits`・`wins`・`losses`・`draws` | 整数 | 辺の探索統計 |
| `mean_value` | 数値 | 辺の平均評価値 |
| `prior` | 数値または `null` | 事前確率。供給元が無い、または関数が `nullopt` を返すときは `null` |
| `source_stats` | オブジェクト | 出所（`self`・`league`・`external`・`human`・`imported_model`）の5件すべて。各件は `visits`・`wins`・`losses`・`value_sum` |

来歴（`provenance`）は次のとおりです。

| キー | 意味 |
| --- | --- |
| `algorithm` | 探索アルゴリズムの名前。空では出力しない |
| `version` | 探索アルゴリズムの版。空では出力しない |
| `prior_source` | 事前確率の供給元の名前。供給元が無いときは `none` |
| `tree_schema_version` | 木の永続形式の版（`kPureTreeSchemaVersion`） |
| `tree_root_node_id` | 木のルート識別子 |
| `tree_node_count`・`tree_edge_count` | 木のノード数と辺の数 |

## 規則

- 候補（辺）を持たない局面（葉）は出力しません。教師の候補にならないためです。
- 候補の順序と局面の順序は、木の `edges()` と `nodes()` の並び順に従います。同じ木なら同じ出力になります。
- 事前確率の関数（`prior_of`）が空のとき、供給元は必ず `none` です。関数があるときは、供給元に `none` と空以外の名前を使います。
- 事前確率が負または非有限のときは拒否します。値を直して書くことはしません。
- 文字列は正しい UTF-8 である必要があります。引用符・反斜線・制御文字は JSON の規則に従ってエスケープします。
- 数値は、最短で往復できる桁数で書きます。NaN と無限大は拒否します。
- 出力前に `validate_pure_tree` で木を検証します。
- 書き込み（`write_teacher_jsonl`）は、ストリームの状態を確認し、失敗したら `std::runtime_error` を送出します。

## 判断記録（既定値と退けた案）

仕様が定めていない値は、次の理由で決めています。仮の値は使っていません。

- 形式名 `kadoka.tuned_tree_teacher.v1`: Issue #47 の本文は「Kadoka Best 教師候補形式」と書いていますが、その正式仕様は `doc/` に見つかりませんでした（確認した文書: `doc/ai_catalog/ISSUES_73-6.md` の #47 の項）。そのため本文書で v1 として定めます。正式仕様が出たら版を上げます。
- 事前確率の既定の供給元は `none` で、事前確率は `null` です。退けた案は事前確率を 0 とする方法です。0 は「事前確率が 0 の手」と区別できず、学習データを誤らせるため採用しません。
- 事前確率の欄を `PureTreeEdge` に追加する案は、Pure Tree の永続形式を変えるため採用しません。事前確率は呼び出し側の関数で与えます。
- 候補の無い局面は出力しません。退けた案は空の `candidates` で出力する方法です。学習の候補にならない行が増えるため採用しません。
- 1候補を1行にする案は、局面単位の正規化と照合が難しくなるため採用しません。
- 出所別統計は5出所すべてを常に出力します。退けた案は訪問が0でない出所だけを出す方法です。欄の有無で意味が変わるため、固定の形を優先しました。
- `result` は局面ノード自身の統計とします。退けた案は、根からの経路の結果を集める方法です。Issue #47 の「result」の定義は本文に無いため、木の既存の統計をそのまま使います。
- `algorithm` と `version` は呼び出し側が必ず与えます。既定値は作りません。空は拒否します。
- 出所別統計の型（`SourceStats`・`SourceStatsTable`）は、既存の Pure Tree のものを使います。#46 の作業では新しい I/F を作らず、既存の型を参照します。`origin/claude/ai-issue-46-cont2-1798200000` は存在しなかったため、`origin/claude/ai-issue-46-cont-1798200000` を参照しました。その枝の設計書の追記は本作業の基点（`origin/claude/ai-issue-45-cont2-1798200000`）には入っていません。

## 検査

`kadoka_tuned_tree_teacher_export_test` で次を確かめます。

- 候補を持つ局面だけが出力され、形式名・局面・深さ・候補・来歴の値が期待どおりであること（スキーマ検査）。
- 各行のキーが規定の集合と一致し、候補の出所別統計が5件あること。
- 深さが根からの辺の数になること。
- 事前確率関数があるとき、値が入り、不明の辺は `null` になり、供給元の名前が来歴に残ること。
- 来歴が空、供給元と関数の組み合わせが矛盾、事前確率が負または NaN のときに拒否されること。
- 引用符・改行・タブを含む局面が、解析で元の文字列に戻ること。不正な UTF-8 が拒否されること。
- 空木と候補の無い木が空の出力になること。
- 候補の訪問・平均評価値が辺の値と一致すること。
- `write_teacher_jsonl` の出力が `export_teacher_jsonl` と一致し、書き込み失敗で例外になること。

## 未実装の範囲（依存先）

- 探索ログの生成（探索を実行して木を作る処理）: 本 exporter は既存の `PureTree` を入力とします。Tuned Tree の探索を実行して木を作る処理は、本 Issue の範囲外です。依存先: 探索実行の接続（`TreeSearchStrategy` を使う探索ループ、Issue #47 の後続）。
- 事前確率の供給: 事前確率を学習で作る部分は対象外です。依存先: Policy/Value 学習（[TREE_SEARCH_STRATEGY_V1.md](TREE_SEARCH_STRATEGY_V1.md) の未実装の範囲を参照）。
- 木全体の内容ダイジェスト（SHA-256）: 来歴に入れる予定でしたが、v1 では入れていません。`kadoka_shogi_best_manifest` の SHA-256 は無名名前空間の中にあり、公開されていません。依存先: その関数を公開する作業（Issue 番号は未定義）。
- 学習の実行: 学習は、学習の実行基盤（runner: `tools/heavy_job/run_heavy_slot.sh`）が main に入るまで行いません。runner は本作業の時点では main に未着です。
- 改善判定（#428）: 同一条件の未学習評価で固有目的が改善したかの測定は行いません。採用条件の閾値は実測後に定めるため、本文書では値を置きません。依存先: 学習の評価と runner。
- Kadoka Best の正式な教師候補仕様: 上の判断記録のとおり、本文書の形式は v1 の暫定定義です。依存先: 正式仕様の確定。

## 仕様不足（#47）

Issue #47 の本文から次が読み取れないため、本文書では判断記録のとおりに定めました。推測で数値は入れていません。

- 完了条件（exporter・provenance・schema tests）の受入基準が本文に無いこと。本文書の「範囲」「出力形式」「検査」の節を、受入基準の代わりとします。
- `result` の定義が本文に無いこと。本文書は局面ノード自身の統計とします（「判断記録」を参照）。
- Kadoka Best の教師候補形式の正式仕様が `doc/` に無いこと。本文書の形式は v1 の暫定定義です。
- 木全体の内容ダイジェスト（SHA-256）を来歴に入れるための公開関数の作業は、Issue 番号が未定のため、番号が割り当てられた時点で本文書に記入します。
- 関連 Issue の #12（Pure Tree の永続形式）と #4（Kadoka Best の構成 manifest v1）は、どちらも closed であることを確認しました。
