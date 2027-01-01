# 出所別統計の重み付き view v1

- 目的: 木の出所別統計を、出所の重みで合算した見え方を作る純粋関数の仕様を定めます。
- 状態: v1 仕様（関数は実装済み。重みの正本と、探索への接続は未実装）
- 最終確認日: 2026-12-24
- 関連 Issue: #197（願いの大樹）

## 要約

木の辺ごとの出所別統計（[Pure Tree v1](PURE_TREE_V1.md) の `source_stats`）を、呼び出し側が渡す出所の重みで合算した「見え方」を作ります。木そのものは変更しません。同じ木に対して重みの表を変えれば、Recipe や探索設定ごとに別の平均を得られます。

## 対象読者と使い方

C++ 開発者向けです。`build_weighted_edge_view` に木と重みの表を渡します。戻り値は辺の並びと同じ順序の一覧です。

```text
SourceWeights weights{};
weights[static_cast<std::size_t>(TreeSource::self)] = 1.0;
weights[static_cast<std::size_t>(TreeSource::league)] = 0.5;
std::vector<WeightedEdgeStats> view = build_weighted_edge_view(tree, weights);
```

## 重みの表

- 添字は `static_cast<std::size_t>(TreeSource)` で得ます。出所の数は `kTreeSourceCount`（現在5）です。
- 各重みは有限かつ0以上でなければなりません。
- 全出所の合計は正でなければなりません。全て0の表は拒否します。

## 合算の規則

1. 辺ごとに、出所の順に訪問回数・勝数・敗数・評価値の合計へ重みを掛けて足します。
2. 重み付きの平均評価値は、重み付き評価値の合計を重み付き訪問回数で割った値です。
3. 重み付き訪問回数が0の辺の平均評価値は0とします。
4. 引分けは出所別統計に持たないため、この view にも含めません。

## エラー

次の場合は `std::invalid_argument` を送出し、結果を返しません。

- 重みが負、または非有限
- 重みの合計が0以下
- 木が [Pure Tree v1](PURE_TREE_V1.md) の検証に通らない

## 既定の決定と根拠

- 木を変えずに、重みごとの view を別に作る方式にしました。同じ木を異なる Recipe で評価できるようにするためです（#197 の「着手時は生統計を破壊的に合算せず、source weights により view を作る」）。
- 重みの正本は決めていません。#197 は探索設定側、#14 の Training Recipe は Recipe 側に持たせる形を挙げており、どちらを正本にするかは未確定です。この関数は重みを引数で受けるだけにし、どちらにも依存しません。
- 出所の種類は `TreeSource` の5種（self・league・external・human・imported_model）に合わせます。#14 の Recipe 側の名称との対応は未確定です。

## 実装

- ヘッダー: `tools/tree_training/include/kadoka/tree/source_view.hpp`
- 実装: `tools/tree_training/src/source_view.cpp`
- 検査: `tests/tree_source_view_test.cpp`（CMake の `tree_source_view_test`）

## 未実装（依存先）

- 重みの正本（#14 の Training Recipe と #197 の SearchConfig のどちらか）の確定
- 重み付き view を UCT・PUCT の子統計へ接続すること（依存: #197 の探索戦略の接続）

## 範囲外

- 木への加算（[TreeTrainingBaseModel 更新器 v1](TREE_TRAINING_BASE_V1.md)）
- 探索の選択、Champion 昇格の判定
