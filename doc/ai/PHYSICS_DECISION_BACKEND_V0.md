# 3D Physics Decision Backend v0 設計

- 目的: 軽量・headless・決定論的な3D物理シミュレーションを、公式AIが共有する判断基盤として定める（Issue #384）。
- 状態: v0 参照実装（Issue #384 の一部）。エンジン非依存の契約、球と床の固定ステップ参照実装、接触判定式、決定論的ハッシュを実装済み。Jolt adapter・2D基盤（#383）・#324 移行・2つ目のPhysics AI は未実装。
- 最終確認日: 2026-12-23
- 関連文書: [設計書の目次](../README.md)

## 要約

Physics AI が物理エンジンを個別に持たないよう、AI が触れるのは `IPhysicsWorld` の最小契約だけにします。v0 の参照実装 `PureFixedStepWorld` は、固定時間刻み・固定順序・乱数なしで、球と無限平面（床）だけを扱います。同じ入力と同じ設定からは同じ `snapshot_hash` になります。Jolt などの外部エンジンは、この契約を実装する adapter として後から差し替えます。

## 範囲

- 対象: `tools/physics_backend`（ライブラリ `kadoka_shogi_physics_backend`）、`tests/physics_backend_test.cpp`（`physics_backend_test`）。
- 実装済み:
  - `IPhysicsWorld`: `add_body`・`apply_force`・`apply_impulse`・`step`・`snapshot`・`backend_name`・`run`。
  - `PureFixedStepWorld`: 半陰的オイラー積分、四元数の向き更新、球同士と球・床の接触解決（反発係数は小さい方を採用）。
  - 接触判定式: `detect_sphere_sphere`（A から B への法線）、`detect_sphere_plane`（平面法線は球側）。
  - `snapshot_hash`: ステップ数・時間・剛体の全フィールドを FNV-1a 64bit で写す。`-0` は `+0` として扱う。
- 未実装（待ち）:
  - Jolt adapter（`IPhysicsWorld` の実装）。外部エンジンの導入と CROSS_PLATFORM_DETERMINISTIC の設定は、依存を入れる別作業で行う。
  - box・capsule・convex などの primitive。v0 は球のみ。
  - 接触の摩擦・回転効果、kinematic 剛体、constraint。
  - ベンチマーク（60/120/240 ステップの計測）と config hash の組み立て（`PhysicsConfig hash`）。
  - #383 の 2D 基盤に依存する部分（2D 的 AI を Z 軸拘束で表す形）。今回は 3D の契約だけを作った。
  - #324 アリの巣の移行、2つ目の Physics AI による汎用性確認。

## 契約

- 単位: 長さはメートル、時間は秒、質量はキログラム。値は `double` で保持し、演算順序を固定する。
- 時間刻み: 実時間を使わない。`WorldConfig::fixed_dt` の固定刻みだけで進める。
- 予算（v0）: 剛体数は `kMaxBodies = 128` 以下、`run` の steps は `kMaxSteps = 240` 以下。
- 不正入力（非有限値、重複 ID、静的剛体への力、予算超過など）は `std::invalid_argument` で拒否する。
- 静的剛体は速度を持てない。力と衝撃量も受け付けない。

## 決定論性

- 同一の identity（backend 名 `pure_fixed_step_v0`、`WorldConfig`、剛体の記述子、step 数）なら、同じ `snapshot_hash` になることを目標にする。
- 剛体は ID 昇順で保持し、接触は添字 i < j の順で走査する。乱数は使わないため、`seed` は identity に含めるだけで参照実装の計算には使わない。
- 浮動小数の差はコンパイラと CPU に依存しうるため、参照実装の保証範囲はこの文書の既定ビルド（同一の compiler と設定）に限る。cross-platform 保証は Jolt 採用時に別途決める。

## テスト

`physics_backend_test` が次を検証します。

- 球同士・球と平面の接触判定（めり込み量と法線）。
- 重力だけの自由落下が半陰的オイラーの閉形式と一致すること。
- 力は次の1ステップだけ作用し、衝撃量は即時に速度へ加わること。
- 静的剛体が動かず、力や速度を受け付けないこと。
- 床での反発係数どおりの反転と、めり込みの押し戻し。
- 等質量の正面衝突（反発係数1）で速度が入れ替わること。
- 角速度による向きが単位四元数のまま回ること。
- 同じ入力で同じハッシュ、入力が違えばハッシュが変わり、`-0` と `+0` が同じハッシュになること。
- ID 昇順、重複 ID・予算超過・不正な `fixed_dt`・未知の ID の拒否。

## 関連

- Issue #384 の受け入れ条件のうち、engine-independent contract、fixed timestep、deterministic replay test（同一入力の一致）、headless（描画なし）、primitive collider（球）、force/impulse、snapshot、config hash の基礎部分（ハッシュ）は実装済みです。
- 未達の条件は上の「未実装（待ち）」を参照してください。
