# Archive-based Exploration v1

- 目的: Issue #228 の Go-Explore 派生を、対局データ生成へ応用するための純粋部分（要約キーによるアーカイブ、到達回数の集計、珍しさと探索優先度、未探索の選び方）を定義します。
- 状態: v1 仕様（純粋部分は実装済み、接続部は口のみ）
- 最終確認日: 2026-12-23

## 概要

ゲームを巻き戻して未来情報を使うのではなく、学習データ生成の側で「珍しい・難しい・未探索」の局面を要約キーでアーカイブし、そこから派生対局・再評価を広げます。本書の実装は外部依存を持たない部分だけで、対局データの読み込みと Core 局面への接続は口（インターフェース）として定義するに留めます。

公開APIは `kadoka/archive/position_archive.hpp`、リンク先は `kadoka_position_archive` です。ソースは `tools/archive_exploration/`、テストは `tests/kadoka_position_archive_test.cpp` です。

## 要約キー

`PositionSummary` は局面を4つの非負の区分値（手数、駒得、玉の危険度、持ち駒量）で表します。`make_summary_key` は `p{ply}-m{material}-k{king}-h{hand}` の固定書式の文字列にします。同じ区分からは常に同じキーになり、負の区分は `std::invalid_argument` で拒否します。

区分値そのもの（どの閾値で区切るか）は Core 局面から算出する側の責務で、本書の範囲外です。

## 到達の集計

`PositionArchive::observe` は1回の到達観測（要約、難しさ、出所）を受け取り、キーごとに次を保持します。

- `reach_count`: 到達回数（観測のたびに1増える）
- `difficulty`: 観測された難しさの最大値（0以上1以下）
- `origin`: 最初に到達させたサンプルの出所（データセットIDとサンプルID）
- `explored_count`: 探索（選択）済みの回数

観測の順序を入れ替えても、集計値と探索順位は同じになります。

## 珍しさと探索優先度

- 珍しさ: `novelty = 1 / sqrt(reach_count)`。到達回数が少ないほど大きくなります。
- 探索優先度: `priority = difficulty * novelty / (1 + explored_count)`。探索するほど割り引かれ、未探索で難しい局面ほど上位になります。

`select_frontier(limit)` は優先度の降順に最大 `limit` 件のキーを返し、同点はキーの昇順にします。`select_unexplored(limit)` は未探索のキーだけを同じ順で返します。乱数は使わず、同じ入力からは同じ順位になります。

## 接続の口（未接続）

次の2つは抽象の口だけを定義し、実装は持ちません。

| 口 | 責務 | 待っている前提 |
| --- | --- | --- |
| `PositionObservationSource` | 対局データから到達観測の一覧を読み出す | 対局データの読み込み（学習データ読み込み側） |
| `BranchRolloutPort` | アーカイブ項目の局面から派生対局・再評価を行い件数を返す | Core の合法手生成と再評価経路（Kadoka Best Active Re-evaluation） |

接続後の流れは `observe_all(source.read_observations())` で集計し、`select_frontier` で選んだキーを `rollout` へ渡す形を想定します。

## 検証

`kadoka_position_archive_test` は要約キーの書式と拒否、到達集計、珍しさと優先度の式、同点の順序と `limit`、未探索の選択、観測順序の独立性、不正入力の拒否、未登録キーの `std::out_of_range`、口の契約を確認します。

## 未対応

- rare position / disagreement / historical weakness の各アーカイブの区分値の算出（Core 局面と再評価結果に依存）
- 派生対局の実装と合法性の確認（Core 接続に依存）
- 学習の実行（重い学習は別の順次実行で扱う）
