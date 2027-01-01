# TreeTrainingBaseModel 更新器 v1

- 目的: 探索結果の対局を Pure Tree に出所別に加算する更新器の仕様を定めます。
- 状態: v1 仕様（更新器は実装済み。自己対局の生成・学習ループ・候補パッケージは未実装）
- 最終確認日: 2026-12-24
- 関連 Issue: #197（願いの大樹）

## 要約

TreeTrainingBaseModel は、対局の結果を木へ蓄積するデータ生成器です。この版では、対局の手順（根からの辺の列と各手の結果）を木へ加算する更新器だけを定めます。加算は全体統計と出所別統計（[Pure Tree v1](PURE_TREE_V1.md) の `source_stats`）へ行います。同じ `game_id` と `dataset_id` の組は一度しか加算しません。入力が不正な場合は木を変えずに例外を送出します。

## 対象読者と使い方

C++ 開発者向けです。`apply_training_games` に、加算前の木・加算履歴・対局の一覧を渡します。戻り値の木と履歴を次回の入力に使います。加算前の木は変更されません。

```text
TrainingApplyResult result = apply_training_games(tree, ledger, games);
tree = result.tree;       // 採用する場合のみ
ledger = result.ledger;
```

## 対局の形式

- `TrainingGame` は `game_id`・`dataset_id`・出所（`TreeSource`）・手順（`steps`）を持ちます。
- 手順は根から順に並べ、各手は辺の識別子・結果（`win`・`loss`・`draw`）・評価値を持ちます。
- 手順の1番目の辺は根が親でなければなりません。2番目以降の辺は、直前の辺の子が親でなければなりません。
- 結果と評価値は、その手を選んだ側の視点で与えます。評価値は有限かつ -1 以上 1 以下です。
- 手順が空の対局は拒否します。

## 加算の規則

1. 手順の各辺と、その辺の子ノードに1回ずつ加算します。根ノードは加算しません。
2. 全体統計では訪問回数を1増やし、結果に応じて勝数・敗数・引分数のいずれかを1増やします。
3. 全体の平均評価値は、加算前の訪問回数で重み付けして更新します。結果は -1 以上 1 以下に収めます。
4. 出所別統計では訪問回数・勝数・敗数・評価値の合計を更新します。引分けは出所別統計に持たないため、出所別の勝数・敗数は増えません。
5. 加算済みの `(game_id, dataset_id)` の組は飛ばし、`skipped_duplicates` を増やします。同じ呼び出しの中の重複も同じ扱いです。
6. 加算後の木は `validate_pure_tree` で検証します。

## エラー

次の場合は `std::invalid_argument` を送出し、入力は変更しません。

- `game_id`・`dataset_id` が空、または手順が空
- 範囲外の出所
- 根のない木へ対局を加算しようとした場合（対局がない場合は空木をそのまま返します）
- 未知の辺、または直前の手と連続しない辺
- 範囲外または非有限の評価値

## 既定の決定と根拠

- 木の加算は「入力を複製して作り直す」方式にしました。途中で失敗しても呼び出し側の木が一部だけ変わることを防ぐためです。保存の原子性は [Pure Tree v1](PURE_TREE_V1.md) の範囲外です。
- 重複判定の鍵は `(game_id, dataset_id)` の組にしました。#197 の「二重加算の防止」と既存の Dataset Registry の provenance に合わせるためです。
- 引分けは出所別統計に持たせません。[Pure Tree v1](PURE_TREE_V1.md) の出所別統計の形式を変えないためです。

## 実装

- ヘッダー: `tools/tree_training/include/kadoka/tree/tree_training.hpp`
- 実装: `tools/tree_training/src/tree_training.cpp`
- 検査: `tests/tree_training_test.cpp`（CMake の `tree_training_test`）

## 未実装（依存先）

- 空の TreeTrainingBaseModel からの自己対局学習（依存: 対局を生成する探索・Runtime 側の接続、#217 の履歴つき局面）
- 探索ログから Dataset Registry への登録（依存: #428 の学習契機と Dataset Registry の書込み口）
- Candidate パッケージ生成、`metadata.json`・`tuning_state.json` 等の願いの大樹の配布物（依存: #14 の Training Recipe の確定、#428）
- 出所の種類の確定（#197 は `imported_model` を含み、#14 の source_weights は含まないため、正本を決める必要があります）

## 関連

- 出所別統計の重み付き view: [TREE_SOURCE_STATS_V1.md](TREE_SOURCE_STATS_V1.md)
- 複合パッケージの全体像と未決事項: [願いの大樹 v1](NEGAI_NO_TAIJU_V1.md)

## 範囲外

- 探索（UCT・PUCT）、Policy・Value の補正、自動チューニング、Champion 昇格の判定は、この更新器の範囲外です。
