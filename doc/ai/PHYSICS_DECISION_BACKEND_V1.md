# 物理意思決定バックエンド v1

- 目的: 合法手を物理世界の穴へ写し、物理simulationの結果から着手を選ぶ公式AI群が共有する、軽量な2D物理の土台と公開契約を定めます。
- 状態: 一部実装済み（参照実装の純粋部分のみ。外部の物理ライブラリと Core・物理AI Family への接続は未実装）
- 最終確認日: 2026-12-24
- 親ページ: 設計書の目次（[doc/README.md](../README.md)）
- 関連: Issue #383（親 #205、関連 #324 #317 #323 #382）、[AI Runtime バックエンド境界](../ai-runtime-backend.md)、[Issue カタログ](../ai_catalog/ISSUES_428-357.md)

## 要約

物理simulationは将棋 Core へ入れず、Runtime の外で実行します。公開契約は `PhysicsDecisionBackend` の `reset` と `run` の2関数だけです。参照実装は外部ライブラリを使わない2D点質量の世界で、固定時間刻み・seed 固定・ステップ上限を満たし、同じ入力から同じ結果とハッシュを返します。

```
Position
 -> Legal Moves
 -> PhysicsWorldEncoder（未実装: 依存 Core 接続）
 -> PhysicsWorldSpec
 -> PhysicsDecisionBackend::reset / run
 -> PhysicsObservation
 -> MoveDecoder（未実装: 依存 Core 接続）
 -> selected legal move
```

今回の対象は、ソースの `PhysicsWorldSpec` から `PhysicsObservation` までの純粋部分です。Core や AI パッケージは参照しません。

## 背景と範囲

- 解決する問題: 物理AIごとに物理処理を作ると、再現性・計測・予算管理がAIごとに食い違います。共通の土台で同じ規則を強制します。
- 対象: 世界の定義、上限、結果の型、物理の状態・ステップ・捕獲、状態ハッシュによる再現性の検査、reset による容量の再利用。
- 対象外: 外部の物理ライブラリ（Box2D・Chipmunk2D・Jolt）、盤面から世界への写像、着手の復号、League GUI への表示、物理AI Family の実行。

## 要件

- 同じ `PhysicsWorldSpec`・`seed`・`PhysicsBudget` からは、同じ `PhysicsObservation`（ハッシュを含む）を返すこと。
- 時間刻みは固定すること。可変刻みは使わないこと。
- ステップ数は `max_steps` を超えないこと。全物体が捕獲された時点で止めてよいこと。
- `reset` の後に `run` を呼ぶたびに、reset 直後の状態から始まること。
- 物理エンジンの型を公開契約へ出さないこと。
- 不正な入力は例外で拒否し、黙って補正しないこと。

## 設計

### 公開契約

- `PhysicsDecisionBackend`（抽象）: `reset(spec, seed)` で世界の定義と seed を登録し、`run(budget)` で結果を返します。
- `PointMassBackend`（参照実装）: `PointMassWorld` を使い、容量を `run` の間で再利用します。
- `PhysicsWorldSpec`: 幅・高さ・穴（`PhysicsTarget`）・物体数・物理量を持ちます。穴の並び順は結果の配列の並び順と一致します。
- `PhysicsBudget`: `max_steps`・`fixed_dt`・`max_bodies`・`seed` を持ちます。`seed` は `reset` に渡した値と一致が必要です。
- `PhysicsObservation`: 穴ごとの `move_mass`・`arrival_time`・`collision_impulse`・`occupancy`、および `steps`・`elapsed_time`・`state_hash` を持ちます。

### 1ステップの処理

1. 各物体を最も近い穴へ一定の大きさで引き、減衰させてから位置を更新します。
2. 重なった物体同士に反発インパルスを与え、位置を離します（添字の小さい組から順に処理します）。
3. 壁で反射させ、世界の内側へ戻します。
4. ステップ数と経過時間を進めます。
5. 最も近い穴の捕獲半径内に入った物体を捕獲し、穴ごとに集計します。

乱数は splitmix64 を自前で実装し、標準ライブラリの分布を使いません。初期位置と初期速度だけが乱数から決まります。

### 既定値

Issue #383 は数値の確定を求めていません。既存の類似実装が無いため、Issue の benchmark 範囲の桁を選びました。確定には測定が必要です。

| 項目                   | 既定値    | 根拠                                | 確定に必要な測定                   |
| -------------------- | ------ | --------------------------------- | -------------------------- |
| `max_steps`          | 120    | #383 の benchmark 範囲 30/60/120/300 | 未実施（microbenchmark）        |
| `fixed_dt`           | 1/60 秒 | #383 の固定時間刻み、60Hz                 | 未実施（シーン別の安定性）              |
| `max_bodies`         | 512    | #383 の benchmark 上限               | 未実施（メモリと時間）                |
| 穴の数の上限 `kMaxTargets` | 64     | #383 の legal targets 上限           | 未実施                        |
| `body_radius`        | 0.01   | 正規化座標（幅1）の桁、#383                  | 未実施（Box2D/Chipmunk2D との比較） |
| `pull_acceleration`  | 1.0    | 正規化座標の桁、#383                      | 未実施（#324 の実測）              |
| `drag`（毎秒）           | 1.0    | 正規化座標の桁、#383                      | 未実施                        |
| `restitution`        | 0.5    | 反発係数の一般的な桁、#383                   | 未実施                        |

## 検証

- `tests/kadoka_physics_decision_test.cpp`（CTest の `kadoka_physics_decision_test`）で次を検査します。
  - 不正な世界の定義（幅0、穴0件、move_id 重複、穴が世界の外、反発係数の範囲外、物体0）を拒否すること。
  - 不正な上限（max_steps 0、fixed_dt 0、max_bodies 超過）と、reset 前の run、seed の不一致を拒否すること。
  - 同じ入力の再実行が一致し、seed を変えると状態ハッシュが変わること。
  - reset し直した後の run が最初の run と一致すること。
  - 全物体の捕獲で早期に止まり、捕獲数・質量・到達時刻が保存則と整合すること。
  - max_steps で止まり、経過時間が時間刻みの積と一致すること。
  - 反発係数1・減衰0・引力0のとき、衝突と壁反射で運動エネルギーが保存され、物体が世界の外へ出ないこと。

## 依存の記録

- 参照実装（`kadoka_shogi_physics_decision`）は外部の物理ライブラリに依存しません。version・license の記録対象はありません。
- Box2D・Chipmunk2D・Jolt は未採用です。採用時は version（commit や tag）と license をここへ記録し、CMake の依存先も同じ変更で固定します。

## 計測（benchmark）

- `kadoka_physics_decision_bench`（CMake の実行ファイル。CTest の合否には使わない）が、Issue #383 の範囲（穴 8/16/32/64、物体 32/128/512、上限ステップ 30/60/120/300）で、同じ `PointMassBackend` を reset しながら reset と run の時間（最小値）、再利用後の reset と run の動的確保の回数、状態ハッシュ（replay hash）を出力します。確保回数は計測用の global operator new の加算で数えます。
- 再利用後の確保は、穴の数 t に対して約 2t + 6 回（8/16/32/64 穴で 22/38/70/134 回）で、物体数と上限ステップには依りません（結果の配列の確保）。ピークメモリは計測方法を決めていないため未計測です。
- 計測の結果、既定の物理量では多くの組で全物体が 50 ステップ前後で捕獲され、上限ステップを大きくしても実行ステップは増えません。上限ステップの桁は、#324 の実測で決め直す必要があります。
- 出力の時間は実行環境に依存します。確定値は別途の計測で記録します。

## 未実装（依存つき・仕様不足）

- Box2D の proof-of-concept（依存: 依存先の選定。採用の判断と version・license の記録が必要）
- Chipmunk2D のmicrobenchmark と、Box2D との同一条件比較（依存: 上記の依存先の選定）
- Box2D・Chipmunk2D との比較を含む reset・reuse の確定値（依存: 上記の依存先の選定。参照実装の計測は上の `kadoka_physics_decision_bench` で行える）
- PhysicsWorldEncoder（盤面から穴と物体への写像。依存: Core の合法手と局面の接続）
- MoveDecoder と、選ばれた合法手への変換（依存: Core の接続）
- #324 アリの巣 adapter（依存: #324 と上の PhysicsWorldEncoder）
- 玉転がし AI prototype（依存: PhysicsWorldEncoder と物理AI Family の実行）
- physics trace の League GUI 表示（依存: League GUI の trace 表示口）
- 物理AI Family の評価指標（simulation sensitivity・seed sensitivity・physics contribution）（依存: 物理AI Family の実行）
- Jolt Physics（3D の optional backend。依存: 3D の研究 preset の必要性の判断）
