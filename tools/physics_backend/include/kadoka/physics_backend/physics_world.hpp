#pragma once

// Physics Decision Backend（#384）の公開契約。
// エンジン非依存の型・インターフェース・固定ステップの参照実装（PureFixedStepWorld）を定義する。
// Jolt 等の外部エンジン adapter は IPhysicsWorld を実装して差し替える（未実装）。

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::physics_backend {

/*
{
  "責務": { "Vec3": "3次元ベクトル（位置・速度・力・角速度の成分）を表す" },
  "フィールド": { "x": "X成分", "y": "Y成分", "z": "Z成分" },
  "補足": ["値はdoubleで保持し、演算順序を固定することで決定論性を保つ"]
}
*/
struct Vec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

/*
{
  "責務": { "Quaternion": "剛体の向きを表す単位四元数を表す" },
  "フィールド": { "w": "実部", "x": "虚部X", "y": "虚部Y", "z": "虚部Z" },
  "補足": ["既定値は恒等回転（w=1）"]
}
*/
struct Quaternion {
    double w = 1.0;
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

/*
{
  "責務": { "BodyMode": "剛体の種類（静的・動的）を表す" },
  "補足": ["kinematic は v0 の対象外（未実装）"]
}
*/
enum class BodyMode : std::uint8_t {
    kStatic = 0,
    kDynamic = 1,
};

/*
{
  "責務": { "BodyDesc": "剛体の初期状態と物性を表す記述子（primitive球のみ対応）" },
  "フィールド": {
    "id": "呼び出し側が与える一意な剛体ID",
    "position": "初期位置",
    "orientation": "初期の向き",
    "linear_velocity": "初期の並進速度",
    "angular_velocity": "初期の角速度（rad/s）",
    "mass": "質量（dynamic では正、static では無視）",
    "restitution": "反発係数（0以上1以下）",
    "mode": "静的か動的か",
    "radius": "球の半径（正）"
  },
  "エラー": { "invalid_argument": "値が有限でない・範囲外の場合" }
}
*/
struct BodyDesc {
    std::uint32_t id = 0;
    Vec3 position{};
    Quaternion orientation{};
    Vec3 linear_velocity{};
    Vec3 angular_velocity{};
    double mass = 1.0;
    double restitution = 0.0;
    BodyMode mode = BodyMode::kDynamic;
    double radius = 0.5;
};

/*
{
  "責務": { "FloorDesc": "世界に置く無限の静的平面（床）を表す" },
  "フィールド": {
    "normal": "平面の単位法線（球側へ向く）",
    "offset": "平面の符号付き距離（平面上の点 p について dot(normal, p) = offset）",
    "restitution": "平面側の反発係数（0以上1以下）"
  }
}
*/
struct FloorDesc {
    Vec3 normal{0.0, 1.0, 0.0};
    double offset = 0.0;
    double restitution = 0.0;
};

/*
{
  "責務": { "WorldConfig": "物理世界の固定条件（重力・固定時間刻み・seed・床）を表す" },
  "フィールド": {
    "gravity": "重力加速度ベクトル（m/s^2）",
    "fixed_dt": "1ステップの固定時間刻み（秒、正）。実時間は使わない",
    "seed": "replay identity に含める乱数seed（v0 の参照実装は乱数を使わない）",
    "floor": "任意の床。未指定なら床なし"
  },
  "補足": ["予算: 剛体数は kMaxBodies 以下、steps は kMaxSteps 以下（Issue #384 の v0 予算）"]
}
*/
struct WorldConfig {
    Vec3 gravity{0.0, -9.81, 0.0};
    double fixed_dt = 1.0 / 60.0;
    std::uint64_t seed = 0;
    std::optional<FloorDesc> floor;
};

/*
{
  "責務": { "BodySnapshot": "1剛体の時点の状態を表す" },
  "フィールド": {
    "id": "剛体ID",
    "mode": "静的か動的か",
    "position": "位置",
    "orientation": "向き",
    "linear_velocity": "並進速度",
    "angular_velocity": "角速度"
  }
}
*/
struct BodySnapshot {
    std::uint32_t id = 0;
    BodyMode mode = BodyMode::kDynamic;
    Vec3 position{};
    Quaternion orientation{};
    Vec3 linear_velocity{};
    Vec3 angular_velocity{};
};

/*
{
  "責務": { "PhysicsSnapshot": "全剛体の時点の状態と経過ステップ数を表す" },
  "フィールド": {
    "step_count": "開始からの実行ステップ数",
    "time": "経過シミュレーション時間（秒）",
    "bodies": "剛体ID昇順の状態一覧"
  }
}
*/
struct PhysicsSnapshot {
    std::uint64_t step_count = 0;
    double time = 0.0;
    std::vector<BodySnapshot> bodies;
};

/*
{
  "責務": { "IPhysicsWorld": "AI が使う最小の物理世界契約（エンジン非依存）を定義する" },
  "処理": ["剛体追加・力と衝撃量の付与・1ステップ進行・スナップショット取得を公開する"],
  "補足": ["AI は Jolt 等の API を直接触らず、この契約だけを使う", "run は step を指定回数呼ぶ共通処理"]
}
*/
class IPhysicsWorld {
  public:
    IPhysicsWorld() = default;
    IPhysicsWorld(const IPhysicsWorld&) = delete;
    IPhysicsWorld& operator=(const IPhysicsWorld&) = delete;
    IPhysicsWorld(IPhysicsWorld&&) = delete;
    IPhysicsWorld& operator=(IPhysicsWorld&&) = delete;
    virtual ~IPhysicsWorld() = default;

    /*
    {
      "責務": { "add_body": "剛体を追加し、記述子の内容を検証する" },
      "処理": ["記述子と予算（kMaxBodies）を検証する", "重複IDでないことを確かめる", "世界へ登録する"],
      "引数": { "desc": "追加する剛体の記述子" },
      "戻り値": { "id": "登録された剛体ID" },
      "副作用": { "剛体一覧": "剛体を1件追加する" },
      "エラー": { "invalid_argument": "記述子が不正、重複ID、または予算超過" }
    }
    */
    virtual std::uint32_t add_body(const BodyDesc& desc) = 0;

    /*
    {
      "責務": { "apply_force": "次の1ステップに作用する力を剛体へ加算する" },
      "処理": ["IDと力の有限性を検証する", "動的剛体の力の蓄積へ加算する"],
      "引数": { "id": "対象剛体ID", "force": "加える力（N）" },
      "戻り値": {},
      "副作用": { "力の蓄積": "次の step で消費され、step 後に0へ戻る" },
      "エラー": { "invalid_argument": "未知のID、静的剛体、または非有限の値" }
    }
    */
    virtual void apply_force(std::uint32_t id, const Vec3& force) = 0;

    /*
    {
      "責務": { "apply_impulse": "動的剛体の速度へ衝撃量を即時に加える" },
      "処理": ["IDと衝撃量の有限性を検証する", "質量で割って速度へ加算する"],
      "引数": { "id": "対象剛体ID", "impulse": "加える衝撃量（N・s）" },
      "戻り値": {},
      "副作用": { "剛体速度": "並進速度を変更する" },
      "エラー": { "invalid_argument": "未知のID、静的剛体、または非有限の値" }
    }
    */
    virtual void apply_impulse(std::uint32_t id, const Vec3& impulse) = 0;

    /*
    {
      "責務": { "step": "固定時間刻みで世界を1ステップ進める" },
      "処理": ["重力と力で速度を更新する", "位置と向きを積分する", "球同士・球と平面の接触を解決する", "ステップ数を進める"],
      "引数": {},
      "戻り値": {},
      "副作用": { "世界の状態": "全動的剛体の位置・速度・向きを変更する" },
      "エラー": { "invalid_argument": "設定の fixed_dt が不正な場合（構築時に検証済みのため通常は起きない）" }
    }
    */
    virtual void step() = 0;

    /*
    {
      "責務": { "snapshot": "現在の全剛体状態を剛体ID昇順で返す" },
      "処理": ["剛体を ID 昇順に並べる", "状態と経過時間を写す"],
      "引数": {},
      "戻り値": { "snapshot": "時点の状態" },
      "副作用": {},
      "エラー": {}
    }
    */
    virtual PhysicsSnapshot snapshot() const = 0;

    /*
    {
      "責務": { "backend_name": "backend の識別名を返す（replay identity に含める）" },
      "引数": {},
      "戻り値": { "name": "backend 名とバージョン" },
      "副作用": {},
      "エラー": {}
    }
    */
    virtual std::string backend_name() const = 0;

    /*
    {
      "責務": { "run": "step を指定回数だけ呼び、予算（kMaxSteps）を超えないことを保証する" },
      "処理": ["steps が kMaxSteps 以下か検証する", "step を steps 回呼ぶ"],
      "引数": { "steps": "進めるステップ数" },
      "戻り値": {},
      "副作用": { "世界の状態": "steps 回分だけ進む" },
      "エラー": { "invalid_argument": "steps が kMaxSteps を超える場合" }
    }
    */
    void run(std::uint64_t steps);

    // v0 の予算（Issue #384 の Performance budget）。
    static constexpr std::size_t kMaxBodies = 128;
    static constexpr std::uint64_t kMaxSteps = 240;
};

/*
{
  "責務": { "PureFixedStepWorld": "球と静的平面だけを扱う、外部エンジン非依存の固定ステップ参照実装を提供する" },
  "フィールド": {
    "config_": "固定条件（重力・fixed_dt・seed）",
    "bodies_": "ID昇順に保持する剛体の状態",
    "step_count_": "実行したステップ数",
    "time_": "経過シミュレーション時間"
  },
  "処理": ["IPhysicsWorld の全操作を単一スレッドの固定順で行う", "接触判定は剛体の添字順（i<j）で走査する"],
  "補足": ["接触の回転効果（摩擦・トルク）は v0 では扱わない", "乱数は使わないため seed は identity としてのみ使う"]
}
*/
class PureFixedStepWorld final : public IPhysicsWorld {
  public:
    /*
    {
      "責務": { "PureFixedStepWorld": "固定条件を検証して空の世界を作る" },
      "処理": ["fixed_dt が正の有限値か検証する", "重力が有限か検証する"],
      "引数": { "config": "固定条件" },
      "戻り値": {},
      "副作用": {},
      "エラー": { "invalid_argument": "fixed_dt が正でない、または重力が有限でない場合" }
    }
    */
    explicit PureFixedStepWorld(const WorldConfig& config);

    /*
    {
      "責務": { "~PureFixedStepWorld": "内部の剛体配列を破棄する（実装は cpp 側で定義し、Body を完全型として扱う）" },
      "副作用": { "剛体一覧": "破棄される" }
    }
    */
    ~PureFixedStepWorld() override;

    /*
    {
      "責務": { "add_body": "球または静的平面の剛体を、ID昇順を保って登録する" },
      "処理": ["記述子を検証する", "予算と重複IDを検証する", "ID昇順の位置へ挿入する"],
      "引数": { "desc": "剛体の記述子" },
      "戻り値": { "id": "登録した剛体ID" },
      "副作用": { "剛体一覧": "1件追加する" },
      "エラー": { "invalid_argument": "記述子が不正、重複ID、または剛体数が kMaxBodies を超える場合" }
    }
    */
    std::uint32_t add_body(const BodyDesc& desc) override;

    /*
    {
      "責務": { "apply_force": "動的剛体の次ステップ用の力を加算する" },
      "処理": ["IDを探す", "静的剛体でないか確かめる", "力を加算する"],
      "引数": { "id": "対象剛体ID", "force": "力" },
      "戻り値": {},
      "副作用": { "力の蓄積": "加算する" },
      "エラー": { "invalid_argument": "未知のID、静的剛体、または非有限の値" }
    }
    */
    void apply_force(std::uint32_t id, const Vec3& force) override;

    /*
    {
      "責務": { "apply_impulse": "動的剛体の速度へ衝撃量を加える" },
      "処理": ["IDと動的であることを検証する", "衝撃量を質量で割って速度へ加える"],
      "引数": { "id": "対象剛体ID", "impulse": "衝撃量" },
      "戻り値": {},
      "副作用": { "剛体速度": "並進速度を変更する" },
      "エラー": { "invalid_argument": "未知のID、静的剛体、または非有限の値" }
    }
    */
    void apply_impulse(std::uint32_t id, const Vec3& impulse) override;

    /*
    {
      "責務": { "step": "固定時間刻みで1ステップ進め、接触を解決する" },
      "処理": [
        "動的剛体の速度を重力と力で更新し、力の蓄積を0に戻す",
        "位置と向きを半陰的オイラーで積分する",
        "球同士の接触を添字順に解決する",
        "球と静的平面の接触を解決する",
        "ステップ数と時間を進める"
      ],
      "引数": {},
      "戻り値": {},
      "副作用": { "世界の状態": "全剛体の状態を変更する" },
      "エラー": {}
    }
    */
    void step() override;

    /*
    {
      "責務": { "snapshot": "剛体ID昇順の状態と経過ステップ数を返す" },
      "処理": ["剛体ごとの状態を写す"],
      "引数": {},
      "戻り値": { "snapshot": "時点の状態" },
      "副作用": {},
      "エラー": {}
    }
    */
    PhysicsSnapshot snapshot() const override;

    /*
    {
      "責務": { "backend_name": "参照実装の識別名を返す" },
      "引数": {},
      "戻り値": { "name": "pure_fixed_step_v0" },
      "副作用": {},
      "エラー": {}
    }
    */
    std::string backend_name() const override;

  private:
    struct Body;
    WorldConfig config_;
    std::vector<Body> bodies_;
    std::uint64_t step_count_ = 0;
    double time_ = 0.0;
};

/*
{
  "責務": { "snapshot_hash": "スナップショットを決定論的な64bit FNV-1a ハッシュへ写す" },
  "処理": ["ステップ数・時間・剛体の全フィールドを固定順でビット列にする", "各値を little endian の8バイトとして FNV-1a に通す"],
  "引数": { "snapshot": "ハッシュ化する状態" },
  "戻り値": { "hash": "64bitハッシュ値" },
  "副作用": {},
  "エラー": {},
  "補足": ["同じ入力なら同じ値になる（replay identity の確認用）", "浮動小数はビットパターンで扱う"]
}
*/
std::uint64_t snapshot_hash(const PhysicsSnapshot& snapshot);

/*
{
  "責務": { "ContactResult": "1組の接触判定の結果（接触の有無・法線・めり込み量）を表す" },
  "フィールド": {
    "touching": "接触しているか（めり込みを含む）",
    "normal": "単位法線。球同士は A から B へ向き、球と平面は平面の法線（球側へ向く）",
    "depth": "めり込み量（正なら重なっている）"
  }
}
*/
struct ContactResult {
    bool touching = false;
    Vec3 normal{};
    double depth = 0.0;
};

/*
{
  "責務": { "detect_sphere_sphere": "2つの球の接触を判定する" },
  "処理": ["中心間のベクトルと距離を求める", "半径の和と比べてめり込み量を求める", "距離が0なら法線を x 軸正方向に固定する"],
  "引数": {
    "center_a": "球Aの中心",
    "radius_a": "球Aの半径（正）",
    "center_b": "球Bの中心",
    "radius_b": "球Bの半径（正）"
  },
  "戻り値": { "result": "接触判定の結果" },
  "副作用": {},
  "エラー": { "invalid_argument": "半径が正でない場合" }
}
*/
ContactResult detect_sphere_sphere(const Vec3& center_a, double radius_a, const Vec3& center_b, double radius_b);

/*
{
  "責務": { "detect_sphere_plane": "球と無限平面の接触を判定する" },
  "処理": ["平面の法線と中心の符号付き距離を求める", "半径と比べてめり込み量を求める"],
  "引数": {
    "center": "球の中心",
    "radius": "球の半径（正）",
    "plane_normal": "平面の単位法線（球側へ向く）",
    "plane_offset": "平面の原点からの符号付き距離（平面上の点 p について dot(n, p) = offset）"
  },
  "戻り値": { "result": "接触判定の結果" },
  "副作用": {},
  "エラー": { "invalid_argument": "半径が正でない、または法線が単位長でない場合" }
}
*/
ContactResult detect_sphere_plane(const Vec3& center, double radius, const Vec3& plane_normal, double plane_offset);

} // namespace kadoka::physics_backend
