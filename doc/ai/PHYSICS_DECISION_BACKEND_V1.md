# Physics Decision Backend v1

- 目的: 合法手を物理世界の穴へ写像し、固定刻みのシミュレーション結果から着手を選ぶ公式AI群（アリの巣 #324 など）で共有する、軽量な物理意思決定基盤の共通I/Fと検証の仕様を定めます。
- 状態: 部分実装（Issue #383）。共通I/F・仕様検証・外部ライブラリを使わない参照 backend を実装しました。Box2D・Chipmunk2D の導入と比較、#324 の adapter は前提不足のため未実装です（後述）。
- 最終確認日: 2026-12-23

## 要約

Physics Decision Backend は、将棋 Core に物理 simulation を入れずに、AI 側の盤面から物理世界への写像と、物理結果から着手への復号を分けるための境界です。

```
Position
 -> Legal Moves
 -> PhysicsWorldEncoder（未実装）
 -> PhysicsWorldSpec
 -> PhysicsDecisionBackend::run（PhysicsBudget）
 -> PhysicsObservation
 -> MoveDecoder（未実装）
 -> 合法手
```

v1 では、公開 I/F（`PhysicsWorldSpec`・`PhysicsBudget`・`PhysicsObservation`・`PhysicsDecisionBackend`）と、その検証、外部ライブラリを使わない参照実装 `ToyBallBackend` を提供します。`ToyBallBackend` は Box2D の代わりではなく、I/F・決定性・reset の再利用を確かめるための最小実装です。物理ライブラリの型は公開 I/F に現れません。

## 対象読者と使い方

物理を使う公式AIを作る開発者向けです。次の手順で使います。

1. `PhysicsWorldSpec` を作ります（領域・重力・反発・body 数・穴）。穴は合法手1つに1つ対応させ、`move_index` を一意にします。
2. `ToyBallBackend::reset(spec, seed)` で初期状態を作ります。
3. `run(budget)` で観測 `PhysicsObservation` を得ます。同じ budget を何度 `run` しても結果は同じです。

## 公開 I/F

| 名前 | 役割 | 主な規則 |
| --- | --- | --- |
| `PhysicsTarget` | 合法手1つに対応する穴 | `move_index` は一意。中心は領域内、半径は正 |
| `PhysicsWorldSpec` | 世界の設定 | 幅・高さは正。`body_count` は1以上。穴は1つ以上 |
| `PhysicsBudget` | 1回の上限 | `max_steps` は1以上。`fixed_dt` は正の有限値。`max_bodies >= body_count`。`seed` は reset の seed と一致 |
| `PhysicsObservation` | 穴ごとの観測 | 各ベクトルは穴の添字順。未到達の `arrival_time` は +inf |
| `PhysicsDecisionBackend` | 差し替え境界 | `reset` で世界を作り、`run` で観測を返す |

不正な入力は `std::invalid_argument` を投げます。reset 前の `run` は `std::logic_error` を投げます。

## 参照 backend（ToyBallBackend）の仕様

- 世界は壁で囲まれた2D領域です。body は点で、外部の障害物は持ちません。
- 初期配置は seed から決めます。乱数は splitmix64 で作り、分布変換は自前で行うので処理系によらず同じ列になります。body は領域の上部に置き、水平速度を小さく与えます。
- 各ステップは固定順で行います。速度に重力を加え、その速度で位置を進めます（半陰的な更新）。壁では反発係数 `restitution` で速度を反転し、位置を領域内に戻します。
- 穴の判定は、中心が穴の半径以内に入った時です。吸収された body は以後動かしません。穴が複数ある時は添字の若い穴を優先します。連続衝突判定は無いので、速い body は穴を通り抜けることがあります。
- 全 body が吸収されるか、`max_steps` に達した時に止まります。

観測の定義は次のとおりです。

| 値 | 定義 |
| --- | --- |
| `occupancy[j]` | 穴 j に入った body の数 |
| `move_mass[j]` | 穴 j に入った body の質量の合計（1 body の質量は 1） |
| `arrival_time[j]` | 穴 j に最初に入った時刻（ステップ数 × `fixed_dt`）。未到達は +inf |
| `collision_impulse[j]` | 穴 j に入った時の質量×速さの合計 |
| `steps` | 実行したステップ数 |
| `replay_hash` | seed・ステップ数・観測・最終 body 状態の全ビットを固定順に混ぜた64bit値 |

## 決定性と再利用

- 同じ spec・seed・budget は、同じ観測と同じ `replay_hash` を返します（テスト `physics_decision_backend_test` で確認）。
- seed が違えば初期配置が違い、`replay_hash` も変わります（seed 感度）。
- `run` は毎回 reset の初期状態から始めます。同じ backend で繰り返しても、新規の run と結果が一致します。
- `reset` は body の確保済み領域を縮めません。`body_capacity()` で確保量を確認できます。

## 未決の仕様の既定値

Issue #383 の本文で未決の部分は、既存の NOT_MINUS_V1 と同じ既定に合わせます。

- 大域 seed から seed を作る時は、既存の `derive_seed` を使います。
- 同点の扱いは、既存の選択器と同じく合法手の順の先頭を優先します。
- 合法手と穴の対応は1対1とし、穴の座標は正規化した座標（0以上の領域内）で書きます。
- body 数の上限は `PhysicsBudget::max_bodies` で必ず守ります。

## 依存の記録

| 項目 | 状態 |
| --- | --- |
| 外部物理ライブラリ | 未導入（v1 の `kadoka_physics_decision` は標準 C++ のみ） |
| 候補 | Box2D（第一候補）、Chipmunk2D（最軽量候補）、Jolt（3D optional） |
| version / source pin | 導入時に決めて記録します（未定） |
| license | 導入時に各ライブラリの LICENSE を確認して記録します（未確認） |

## 完了条件の状態（Issue #383）

| 完了条件 | 状態 |
| --- | --- |
| PhysicsDecisionBackend I/F | 実装済み |
| PhysicsWorldSpec / PhysicsBudget | 実装済み |
| Box2D proof-of-concept | 未実装（前提不足: Box2D は main に無く、導入が必要） |
| Chipmunk2D microbenchmark | 未実装（前提不足: Chipmunk2D は main に無く、導入が必要） |
| fixed timestep / seed replay test | 実装済み（参照 backend で確認） |
| world reuse / reset benchmark | 部分実装（再利用と確保量の確認のみ。時間計測は未実装） |
| #324 アリの巣 adapter | 未実装（前提不足: #324 の実装が main に無い） |
| 玉転がし AI prototype | 未実装（前提不足: MoveDecoder と PhysicsWorldEncoder が無い） |
| physics trace を League GUI で観測 | 未実装（前提不足: 観測を表示する仕組みが #383 の範囲外） |
| backend の dependency / version / license 記録 | 部分（外部依存なしを記録。導入時に追記） |

## 次の作業

1. Box2D を導入し、同じ世界で ToyBallBackend と比較する PoC と microbenchmark を作る（導入の承認は別途）。
2. #324 の実装後に、アリの巣 adapter（PhysicsWorldEncoder と MoveDecoder）を作る。
3. 玉転がし AI の prototype で、physics contribution（seed 感度・直接評価との一致率）を測る。

## 関連

- [ダイナミックマシン v1](tree/DYNAMIC_MACHINE_V1.md)（着手前後の変化量による1手選択の例）
- [ノットマイナス v1](tree/NOT_MINUS_V1.md)（seed・同点・fallback の既定）
