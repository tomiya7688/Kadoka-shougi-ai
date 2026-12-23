#pragma once

// {
//   責務: [3D Physics Decision Backend の engine 非依存な契約（型・入力検査・決定論的ハッシュ）を提供する。物理エンジンの本体と公式AIへの接続は含まない],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::physics {

// v0 の剛体数の上限（#384 本文 Performance budget: max_bodies <= 128）
inline constexpr std::uint32_t kV0MaxBodies = 128; // (#384)

// v0 の step 数の上限（#384 本文 Performance budget: steps <= 240）
inline constexpr std::uint32_t kV0MaxSteps = 240; // (#384)

/* { "責務": { "PhysicsBackend": "共有 backend の種類を表す。config hash に含め、同じ backend の結果だけを比較できるようにする" }, "補足": ["値は #384 本文の Backend selection（AUTO / JOLT / REACTPHYSICS3D / BULLET）に従う"] } */
enum class PhysicsBackend : std::uint8_t {
    kAuto,
    kJolt,
    kReactPhysics3D,
    kBullet,
};

/* { "責務": { "BodyMode": "剛体の動かし方（静的・動的・運動学的）を表す" }, "補足": ["値は #384 本文の PhysicsBodyDesc.mode（static/dynamic/kinematic）に従う"] } */
enum class BodyMode : std::uint8_t {
    kStatic,
    kDynamic,
    kKinematic,
};

/* { "責務": { "ShapeKind": "剛体の形状の種類を表す。v0 は primitive shape のみ（#384 本文 v0: primitive shapes only）" } } */
enum class ShapeKind : std::uint8_t {
    kSphere,
    kBox,
    kCapsule,
};

/* { "責務": { "Vec3": "3次元のベクトル（位置・速度・重力など）を表す" }, "フィールド": { "x": "x 成分", "y": "y 成分", "z": "z 成分" } } */
struct Vec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

/* { "責務": { "Quaternion": "剛体の向きを表す。単位化は呼び出し側の責務で、この型は正規化しない" }, "フィールド": { "x": "虚部 x", "y": "虚部 y", "z": "虚部 z", "w": "実部" } } */
struct Quaternion {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double w = 1.0;
};

/* { "責務": { "ShapeDesc": "剛体の形状とその寸法を保持する" }, "フィールド": { "kind": "形状の種類", "radius": "sphere と capsule の半径（m）。box では使わない", "half_height": "capsule の円筒部の半分の高さ（m）。他の形状では使わない", "half_extents": "box の各軸の半分の寸法（m）。他の形状では使わない" }, "補足": ["寸法の単位はメートルとする（#384 本文に単位の記載なし。物理シミュレーションの慣例に合わせる）"] } */
struct ShapeDesc {
    ShapeKind kind = ShapeKind::kSphere;
    double radius = 0.0;
    double half_height = 0.0;
    Vec3 half_extents;
};

/* { "責務": { "PhysicsBodyDesc": "シーンに置く1つの剛体の初期状態と物性を保持する" }, "フィールド": { "id": "シーン内で一意な剛体の識別子", "shape": "形状", "position": "初期位置", "rotation": "初期の向き", "linear_velocity": "初期の並進速度", "angular_velocity": "初期の角速度", "mass": "質量（kg）。dynamic では正の値が必要", "friction": "摩擦係数。0 以上 1 以下", "restitution": "反発係数。0 以上 1 以下", "mode": "剛体の動かし方" }, "補足": ["#384 本文の PhysicsBodyDesc に対応する"] } */
struct PhysicsBodyDesc {
    std::uint32_t id = 0;
    ShapeDesc shape;
    Vec3 position;
    Quaternion rotation;
    Vec3 linear_velocity;
    Vec3 angular_velocity;
    double mass = 0.0;
    double friction = 0.0;
    double restitution = 0.0;
    BodyMode mode = BodyMode::kDynamic;
};

/* { "責務": { "PhysicsWorldConfig": "物理世界の実行条件（backend・重力・固定 timestep・step 数・seed）を保持する。同じ値なら同じ結果を目標とする" }, "フィールド": { "backend": "使う backend", "gravity": "重力加速度（m/s^2）", "fixed_dt": "固定 timestep（秒）。実時間の delta は使わない", "steps": "実行する step 数", "seed": "乱数 seed" }, "補足": ["fixed_dt の例 1/60 と steps の例 120 は #384 本文の Fixed timestep の例に従う"] } */
struct PhysicsWorldConfig {
    PhysicsBackend backend = PhysicsBackend::kAuto;
    Vec3 gravity;
    double fixed_dt = 0.0;
    std::uint32_t steps = 0;
    std::uint64_t seed = 0;
};

/* { "責務": { "ValidationResult": "入力検査の結果を保持する。成功か失敗か、失敗時の理由を表す" }, "フィールド": { "ok": "検査に通れば true", "message": "失敗時の日本語の理由。成功時は空文字列" } } */
struct ValidationResult {
    bool ok = true;
    std::string message;
};

/* { "責務": { "IPhysicsWorld": "物理世界の engine 非依存な最小契約を定める。実装（Jolt adapter など）は #383 の物理エンジン基盤に依存する" }, "処理": ["add_body で剛体を登録し、step で固定 timestep の step を進め、state_hash で現在状態の決定論的ハッシュを返す"], "補足": ["AI 側はこの契約だけを使い、engine の API を直接触らない（#384 本文 Engine abstraction）", "step の入力検査は validate_step_input を使う"] } */
class IPhysicsWorld {
  public:
    /* { "責務": "派生クラスの解放を正しく行う", "処理": ["何もしない"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": [] } */
    virtual ~IPhysicsWorld() = default;

    /* { "責務": "剛体を世界へ登録する", "処理": ["実装で body を追加する"], "引数": { "body": "登録する剛体の初期状態" }, "戻り値": {}, "副作用": { "世界の状態": "剛体を1つ追加する" }, "エラー": { "実装の失敗": "validate_body が失敗する入力は実装側で拒否する" }, "補足": ["呼び出し前に validate_body を使う"] } */
    virtual void add_body(const PhysicsBodyDesc& body) = 0;

    /* { "責務": "固定 timestep の step を進める", "処理": ["実装で step_count 回のシミュレーションを行う"], "引数": { "step_count": "進める step 数" }, "戻り値": {}, "副作用": { "世界の状態": "剛体の位置・速度が進む" }, "エラー": {}, "補足": ["呼び出し前に validate_step_input を使う"] } */
    virtual void step(std::uint32_t step_count) = 0;

    /* { "責務": "現在の状態の決定論的ハッシュを返す", "処理": ["実装で剛体の状態を順序に依らず集約する"], "引数": {}, "戻り値": { "state_hash": "現在状態のハッシュ値" }, "副作用": {}, "エラー": {}, "補足": ["同じ入力と同じ seed なら同じ値を返すことを目標とする"] } */
    virtual std::uint64_t state_hash() const = 0;
};

/* { "責務": "世界の実行条件を検査する", "処理": ["fixed_dt が有限かつ正であることを確認する", "steps が 1 以上 kV0MaxSteps 以下であることを確認する", "gravity の各成分が有限であることを確認する"], "引数": { "config": "検査する実行条件" }, "戻り値": { "result": "検査結果" }, "副作用": {}, "エラー": { "不正な値": "fixed_dt・steps・gravity のいずれかが範囲外または有限でない" }, "補足": [] } */
ValidationResult validate_config(const PhysicsWorldConfig& config);

/* { "責務": "1つの剛体の初期状態を検査する", "処理": ["数値がすべて有限であることを確認する", "形状の寸法が正であることを確認する", "dynamic は mass が正、他は mass が 0 以上であることを確認する", "friction と restitution が 0 以上 1 以下であることを確認する", "rotation がゼロ四元数でないことを確認する"], "引数": { "body": "検査する剛体" }, "戻り値": { "result": "検査結果" }, "副作用": {}, "エラー": { "不正な値": "数値が有限でない、寸法・質量・摩擦・反発・向きが範囲外" }, "補足": ["box の half_extents は各成分が正であることを確認する", "capsule の half_height は 0 以上であることを確認する"] } */
ValidationResult validate_body(const PhysicsBodyDesc& body);

/* { "責務": "シーン全体（実行条件と剛体の集まり）を検査する", "処理": ["validate_config で実行条件を確認する", "剛体数が kV0MaxBodies 以下であることを確認する", "id が重複しないことを確認する", "各剛体を validate_body で確認する"], "引数": { "config": "実行条件", "bodies": "剛体の一覧" }, "戻り値": { "result": "検査結果" }, "副作用": {}, "エラー": { "予算超過": "剛体数が kV0MaxBodies を超える", "重複": "同じ id の剛体がある" }, "補足": ["剛体が0個のシーンは有効とする"] } */
ValidationResult validate_scene(const PhysicsWorldConfig& config, const std::vector<PhysicsBodyDesc>& bodies);

/* { "責務": "step の要求が step 予算を超えないかを検査する", "処理": ["requested_steps が 1 以上であることを確認する", "completed_steps と requested_steps の和が config.steps 以下であることを確認する"], "引数": { "config": "実行条件", "completed_steps": "既に進んだ step 数", "requested_steps": "今回進めたい step 数" }, "戻り値": { "result": "検査結果" }, "副作用": {}, "エラー": { "要求が0": "requested_steps が 0", "予算超過": "completed_steps と requested_steps の和が config.steps を超える" }, "補足": ["和の計算は 64 bit で行い、桁あふれで検査をすり抜けないようにする"] } */
ValidationResult validate_step_input(const PhysicsWorldConfig& config, std::uint32_t completed_steps,
                                     std::uint32_t requested_steps);

/* { "責務": "実行条件の決定論的ハッシュを返す", "処理": ["backend・gravity・fixed_dt・steps・seed を固定の順序で FNV-1a 64 bit に入れる", "実数は bit 表現で入れ、-0.0 は 0.0 として扱う"], "引数": { "config": "ハッシュ化する実行条件" }, "戻り値": { "hash": "実行条件のハッシュ値" }, "副作用": {}, "エラー": {}, "補足": ["同じ値なら、どの環境でも同じハッシュになることを目標とする（整数は little-endian の8バイトで入れる）"] } */
std::uint64_t config_hash(const PhysicsWorldConfig& config);

/* { "責務": "実行条件と剛体の初期状態から、シーンの決定論的ハッシュを返す", "処理": ["実行条件を config_hash と同じ規則で入れる", "剛体を id の昇順に並べ替え、形状・位置・向き・速度・物性を固定の順序で入れる"], "引数": { "config": "実行条件", "bodies": "剛体の一覧。入力の順序は結果に影響しない" }, "戻り値": { "hash": "シーンのハッシュ値" }, "副作用": {}, "エラー": {}, "補足": ["呼び出し前に validate_scene を使う。重複 id がある場合の結果は保証しない"] } */
std::uint64_t scene_hash(const PhysicsWorldConfig& config, const std::vector<PhysicsBodyDesc>& bodies);

} // namespace kadoka::physics
