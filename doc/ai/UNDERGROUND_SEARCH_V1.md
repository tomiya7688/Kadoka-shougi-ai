# 地底探索機 v1

- 目的: Issue #416 の地底探索機（層ごとの幅優先探索・TT による Hash 再利用・L2 cache）の現行実装と、Rust 版との関係、未実装の依存先を定めます。
- 状態: C++ 参照実装（一部）。Rust 版と L3 cache・Registry 登録・GUI は未実装です。
- 最終確認日: 2026-12-25

## 要約

地底探索機は、根の合法手の下を深さ（ply）ごとに幅優先で展開し、同じ局面は置換表（TT）で 1 回だけ展開する探索です。静的評価は手番側視点の整数 cp の 1 種類だけで、終端は Core の判定を優先します。

現行の正本は `tools/pure_underground_search/` の C++ 参照実装です。Issue #416 は探索の hot path を Rust にすることを求めていますが、Rust の crate・FFI・ビルド統合の方式はまだ決まっていません。このため Rust 版は未実装で、依存先として後述します。

## 目的と非目標

- 目的: 時間・node・メモリの予算内で、完了した層の結果から根手を選ぶこと。
- 目的: 同じ局面への別経路の到達を TT で統合し、子局面を二度展開しないこと。
- 非目標: 深い読みの枝刈り、学習する評価器、千日手の判定（履歴依存の規則は未実装）。

## 幅優先の順序規則（実装済み）

層 d の展開候補は、先頭の根手ごとに round-robin で並べます。`interleave_by_root` が順序を決めます（#416 の Layered Breadth Frontier）。

1. 各記録を、その記録の先頭の根手の待ち行列へ入れる。
2. 根手の添字の順に 1 件ずつ取り出し、全て空になるまで繰り返す。
3. 同じ根手の中では入力の順を保つ。

これにより、どの根手も同じ層の中で偏らずに展開されます。展開の前に、中断・時間・node 上限・メモリ上限を確かめ、超えたら最後に完了した層の結果を返します。

## 置換表の再利用（実装済み）

- `TranspositionTable::find_or_insert` は鍵で引き、盤面・持ち駒・手番が一致する記録があればその添字を返します。同じ鍵で別局面なら衝突として数えます（#416 の hash collision safety）。
- 別経路で同じ局面に着いた時は、新しく展開せず、根手の参照を `add_root` で増やします。
- 根手の参照の併合は `merge_root_support` が行います。重複を除き、既存の並びを保ちます。`add_root` を同じ順に呼んだ時の結果と一致します。

## 依存先（main に無いもの）

| 依存先 | 理由 | 状態 |
| --- | --- | --- |
| Rust の探索 core（crate と C ABI の境界） | Issue #416 の Rust-first 方針（hot path を Rust にする） | 未実装。crate の置き場所、所有権、取消の方式は仕様不足 |
| C++ adapter の所有権・取消の確定 | #416 の「C++境界の所有権・取消は既存adapterを確認後確定」 | 未確定。現行は `std::atomic<bool>` の中断旗 |
| L3 の圧縮した長期 cache | #416 の Persistent Search Cache の L3 | 未実装 |
| Registry 登録の Pure/Reference・GUI | #416 の Pure / Reference と GUI の項目 | 登録の参加者情報（`make_registry_participant`）のみ実装 |
| 対局・学習の実測 | runner が未着。採用条件の数値は実測後に定義する | 未実施 |

## 仕様不足（推測で決めていない点）

- Rust 版の入出力の型（局面・履歴・結果の表現）と、C++ との境界の形式。
- 千日手や履歴依存の規則を、hash key と cache key へどう含めるか（#416 の history-dependent rule）。
- メモリ上限・cache 上限の既定値。現行の値は設定化のための初期値で、実測後に定める提案です。

## 完了条件の達成状況

- [x] 層ごとの幅優先の順序規則（`interleave_by_root`、試験: `test_interleave_order`）
- [x] 置換表の再利用の純粋関数（`merge_root_support` と `add_root`、試験: `test_root_support_merge`）
- [x] 鍵の衝突の完全照合（試験: `test_hash_collision`）
- [x] L2 cache と snapshot（試験: `test_cache_snapshot`、`test_cache_snapshot_file`）
- [ ] Rust 高速探索（未実装。依存先の表を参照）
- [ ] L3 cache、Registry 登録の Pure/Reference、GUI（未実装）

## 関連

- 実装: `tools/pure_underground_search/include/kadoka/underground_search/underground_search.hpp`、`tools/pure_underground_search/src/underground_search.cpp`
- 試験: `tests/pure_underground_search_test.cpp`（ターゲット `pure_underground_search_test`）
- 関連 Issue: #416（親 #205）、#217（Core の履歴・合法手・終局判定）
