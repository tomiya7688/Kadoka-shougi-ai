# TreeTrainingBase v1 辺統計の加算

- 目的: Pure Tree の辺統計を、対局ごとに出所別へ加算し、同じ対局の二重加算を防ぐ学習基盤の範囲と API を定義します。
- 状態: v1 提案（Issue #197 の実装範囲）
- 承認: 主担当 / 承認日: 2026-12-23
- 最終確認日: 2026-12-28

## 要約

`TreeTrainingBase` は、既存の Pure Tree v1 形式の木を入力にして、1局分の訪問列を辺の統計へ加算します。加算先は出所（`TreeSource`）ごとの統計と、全出所を合わせた統計です。`game_id` と `dataset_id` の組が適用済みなら何も変えません。不正な入力は状態を変えずに拒否します。適用済みの索引と木は、テキストのチェックポイントに書き出し、復元後も二重加算を防ぎます。

## 対象範囲

本版で実装するのは次の部分だけです。

- 空木または既存の Pure Tree を学習対象として受け取ります。
- 1局分の訪問列（既存辺の ID、着手側から見た結果、評価値）を辺に加算します。
- 同じ `game_id` と `dataset_id` の組は二重に加算しません。
- 加算後の木は `validate_pure_tree` で検証し、失敗時は木と索引を変えません。
- 索引と木をチェックポイントへ保存・復元します（永続化と再開の入口）。

本版では実装しません。未完了の項目は「未完了」節に、依存先と理由を書きます。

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
- `write_checkpoint(ostream)`・`TreeTrainingBase::read_checkpoint(istream)`: 索引と木をテキストへ書き、復元します。
- `make_child_stats(edge, weights, prior)`: 出所の重み付き view を `tree_strategy::ChildStats` に変換し、UCT・PUCT（`tools/tree_strategy`）へ渡します。重み付き訪問数は四捨五入して整数の訪問回数にし、平均評価値を保ちます。
- `update_source_weights(current, gains, config)`: リーグ対局から得た出所ごとの利得で重みを1回分更新します。更新は `exp(learning_rate × 利得)` を掛け、下限と上限に収めます。利得がない出所は変えません。`WeightUpdateConfig` の学習率と範囲は既定値を持たず、呼び出し側（自動調整）が決めます。
- `run_weight_tuning(initial, rounds, config)`: リーグ対局の回ごとの利得を順に `update_source_weights` へ与え、初期値を含む重みの履歴（長さは回数 + 1）を返します。リーグを繰り返すほど重みが利得の符号に沿って動き、下限と上限に収まります。学習率と範囲は呼び出し側が決め、本関数は既定値を持ちません。
- `make_weight_tuning_space(WeightTuningRanges)`: 学習率・下限・上限の範囲から `tools/auto_tuning` の探索空間を作ります。名前は `learning_rate`・`min_weight`・`max_weight` に揃えます。範囲と分割数は呼び出し側が与え、本関数は既定値を持ちません。範囲が不正なら `std::invalid_argument` を送出します。
- `to_weight_update_config(CandidateConfig)`: `RandomSearchStrategy`・`GridSearchStrategy` が生成した候補を `WeightUpdateConfig` に変換します。名前の欠落・重複・未知の名前、範囲外の値は `std::invalid_argument` で拒否します。
- `save_checkpoint(path, base)`・`load_checkpoint(path)`: 一時ファイルへ書いてから置き換えて保存し、ファイルから復元します。

チェックポイントの形式は次のとおりです。

```text
kadoka-tree-training-checkpoint 1
applied <件数>
<game_id の長さ> <dataset_id の長さ>
<game_id><dataset_id>
（件数分の繰り返し。識別子は長さで区切るため改行や空白を含めてもよい）
tree
<Pure Tree v1 の本文>
```

索引は game_id と dataset_id の順（索引キー順）で書くため、同じ状態からは同じ出力になります。

詳細なコメントはソースの宣言直前にあります（`tools/tree_training/include/kadoka/tree_training/tree_training_base.hpp`）。

## 検証

`tests/tree_training_base_test.cpp`（CTest 名 `kadoka_tree_training_base_test`）で次を確認します。

- 空木の初期状態。
- 出所別統計と平均評価値の増分更新。
- 出所の重みによる view（重み 0 で除外、負・非有限は拒否）と生統計の不変。
- 学習基盤の辺から作った同じ子統計を UCT と PUCT へ同条件で渡し、未訪問の子（事前確率 0.75）が両方で選ばれること、子がない場合に選択なしを返すこと。
- リーグ利得の繰り返し更新（履歴の長さ、利得の符号に沿う増減、上限への張り付き、利得がない回の不変、決定性、不正な利得の拒否）。
- 探索空間の作成と候補からの変換（格子候補の件数・再現性、範囲の分割数 0 の拒否、名前の欠落・重複・未知、上限が下限より小さい候補の拒否）と、変換した候補での重み更新。
- 同じ `game_id` と `dataset_id` の組の二重加算の拒否。同じ `game_id` で `dataset_id` が違う場合の加算。
- 空の訪問列、辺の重複、未知の辺、範囲外または非有限の評価値、不正な出所、空の識別子の拒否と、状態の不変。
- 適用後の木の Pure Tree 形式での往復と、同じ入力列からの同一出力。
- 不正な木の拒否。
- チェックポイントの往復（索引・木・復元後の二重加算の拒否・再書き出しの一致）。識別子に改行と空白を含む場合。
- 不正なチェックポイント（ヘッダ、件数、長さ、組の重複、tree 節の欠落）の拒否。
- ファイルへの保存と復元の往復、存在しないファイルの拒否。

## 未確定事項

- 結果の視点（着手側か、手番の側か、先手か後手か）は本版では着手側に統一しました。Issue 本文は視点を定めていません。
- 索引（適用済みの組）はチェックポイントへ書き出します（本版で決定）。再開時は読み込んだ索引で二重加算を防ぎます。
- 子統計の訪問回数は重み付き訪問数の四捨五入とします（本版で決定。探索戦略の訪問回数が整数のため）。
- 出所の重みの既定値は全出所 1.0 とします（本版で決定）。自動調整の入口は、リーグ対局の結果から重みを更新する関数として後続で接続します（数値を固定の推測値で決めません）。
- 出所は `TreeSource` の 5 種（self・league・external・human・imported_model）です。Recipe 側の source_weights との対応は #14 の決定に従います。

## 未完了

次の項目は本版では実装せず、依存先を明記します。

- 節の作成と合法手展開、千日手の判定: #217（履歴付き局面）に依存します。履歴付き局面の受け渡しが完了するまで、局面から節を作る処理は未実装です。
- 自己対局の実行と Dataset Registry への search log 出力: 対局生成の入口（#428 の学習ループ）に依存します。
- 自動調整（`tools/auto_tuning`）への接続: 重み更新関数（`update_source_weights`）、回ごとの繰り返し（`run_weight_tuning`）、探索空間の作成と候補から調整値への変換（`make_weight_tuning_space`・`to_weight_update_config`）は本版にあります。候補ごとの目的関数（リーグ対局の結果）を求めて評価ゲートで選ぶ接続は未実装です。依存先は #428（リーグ・自己対局の学習ループ）と、本 Issue の評価セット（Champion/Candidate evaluator）です。
- Candidate の生成と評価ゲート、願いの大樹の package、Model Hub 登録: 上記の接続と評価セットに依存します。
