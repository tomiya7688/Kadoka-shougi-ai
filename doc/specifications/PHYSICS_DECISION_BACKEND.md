# 3D Physics Decision Backend の契約（Issue #384）

- 目的: 複数の公式AIが共有する3D物理 backend の engine 非依存な契約（型、入力検査、決定論的ハッシュ）を定めます。
- 状態: 一部実装（契約と検査のみ。物理シミュレーションの本体と公式AIへの接続は未実装）
- 最終確認日: 2026-12-23
- 関連: [Physics Decision Backend 基盤（#383）](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/383)、[#384 本文](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/384)、[指し手生成の仕様](MOVE_GENERATION.md)

この文書が日本語の正本です。

## 要約

- 物理 backend の AI 側の契約（`IPhysicsWorld`）、剛体・実行条件の型、入力検査、決定論的ハッシュを `tools/physics_backend` に置きます。
- 依存ライブラリはありません。標準ライブラリだけで動き、描画・window・GPU を使いません（headless）。
- 物理エンジン（Jolt など）の adapter と `IPhysicsWorld` の実装は未実装です（依存: #383 の物理エンジン基盤）。
- 公式AIへの接続（#324 アリの巣の移行、第二の Physics AI による汎用性の確認）は未実装です（依存: #324、#382）。

## 範囲

| 区分     | 内容                                                                                                             | 状態                                   |
| ------ | -------------------------------------------------------------------------------------------------------------- | ------------------------------------ |
| 契約     | `PhysicsBackend`、`BodyMode`、`ShapeKind`、`Vec3`、`Quaternion`、`ShapeDesc`、`PhysicsBodyDesc`、`PhysicsWorldConfig` | 実装済み                                 |
| 契約     | `IPhysicsWorld`（`add_body`、`step`、`state_hash`）                                                                | 純粋な virtual 関数の定義のみ。実装は未実装（依存: #383） |
| 検査     | `validate_config`、`validate_body`、`validate_scene`、`validate_step_input`                                       | 実装済み                                 |
| ハッシュ   | `config_hash`、`scene_hash`（FNV-1a 64 bit）                                                                      | 実装済み                                 |
| 物理本体   | 剛体の積分、衝突、拘束、力と impulse の適用                                                                                     | 未実装（依存: #383 の Jolt adapter）         |
| 公式AI接続 | Position から PhysicsScene への写像、評価関数、#324 の移行                                                                    | 未実装（依存: #324、#382）                   |
| 計測     | microbenchmark、60/120/240 step の遅延測定                                                                           | 未実装（依存: #383 の実装）                    |

## 決めた値と根拠

| 項目                      | 値                                    | 根拠                                                  |
| ----------------------- | ------------------------------------ | --------------------------------------------------- |
| 剛体数の上限 `kV0MaxBodies`   | 128                                  | #384 本文の Performance budget（v0: max_bodies \<= 128） |
| step 数の上限 `kV0MaxSteps` | 240                                  | #384 本文の Performance budget（v0: steps \<= 240）      |
| 固定 timestep の例          | 1/60 秒                               | #384 本文の Fixed timestep の例。上限は本文に無いため検査しない          |
| step 数の例                | 120                                  | #384 本文の Fixed timestep の例                          |
| 寸法の単位                   | メートル                                 | #384 本文に単位の記載が無い。物理シミュレーションの慣例に合わせる                 |
| 摩擦・反発の範囲                | 0 以上 1 以下                            | #384 本文に範囲の記載が無い。物理 engine の一般的な範囲に合わせる             |
| 質量                      | dynamic は正、static と kinematic は 0 以上 | #384 本文に記載が無い。静的な剛体は質量を使わないため                       |
| 重力                      | 値を持たない（呼び出し側が指定）                     | #384 本文に数値が無い                                       |

上限の値はすべて v0 の予算です。上限を変える時は、#384 の benchmark 結果と同じ作業で更新します。

## 検査の規則

### 実行条件（`validate_config`）

1. `fixed_dt` は有限かつ正であること。実時間の delta は使いません。
2. `steps` は 1 以上 `kV0MaxSteps` 以下であること。
3. `gravity` の各成分は有限であること。

### 剛体（`validate_body`）

1. 位置、向き、速度、質量、摩擦、反発が有限であること。
2. 向きがゼロ四元数でないこと。
3. dynamic は質量が正であること。
4. 摩擦と反発が 0 以上 1 以下であること。
5. 形状の寸法が正であること（box は各成分、sphere と capsule は半径、capsule の `half_height` は 0 以上）。

### シーン（`validate_scene`）

1. 実行条件の検査が通ること。
2. 剛体数が `kV0MaxBodies` 以下であること。剛体が 0 個のシーンは有効です。
3. `id` が重複しないこと。
4. 各剛体が `validate_body` を通ること。

### step 入力（`validate_step_input`）

1. `requested_steps` は 1 以上であること。
2. `completed_steps + requested_steps` が `config.steps` 以下であること。和は 64 bit で計算し、桁あふれで検査をすり抜けないようにします。

## 決定論的ハッシュ

- 同じ実行条件と同じ剛体の集まりなら、どの環境でも同じ値になることを目標とします。
- 整数は little-endian の 8 バイトとして入れます。実数は bit 表現で入れ、-0.0 は 0.0 として扱います。
- `config_hash` は backend、gravity、fixed_dt、steps、seed の順に入れます。
- `scene_hash` は `config_hash` と同じ順序で実行条件を入れ、剛体数の後に剛体を `id` の昇順で入れます。入力の順序は結果に影響しません。
- 入れる順序を変えると既存の値が変わります。順序を変える時は、テストの既知の値（`tests/physics_backend_test.cpp`）と本文を同じ作業で更新します。

## 未解決事項

- `IPhysicsWorld` の実装（Jolt adapter）と、固定 timestep の replay テストは #383 の物理エンジン基盤に依存します。
- 浮動小数点の差で結果が変わる範囲は、backend が保証する範囲を実装時に明記します。現時点の検査は同じ実行環境での同一性だけを対象にします。
- 公式AIへの接続（#324 の移行、第二の Physics AI）は未実装です。
- 実行結果の snapshot と trajectory、ログへの記録（#323 の physics telemetry）は未実装です。
