# 3D Physics Decision Backend の契約（Issue #384）

- 目的: 複数の公式AIが共有する3D物理 backend の engine 非依存な契約（型、入力検査、決定論的ハッシュ）を定めます。
- 状態: 一部実装（契約・検査・primitive 形状と距離拘束の参照実装・衝突型 Physics AI まで。Jolt adapter と公式AI登録は未実装）
- 最終確認日: 2026-12-28
- 関連: [Physics Decision Backend 基盤（#383）](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/383)、[#384 本文](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/384)、[指し手生成の仕様](MOVE_GENERATION.md)

この文書が日本語の正本です。

## 要約

- 物理 backend の AI 側の契約（`IPhysicsWorld`）、剛体・拘束・実行条件の型、入力検査、決定論的ハッシュを `tools/physics_backend` に置きます。
- 参照実装（`ReferencePhysicsWorld`）は sphere・box・capsule の剛体、床、距離拘束を固定 timestep で進めます。回転は積分しません。
- 合法手ごとに simulation して選ぶ共通部分と、衝突型の Physics AI を置きます。合法手は Core が生成します。
- 標準ライブラリと Core だけで動き、描画・window・GPU を使いません（headless）。試験は CI の `ctest` で動きます。
- Jolt adapter は未実装です（#384）。Jolt の入手と依存の追加が必要で、作成環境では入手できませんでした。
- 公式AIの登録（#382）と telemetry の記録（#323）は未接続です。#324 は移行設計だけを定めます。

## 範囲

| 区分             | 内容                                                                            | 状態                       |
| -------------- | ----------------------------------------------------------------------------- | ------------------------ |
| 契約             | 型と `IPhysicsWorld`（登録、拘束、力と impulse、step、snapshot、状態ハッシュ）、`record_trajectory` | 実装済み                     |
| 参照実装           | `ReferencePhysicsWorld`                                                       | 実装済み                     |
| 検査とハッシュ        | `validate_*`、`config_hash`、`scene_hash`（FNV-1a 64 bit）                        | 実装済み                     |
| Physics AI     | `select_physics_move`、`CollisionSceneEncoder`、`NearestApproachEvaluator`      | 実装済み                     |
| 計測             | `kadoka_physics_reference_bench`（60/120/240 step、32/64/128 剛体）                | 実装済み。Jolt との比較は未実装（#384） |
| engine adapter | Jolt                                                                          | 未実装（#384）                |
| 公式AI接続         | manifest 登録（#382）、telemetry（#323）                                             | 未接続                      |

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

## 参照実装（`ReferencePhysicsWorld`）

- 床は y = 0 の無限平面、法線は +y です。形状の最下点が床より下なら押し戻します。
- 1 step は semi-implicit Euler で並進を進め、拘束、剛体の組、床の順の解決を 8 回反復します（#384）。
- 剛体の組は id 順の総当たりです。登録順は結果に影響しません。
- 反発は大きい方、摩擦は積の平方根で合成します。第一候補の Jolt の既定に合わせ、adapter 追加時の差を減らします。床との接触は剛体側の値だけを使います。
- static は動かず、速度の指定を拒否します。kinematic は指定速度で進み、重力・力・接触の影響を受けません。
- `apply_force` の力は次の 1 step だけ効きます。`apply_impulse` は速度を impulse / 質量 だけ変えます。どちらも dynamic だけに使えます。
- backend は `kAuto` だけを受け付けます。乱数を使わないため seed は結果に影響しません。
- `record_trajectory` は初期状態を含め step 数 + 1 個の snapshot を返します。1 回の `step(N)` と最終状態が一致します。
- 浮動小数点の再現は、同じバイナリ・同じ環境を対象とします。

### 回転を積分しない理由

| 案     | 内容                               | 判断                                         |
| ----- | -------------------------------- | ------------------------------------------ |
| 並進だけ  | 向きは初期値のまま。box と capsule は傾けて置けます | 採用。v0 の判断装置には足り、慣性と接触点群の実装が不要です            |
| 回転も積分 | 慣性テンソルと接触点群を解きます                 | 不採用。engine の作り直しになり、Jolt adapter の役割と重なります |

倒れ方を使う AI（ドミノ型、積み木型）は、Jolt adapter の追加後に作ります（#384）。

## 接触判定

| 組                    | 方法                            |
| -------------------- | ----------------------------- |
| sphere・capsule どうし   | 2 線分の最近点と半径の和                 |
| sphere・capsule と box | 線分上の最近点を三分探索し、中心線が箱の内側なら分離軸定理 |
| box どうし              | 分離軸定理（15 軸）                   |

## 拘束

#384 本文は `ConstraintDesc` の中身を定めていないため、次の案から選びました。

| 案        | 内容                              | 判断                            |
| -------- | ------------------------------- | ----------------------------- |
| 距離の範囲    | 剛体の中心と、別の剛体または固定点の距離を下限と上限に保ちます | 採用。棒、ロープ、点の固定、振り子を 1 つの型で表せます |
| 点と hinge | 取り付け点と回転軸を持ちます                  | 不採用。回転を積分しないため意味がありません        |
| 6 自由度    | 軸ごとの制限                          | 不採用。v0 には過大です                 |

拘束の上限は 256 本です（#384）。少なくとも一方は dynamic の剛体が必要です。位置を直接戻す方法のため、振り子の運動エネルギーは少しずつ減ります。

## Physics AI

`PhysicsSceneEncoder` と `PhysicsEvaluator` を差し替えると別の AI になります。`select_physics_move` は Core の合法手を順に試し、得点が最大の手を選びます。同点は列挙順で先の手です。候補ごとに得点、状態ハッシュ、剛体数、step 数を返します。

衝突型（`pure_physics_collision_scene_encoder_v1` と `pure_physics_nearest_approach_evaluator_v1`）は次の規則です。

1. 着手後の駒を半径 0.35 m の静的な球にします。1 升は 1 m です（#384）。
2. 移動先の升から、相手玉の升へ半径 0.2 m の球を 6 m/s で打ち出します（#384）。相手玉が無ければ盤の中央を目標にします。
3. 120 step の間に球が目標へ最も近づいた水平距離の符号反転を得点にします。

この AI は汎用性を確かめる試作です。強さは評価していません。時間制限と中断には対応していないため、対局基盤へ組み込む時（#382）に追加します。

## #324 アリの巣の移行設計

#324 の独自の 2 次元世界を、次の対応でこの backend へ移します。移行の実装は #324 の実装が main に入った後に行います。

| アリの巣             | backend での表現                                   |
| ---------------- | ---------------------------------------------- |
| 盤の平面 [0,1]×[0,1] | x-z 平面。重力 0 にし、高さを固定します                        |
| 壁の反射             | 4 枚の static box。反発係数 1                         |
| アリ               | dynamic の球。`step(1)` の前に遺伝子から求めた impulse を与えます |
| 餌（合法手）           | 剛体にせず、AI 側の座標として持ちます。合法手は 128 を超えるためです         |
| フェロモン            | AI 側の格子として持ちます。backend には入れません                 |
| 判定               | 最終 snapshot で、餌の半径内のアリ数を数えます                   |

アリの数は 128 以下（壁を引くと 124）にします。step 予算は 240 です。#324 の既定の 1200 tick は超えるため、移行時に tick 数と速度を調整して再評価し、identity の版を上げます。アリどうしの接触は素通りと結果が変わるため、この差も再評価の対象です。

## 試験

`tests/physics_backend_test.cpp`、`tests/physics_reference_world_test.cpp`、`tests/physics_collision_test.cpp` です。

## 決定論的ハッシュ

- 同じ実行条件と同じ剛体の集まりなら、どの環境でも同じ値になることを目標とします。
- 整数は little-endian の 8 バイトとして入れます。実数は bit 表現で入れ、-0.0 は 0.0 として扱います。
- `config_hash` は backend、gravity、fixed_dt、steps、seed の順に入れます。
- `scene_hash` は `config_hash` と同じ順序で実行条件を入れ、剛体数の後に剛体を `id` の昇順で入れます。入力の順序は結果に影響しません。
- 入れる順序を変えると既存の値が変わります。順序を変える時は、テストの既知の値（`tests/physics_backend_test.cpp`）と本文を同じ作業で更新します。
- 参照実装の `state_hash` は、`scene_hash` の値（config.steps の位置に完了 step 数を入れたもの）に続けて、剛体 id 順の未適用の力と、拘束 id 順の拘束を入れます。

## 未解決事項

- Jolt adapter と、Jolt・ReactPhysics3D との比較は未実装です（#384）。環境をまたぐ再現の保証範囲は、この時に決めます。
- 参照実装の剛体の組は総当たりです。128 剛体・240 step では秒単位かかる場合があります。
- 公式AIの manifest 登録（#382）、telemetry の記録（#323）、#324 の移行実装は未接続です。
