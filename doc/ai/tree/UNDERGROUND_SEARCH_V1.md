# 地底探索機 v0

- 目的: 時間予算まで層ごとに幅優先で局面を掘り、既に掘った局面を再利用する探索（Issue #416）の v0 仕様を定めます。
- 状態: v0 実装中（C++ の探索核まで。Rust 移植・GUI・Registry 登録は未実装）
- 最終確認日: 2026-12-26
- 関連文書: [αβ探索 v1](ALPHA_BETA_SEARCH_V1.md)、[Pure Tree v1 永続形式](PURE_TREE_V1.md)

## 要約

地底探索機は、評価器をほとんど使わず、探索量と既知の局面の再利用で強さを出す探索です。根の合法手の下を深さ（層）ごとに広く展開し、同じ局面は一度だけ展開します。結果は、完了した層の根視点の評価から選びます。

実装は `tools/pure_underground_search` にあり、`UndergroundSearchEngine` が Engine として使えます。探索の途中で止まっても、最後に完了した層の結果を返します。静的評価値の cache（L2）は探索をまたいで保持し、snapshot として保存・復元できます。

## 対象読者と使い方

探索の挙動を確かめたい開発者向けの仕様です。`UndergroundSearchEngine` に `UndergroundConfig` を渡し、`search` を呼びます。結果の内訳は `run_underground_search` の `UndergroundOutcome` で確かめられます。

## 境界

| 境界 | 役割 | v0 の実装 |
| --- | --- | --- |
| `Engine` | 外部から探索を呼ぶ口 | `UndergroundSearchEngine` |
| 探索本体 | 層ごとの幅優先展開と結果の集約 | `run_underground_search` |
| TT（L1） | 探索 1 回の間の局面の統合 | `TranspositionTable` |
| cache（L2） | 探索をまたいだ静的評価値の再利用 | `SearchCache` |
| snapshot | L2 の保存と復元 | `save_snapshot` / `load_snapshot` / `SearchCache::serialize` / `SearchCache::deserialize` |
| 合法手・終局 | ルールの正本 | `generate_legal_moves` と `adjudicate_terminal_position` |

- 探索は局面を変えません。子局面は `Position::after_move` の結果を使います。
- 静的評価は `MaterialEvaluator` を使い、cache の命中は評価の省略だけに使います。結果は変えません。

## 探索の仕様

1. 根の子局面を TT へ登録し、静的評価値を付けます。
2. 層 d の局面を根手ごとに round-robin で並べ、1 局面ずつ展開します。
3. 展開の前に、中断・時間上限・展開数上限・メモリ上限を確かめます。超えたら最後に完了した層の結果を返します。
4. 層が全て展開できたら、根手ごとの完了層を更新し、その時点の結果を保存します。
5. 根視点の値の平均が最大の根手を選びます。証明済みの勝ちは最大の値（2.0、固定重み）として扱います。同点は完了層が深い方、次に添字が小さい方です。

## 設定と仮の値

| 項目 | 既定値 | 根拠 |
| --- | --- | --- |
| `max_depth` | 4 | 仮の値（#416） |
| `memory_budget_bytes` | 64 MiB | 仮の値（#416） |
| `cache_budget_bytes` | 16 MiB | 仮の値（#416） |
| `score_scale_cp` | 1000 | 仮の値（#416） |

数値は実測後に定義します（#416 の採用条件）。上の値は設定化のための初期値です。

## snapshot の形式

- 1 行目は形式名 `kadoka-underground-cache-v1`、2 行目は `ruleset=<kRulesetVersion>` です。
- 以降は 1 行 1 記録で、`鍵(16 進 16 桁) 評価値 命中数 最終世代 SFEN` の順に書きます。鍵の昇順に並べるため、同じ cache なら同じ文字列になります。
- 読込時は、版が違う snapshot、鍵が局面と合わない行、同じ鍵の重複を拒否します（`std::invalid_argument`）。
- 保存は一時ファイル `<path>.tmp` へ書いてから名前を変えます。途中で壊れた file を残さないためです。一時ファイルの掃除はしません。

## 完了条件の状態

| 項目 | 状態 | 依存・補足 |
| --- | --- | --- |
| 層幅優先の探索と TT（L1） | 実装済み（C++） | Rust 移植は未実装（依存: 本 Issue の Rust 基盤） |
| L2 cache と snapshot | 実装済み（C++） | 保存・復元・版の拒否を試験 |
| L3（圧縮した長期 cache） | 未実装（依存: なし） | 残件として別作業 |
| メモリ上限・完了層・中断・時間上限 | 実装済み（C++） | 時間予算の段階実行（5ms〜30s）は未実装（依存: なし） |
| 決定性（node 上限のみ） | 実装済み（C++） | 並列化時の決定性は未実装（依存: 並列化の研究） |
| 千日手・履歴に依存する規則 | 未実装（依存: #217） | BFS の経路上では判定しない |
| Pure/Reference 登録 | 未実装（依存: #317） | Registry 登録を含む |
| GUI | 未実装（依存: #323） | ダッシュボード |

## テスト

`tests/pure_underground_search_test.cpp` で次を確かめます。

- 決定性、node 上限、完了層、メモリ上限、中断。
- cache の有無で同じ結果になること、鍵の衝突の区別、cache の追い出し。
- Engine の契約（名前、履歴つき探索、中断、不正な履歴と設定の拒否）。
- snapshot の往復、版の不一致の拒否、鍵の破損の拒否、ファイルの保存と読込。

## 対象外（後の段階）

- Rust 版の SearchEngine（依存: 本 Issue の Rust 基盤）。
- 並列探索（layer barrier と MaxDepthSkew の設定）。
- L3 cache と、Pure/Reference・GUI への登録（依存: #317・#323）。
- 学習や評価器の強化。地底探索機は評価器を育てません。

## 未解決事項

- 既定値（深さ・メモリ・cache の上限）は実測後に定義します（#416）。
- 千日手の判定の方式は未決定です（依存: #217）。
