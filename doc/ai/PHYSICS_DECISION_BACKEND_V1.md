# 物理意思決定バックエンド v1

- 目的: 合法手を物理世界の穴へ写し、物理simulationの結果から着手を選ぶ公式AI群が共有する、軽量な2D物理の土台と公開契約を定めます。
- 状態: 一部実装済み（参照実装、Box2D・Chipmunk2D の backend、アリの巣 adapter、玉転がし試作、trace まで実装。Core・League GUI への接続は未接続）
- 最終確認日: 2026-12-28
- 親ページ: 設計書の目次（[doc/README.md](../README.md)）
- 関連: Issue #383（親 #205、関連 #324 #317 #323 #382）、[AI Runtime バックエンド境界](../ai-runtime-backend.md)、[Issue カタログ](../ai_catalog/ISSUES_428-357.md)

## 要約

物理simulationは将棋 Core へ入れず、Runtime の外で実行します。backend の公開契約は `PhysicsDecisionBackend` の `reset` と `run` の2関数だけです。参照実装は外部ライブラリを使わない2D点質量の世界で、固定時間刻み・seed 固定・ステップ上限を満たし、同じ入力から同じ結果とハッシュを返します。

```
Position
 -> Legal Moves
 -> MoveFeature（未接続: 合法手からの変換は Core 接続 #217）
 -> PhysicsWorldEncoder
 -> PhysicsWorldSpec
 -> PhysicsDecisionBackend::reset / run
 -> PhysicsObservation
 -> PhysicsWorldEncoder::decode
 -> move_id（未接続: 合法手への変換は Core 接続 #217）
```

対象は `MoveFeature`（`move_id` と魅力度）から `move_id` の決定までです。Core や AI パッケージは参照しません。

## 背景と範囲

- 解決する問題: 物理AIごとに物理処理を作ると、再現性・計測・予算管理がAIごとに食い違います。共通の土台で同じ規則を強制します。
- 対象: 世界の定義、上限、結果の型、物理の状態・ステップ・捕獲、状態ハッシュによる再現性の検査、reset による容量の再利用。
- 対象外: Jolt、局面と合法手から `MoveFeature` を作る処理、League GUI の画面、物理AI Family の実行。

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
- `PhysicsWorldSpec`: 幅・高さ・穴（`PhysicsTarget`）・物体数・物理量・傾斜（`gravity_x`・`gravity_y`）・固定の円形障害物（`obstacles`、上限64）・初期配置の範囲（`spawn_scale`）を持ちます。穴の並び順は結果の配列の並び順と一致します。
- `PhysicsBudget`: `max_steps`・`fixed_dt`・`max_bodies`・`seed` を持ちます。`seed` は `reset` に渡した値と一致が必要です。
- `PhysicsObservation`: 穴ごとの `move_mass`・`arrival_time`・`collision_impulse`・`occupancy`、および `steps`・`elapsed_time`・`state_hash` を持ちます。

### 1ステップの処理

1. 各物体を最も近い穴へ一定の大きさで引き、減衰させてから位置を更新します。
1. 重なった物体同士に反発インパルスを与え、位置を離します（添字の小さい組から順に処理します）。
1. 壁で反射させ、世界の内側へ戻します。
1. ステップ数と経過時間を進めます。
1. 最も近い穴の捕獲半径内に入った物体を捕獲し、穴ごとに集計します。

乱数は splitmix64 を自前で実装し、標準ライブラリの分布を使いません。初期位置と初期速度だけが乱数から決まります。

### 既定値

Issue #383 は数値の確定を求めていません。既存の類似実装が無いため、Issue の benchmark 範囲の桁を選びました。確定には測定が必要です。

| 項目                        | 既定値                 | 根拠                                  | 確定に必要な測定                   |
| ------------------------- | ------------------- | ----------------------------------- | -------------------------- |
| `max_steps`               | 120                 | #383 の benchmark 範囲 30/60/120/300   | 未実施（microbenchmark）        |
| `fixed_dt`                | 1/60 秒              | #383 の固定時間刻み、60Hz                   | 未実施（シーン別の安定性）              |
| `max_bodies`              | 512                 | #383 の benchmark 上限                 | 未実施（メモリと時間）                |
| 穴の数の上限 `kMaxTargets`      | 64                  | #383 の legal targets 上限             | 未実施                        |
| `body_radius`             | 0.01                | 正規化座標（幅1）の桁、#383                    | 未実施（Box2D/Chipmunk2D との比較） |
| `pull_acceleration`       | 1.0                 | 正規化座標の桁、#383                        | 未実施（#324 の実測）              |
| `drag`（毎秒）                | 1.0                 | 正規化座標の桁、#383                        | 未実施                        |
| `restitution`             | 0.5                 | 反発係数の一般的な桁、#383                     | 未実施                        |
| 決定規則（`choose_move_index`） | 質量最大、同点は到達が早い方、次に添字 | #383 の「最も集まった餌」「最初に入った穴」を1つの規則にまとめた | 未実施（#324 と玉転がしの実測）         |

決定規則の退けた案: (a) 最初に捕獲された穴を選ぶ案は、同時刻の捕獲が多い場合に集中の度合いを見ないため退けました。(b) softmax で確率的に選ぶ案は、温度という新しい既定値と乱数の扱いを増やすため退けました。

## 検証

- `tests/kadoka_physics_decision_test.cpp`（CTest の `kadoka_physics_decision_test`）で次を検査します。
  - 不正な世界の定義（幅0、穴0件、move_id 重複、穴が世界の外、反発係数の範囲外、物体0）を拒否すること。
  - 不正な上限（max_steps 0、fixed_dt 0、max_bodies 超過）と、reset 前の run、seed の不一致を拒否すること。
  - 同じ入力の再実行が一致し、seed を変えると状態ハッシュが変わること。
  - reset し直した後の run が最初の run と一致すること。
  - 全物体の捕獲で早期に止まり、捕獲数・質量・到達時刻が保存則と整合すること。
  - max_steps で止まり、経過時間が時間刻みの積と一致すること。
  - 反発係数1・減衰0・引力0のとき、衝突と壁反射で運動エネルギーが保存され、物体が世界の外へ出ないこと。

## 決定と測定の純粋関数

- `physics_decision_metrics.hpp` の関数は、`PhysicsObservation` と決定の添字の列だけを入力にします。乱数・時刻・物理ライブラリに依存しません。
- `choose_move_index`: 質量が0より大きい穴だけを候補にし、質量が最大の穴の添字を返します。全て0なら `kNoDecision` を返します。
- `seed_sensitivity`: 同じ局面を複数 seed で実行した決定の列について、1 から最多の件数の割合を引いた値を返します（0 で全 seed が一致）。
- `direct_agreement` と `physics_contribution`: 物理の決定と直接評価の決定の一致率と、その補数（物理が直接評価の手を変えた割合）を返します。`kNoDecision` 同士は一致とみなしません。
- 閾値（何%以上で感度ありとするか）は既定値を置かず、呼び出し側が判定します。Issue #383 の simulation sensitivity は「摂動の与え方」の定義が必要なため未実装です。

## 外部エンジンの backend

`engine_backends.hpp` の `Box2DBackend` と `ChipmunkBackend` が同じ公開契約を実装します。engine の型は公開しません。CMake の `-DKADOKA_PHYSICS_ENGINES=ON` の時だけ、`kadoka_shogi_physics_engines` と `kadoka_physics_engines_test` を作ります。

- 引力・傾斜・減衰・捕獲は共通の処理（`engine_loop.hpp`）で行い、衝突と積分だけを engine に任せます。engine ごとに力の規則まで変える案は、比較が同じ世界にならないため退けました。
- 初期配置は参照実装と同じです。engine 内部の長さは100倍にします。正規化座標のままでは接触の許容幅が物体半径より大きくなるためです。
- world は `run` のたびに作り直します。使い回す案は、接触の履歴が次の結果へ残り、再現性が崩れるため退けました。容量の再利用は参照実装だけが行います。
- 衝突インパルスは、engine の1ステップで変わった速度に質量を掛けた値です。参照実装の値と数値は一致しません。
- 状態ハッシュは同じ実行ファイル・同じ環境での再現性の検査に使います。engine や CPU をまたぐ一致は保証しません。

## 依存の記録

| 依存         | version | pin（commit）                                | license | 取得元                                          |
| ---------- | ------- | ------------------------------------------ | ------- | -------------------------------------------- |
| Box2D      | 3.1.1   | `8c661469c9507d3ad6fbd2fea3f1aa71669c2fe3` | MIT     | <https://github.com/erincatto/box2d.git>     |
| Chipmunk2D | 7.0.3   | `87340c216bf97554dc552371bbdecf283f7c540e` | MIT     | <https://github.com/slembcke/Chipmunk2D.git> |

- 参照実装は外部の物理ライブラリに依存しません。engine の取得は option が ON の時だけです。
- 取得済みのソースは `FETCHCONTENT_SOURCE_DIR_KADOKA_BOX2D` と `FETCHCONTENT_SOURCE_DIR_KADOKA_CHIPMUNK` で指定できます。
- Chipmunk2D は並列版の `cpHastySpace.c` を除いて build します。
- 版の固定は commit で行いました。tag の指定は後から指す先が変わり得るため退けました。Chipmunk2D は Issue の記載では Codeberg へ移行中ですが、7.0.3 の tag を取得できた GitHub を使います。

## adapter と試作

- `decide_move` は encode、reset、run、decode の順に実行します。穴の並びは、`move_id` 順にしてから seed で並び替え、円周上に置きます。合法手の入力順の偏りを除くためです。入力順のまま置く案は退けました。
- `MoveFeature::appeal`（0以上1以下）が、盤面特徴を受け取る唯一の口です。評価値を直接の順位にせず、穴の大きさ・障害物・傾斜へ変換し、物体の初期位置と衝突で結果が変わるようにします。
- `AntNestEncoder`（#324 向け）は、中央の巣から64匹を出し、最も多く集まった餌を選びます。フェロモン・繁殖・遺伝は #324 の範囲です。
- `BallRollingEncoder`（試作）は、玉8個を中央へ落とし、appeal が低い穴の手前に大きい障害物を置き、appeal の高い側へ盤面を傾けて、最初に玉が入った穴を選びます。
- 物体数は合法手の数に依らない固定値にします。合法手の数に比例させる案は、1手の計算量が局面で大きく変わるため退けました。
- どの穴にも入らない場合は着手なしを返します。代わりの手の選び方は呼び出し側が決めます。
- 数値（アリ64、玉8、円の半径0.4、捕獲半径の上限0.04、傾斜0.5、引力0.5、障害物0.04）は #383 の仮の値です。実対局の測定で調整します。

## physics trace

`trace_point_mass` は参照実装の状態を指定の間隔で記録し、`to_json` が `schema_version` 1 の JSON（世界・穴・障害物・各時点の位置と生存・結果）を返します。backend の公開契約へ記録の口を足す案は、engine の実装すべてに記録処理が要るため退けました。League GUI での表示は未接続です（#323）。

## 計測（benchmark）

- `kadoka_physics_decision_bench`（CMake の実行ファイル。CTest の合否には使わない）が、Issue #383 の範囲（穴 8/16/32/64、物体 32/128/512、上限ステップ 30/60/120/300）で、reset と run の時間（最小値）、再利用後の確保の回数（C++ の `operator new` のみ。engine 内部の C の確保は含まない）、replay の一致と状態ハッシュを出力します。engine が ON なら同じ世界で3つの backend を比べます。
- ピークメモリはプロセスの最大常駐メモリ（`max_rss`）で、backend 名を引数にして1つずつ実行して比べます。確保量を集計する案は、engine の C の確保を数えられないため退けました。
- 参照実装の再利用後の確保は、穴の数 t に対して約 2t + 6 回（8/16/32/64 穴で 22/38/70/134 回）で、物体数と上限ステップには依りません。
- 計測の結果、既定の物理量では多くの組で全物体が 50 ステップ前後で捕獲され、上限ステップを大きくしても実行ステップは増えません。上限ステップの桁は、#324 の実測で決め直す必要があります。
- 測定例（2026-12-28、Xeon 2.80GHz の1コア、Release、上限300ステップ、run の最小値）。全96条件×3 backend で replay は一致しました。

| 穴/物体    | point_mass | Box2D   | Chipmunk2D |
| ------- | ---------- | ------- | ---------- |
| 8/32    | 0.055 ms   | 0.38 ms | 0.17 ms    |
| 8/128   | 0.57 ms    | 2.0 ms  | 1.2 ms     |
| 8/512   | 79 ms      | 229 ms  | 134 ms     |
| 64/512  | 148 ms     | 213 ms  | 140 ms     |
| max_rss | 3.8 MiB    | 4.9 MiB | 4.9 MiB    |

- 判断: 標準は依存の無い参照実装のままにします。engine の中では Chipmunk2D が多くの条件で Box2D より約1.5倍から3倍速いため、標準候補とします。Box2D は proof-of-concept として残します。別の CPU や compiler の値は未測定です。

## 検証の追加

- `tests/kadoka_physics_decision_metrics_test.cpp`（CTest の `kadoka_physics_decision_metrics_test`）で、決定規則の同点処理、全0の捕獲無し、seed の割れの値、一致率と寄与、不正な長さの拒否を検査します。
- `tests/kadoka_physics_ai_test.cpp`（CTest の `kadoka_physics_ai_test`）で、2つの encoder の再現性・入力順への非依存・合法手の返却・1手と64手・不正入力、最初の到達の選択、障害物、trace と backend の一致を検査します。
- `tests/kadoka_physics_engines_test.cpp`（CTest の `kadoka_physics_engines_test`。option が ON の時だけ）で、固定刻みと seed の replay、捕獲の保存則、reset 前の run の拒否を両 engine で検査します。通常の CI は option が OFF のため、この試験を実行しません。

## 未接続（他 Issue の接続部分）

- 局面と合法手から `MoveFeature` を作り、`move_id` を合法手へ戻す処理（Core 接続 #217）。
- `AntNestEncoder` を使う公式 AI の登録と、フェロモン・繁殖（#324）。
- trace の JSON を League GUI で表示する処理（#323）。
- 物理AI Family の対局実行と Pure / Reference AI の常設投入（#317）。

## 範囲外と未定義

- 砂時計・バネ・磁石・ピンボール・振り子・液体の各AIは、Issue の候補で、完了条件には含みません。
- simulation sensitivity の摂動と閾値、steps to decision の定義は、対局実行（#317）で決めます。
- Jolt Physics は 3D の研究 preset が必要になった時に検討します。
