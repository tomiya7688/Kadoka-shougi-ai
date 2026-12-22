# TreeTrainingBase v1 辺統計の加算

- 目的: Pure Tree の辺統計を、対局ごとに出所別へ加算し、同じ対局の二重加算を防ぐ学習基盤の範囲と API を定義します。
- 状態: v1 提案（Issue #197 の実装範囲。未承認の項目は「未確定事項」に書きます）
- 最終確認日: 2026-12-22

## 要約

`TreeTrainingBase` は、既存の Pure Tree v1 形式の木を入力にして、1局分の訪問列を辺の統計へ加算します。加算先は出所（`TreeSource`）ごとの統計と、全出所を合わせた統計です。`game_id` と `dataset_id` の組が適用済みなら何も変えません。不正な入力は状態を変えずに拒否します。

## 対象範囲

本版で実装するのは次の部分だけです。

- 空木または既存の Pure Tree を学習対象として受け取ります。
- 1局分の訪問列（既存辺の ID、着手側から見た結果、評価値）を辺に加算します。
- 同じ `game_id` と `dataset_id` の組は二重に加算しません。
- 加算後の木は `validate_pure_tree` で検証し、失敗時は木と索引を変えません。

本版では実装しません（後続の課題）。

- 新しい節や辺の作成、局面の合法手展開、千日手の判定（#217 に依存）。
- 索引と木の永続化、checkpoint と resume。
- 自己対局の実行、探索ログの Dataset Registry への出力。
- 探索戦略（UCT・PUCT）との接続、Candidate の生成、評価ゲート、願いの大樹の配布物。

## 加算の規則

- 結果は着手側（辺の親ノードで手番の側）から見た勝ち・負け・引き分けとします。
- 辺の `visits` は 1 増えます。`wins`・`losses`・`draws` は結果に応じて 1 増えます。
- `mean_value` は増分で更新します。平均は `(旧平均 × 旧訪問数 + 評価値) ÷ 新訪問数` です。
- 出所別統計は `source` に対応する要素だけを更新します。`value_sum` に評価値を足します。
- 節の統計は変更しません。
- 評価値は有限で、-1 以上 1 以下とします。

## 出所の重みによる view

生統計は変えず、`SourceWeights`（出所ごとの 0 以上の有限値、既定は全出所 1.0）を掛けて `make_edge_view` で読み取り専用の `EdgeView`（重み付き訪問数・評価値の合計・平均）を作ります。重みは数値の自動調整の入口です。

## API

- `TreeTrainingBase(tree::PureTree)`: 木を検証して受け取ります。
- `apply(GameRecord)`: 対局を加算します。戻り値は `applied` か `duplicate` です。
- `contains(game_id, dataset_id)`: 適用済みかを返します。
- `tree()`・`applied_count()`: 現在の木と適用済みの対局数を返します。

詳細なコメントはソースの宣言直前にあります（`tools/tree_training/include/kadoka/tree_training/tree_training_base.hpp`）。

## 検証

`tests/tree_training_base_test.cpp`（CTest 名 `kadoka_tree_training_base_test`）で次を確認します。

- 空木の初期状態。
- 出所別統計と平均評価値の増分更新。
- 出所の重みによる view（重み 0 で除外、負・非有限は拒否）と生統計の不変。
- 同じ `game_id` と `dataset_id` の組の二重加算の拒否。同じ `game_id` で `dataset_id` が違う場合の加算。
- 空の訪問列、辺の重複、未知の辺、範囲外または非有限の評価値、不正な出所、空の識別子の拒否と、状態の不変。
- 適用後の木の Pure Tree 形式での往復と、同じ入力列からの同一出力。
- 不正な木の拒否。

## 未確定事項

- 結果の視点（着手側か、手番の側か、先手か後手か）は本版では着手側に統一しました。Issue 本文は視点を定めていません。
- 索引（適用済みの組）は永続化していません。再起動後に二重加算を防ぐ方法は未定です。
- 出所は `TreeSource` の 5 種（self・league・external・human・imported_model）です。Recipe 側の source_weights との対応は #14 の決定に従います。
