#include "kadoka/physics/physics_contract.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <unordered_set>
#include <utility>
#include <vector>

namespace kadoka::physics {

namespace {

// FNV-1a 64 bit の初期値と素数（標準的な定数）
constexpr std::uint64_t kFnvOffsetBasis = 0xcbf29ce484222325ULL;
constexpr std::uint64_t kFnvPrime = 0x100000001b3ULL;

/* { "責務": "失敗の検査結果を作る", "処理": ["理由を保持した失敗の結果を返す"], "引数": { "message": "失敗の日本語の理由" }, "戻り値": { "result": "ok が false の検査結果" }, "副作用": {}, "エラー": {}, "補足": [] } */
ValidationResult failure(std::string message) {
    return ValidationResult{false, std::move(message)};
}

/* { "責務": "成功の検査結果を作る", "処理": ["ok が true で message が空の結果を返す"], "引数": {}, "戻り値": { "result": "成功の検査結果" }, "副作用": {}, "エラー": {}, "補足": [] } */
ValidationResult success() {
    return ValidationResult{true, std::string{}};
}

/* { "責務": "実数が有限かどうかを判定する", "処理": ["NaN と無限大を除外する"], "引数": { "value": "判定する実数" }, "戻り値": { "finite": "有限なら true" }, "副作用": {}, "エラー": {}, "補足": [] } */
bool is_finite(double value) {
    return std::isfinite(value);
}

/* { "責務": "ベクトルの全成分が有限かどうかを判定する", "処理": ["x・y・z のすべてを is_finite で判定する"], "引数": { "v": "判定するベクトル" }, "戻り値": { "finite": "全成分が有限なら true" }, "副作用": {}, "エラー": {}, "補足": [] } */
bool is_finite(const Vec3& v) {
    return is_finite(v.x) && is_finite(v.y) && is_finite(v.z);
}

/* { "責務": "四元数の全成分が有限かどうかを判定する", "処理": ["x・y・z・w のすべてを is_finite で判定する"], "引数": { "q": "判定する四元数" }, "戻り値": { "finite": "全成分が有限なら true" }, "副作用": {}, "エラー": {}, "補足": [] } */
bool is_finite(const Quaternion& q) {
    return is_finite(q.x) && is_finite(q.y) && is_finite(q.z) && is_finite(q.w);
}

/* { "責務": "ハッシュへ入れる値を、環境に依らない順序と表現で積み上げる", "フィールド": { "state_": "現在の FNV-1a の状態" }, "処理": ["整数は little-endian の8バイトとして取り込む", "実数は bit 表現で取り込み、-0.0 は 0.0 に揃える"], "補足": ["FNV-1a 64 bit の標準的な規則に従う"] } */
class Fnv1a64 {
  public:
    /* { "責務": "64 bit 整数を取り込む", "処理": ["下位バイトから順に8バイトを取り込む"], "引数": { "value": "取り込む整数" }, "戻り値": {}, "副作用": { "state_": "ハッシュ状態を更新する" }, "エラー": {}, "補足": ["メモリ上の並びに依存させないため、バイト単位で明示的に分解する"] } */
    void add_u64(std::uint64_t value) {
        for (int i = 0; i < 8; ++i) {
            add_byte(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFFU));
        }
    }

    /* { "責務": "実数を取り込む", "処理": ["0 と比較して -0.0 を 0.0 に揃える", "bit 表現を整数として add_u64 へ渡す"], "引数": { "value": "取り込む実数" }, "戻り値": {}, "副作用": { "state_": "ハッシュ状態を更新する" }, "エラー": {}, "補足": ["NaN は呼び出し前に validate 系関数で拒否する前提"] } */
    void add_double(double value) {
        // -0.0 == 0.0 なので、比較で 0 に揃えてから bit 表現を取る
        if (value == 0.0) {
            value = 0.0;
        }
        add_u64(std::bit_cast<std::uint64_t>(value));
    }

    /* { "責務": "ベクトルを取り込む", "処理": ["x・y・z の順に add_double へ渡す"], "引数": { "v": "取り込むベクトル" }, "戻り値": {}, "副作用": { "state_": "ハッシュ状態を更新する" }, "エラー": {}, "補足": [] } */
    void add_vec3(const Vec3& v) {
        add_double(v.x);
        add_double(v.y);
        add_double(v.z);
    }

    /* { "責務": "現在のハッシュ値を返す", "処理": ["state_ をそのまま返す"], "引数": {}, "戻り値": { "value": "現在のハッシュ値" }, "副作用": {}, "エラー": {}, "補足": [] } */
    std::uint64_t value() const {
        return state_;
    }

  private:
    /* { "責務": "1バイトを FNV-1a の規則で取り込む", "処理": ["XOR してから素数を掛ける"], "引数": { "byte": "取り込む1バイト" }, "戻り値": {}, "副作用": { "state_": "ハッシュ状態を更新する" }, "エラー": {}, "補足": [] } */
    void add_byte(std::uint8_t byte) {
        state_ ^= static_cast<std::uint64_t>(byte);
        state_ *= kFnvPrime;
    }

    std::uint64_t state_ = kFnvOffsetBasis;
};

/* { "責務": "実行条件をハッシュへ固定の順序で入れる", "処理": ["backend・gravity・fixed_dt・steps・seed の順に取り込む"], "引数": { "hasher": "取り込み先のハッシュ", "config": "取り込む実行条件" }, "戻り値": {}, "副作用": { "hasher": "ハッシュ状態を更新する" }, "エラー": {}, "補足": ["順序を変えると既存のハッシュ値が変わるため、変更しない"] } */
void add_config(Fnv1a64& hasher, const PhysicsWorldConfig& config) {
    hasher.add_u64(static_cast<std::uint64_t>(config.backend));
    hasher.add_vec3(config.gravity);
    hasher.add_double(config.fixed_dt);
    hasher.add_u64(config.steps);
    hasher.add_u64(config.seed);
}

/* { "責務": "剛体の初期状態をハッシュへ固定の順序で入れる", "処理": ["id・mode・形状・位置・向き・速度・物性の順に取り込む"], "引数": { "hasher": "取り込み先のハッシュ", "body": "取り込む剛体" }, "戻り値": {}, "副作用": { "hasher": "ハッシュ状態を更新する" }, "エラー": {}, "補足": ["順序を変えると既存のハッシュ値が変わるため、変更しない"] } */
void add_body(Fnv1a64& hasher, const PhysicsBodyDesc& body) {
    hasher.add_u64(body.id);
    hasher.add_u64(static_cast<std::uint64_t>(body.mode));
    hasher.add_u64(static_cast<std::uint64_t>(body.shape.kind));
    hasher.add_double(body.shape.radius);
    hasher.add_double(body.shape.half_height);
    hasher.add_vec3(body.shape.half_extents);
    hasher.add_vec3(body.position);
    hasher.add_double(body.rotation.x);
    hasher.add_double(body.rotation.y);
    hasher.add_double(body.rotation.z);
    hasher.add_double(body.rotation.w);
    hasher.add_vec3(body.linear_velocity);
    hasher.add_vec3(body.angular_velocity);
    hasher.add_double(body.mass);
    hasher.add_double(body.friction);
    hasher.add_double(body.restitution);
}

} // namespace

/* { "責務": "世界の実行条件を検査する", "処理": ["fixed_dt が有限かつ正であることを確認する", "steps が 1 以上 kV0MaxSteps 以下であることを確認する", "gravity の各成分が有限であることを確認する"], "引数": { "config": "検査する実行条件" }, "戻り値": { "result": "検査結果" }, "副作用": {}, "エラー": { "不正な値": "fixed_dt・steps・gravity のいずれかが範囲外または有限でない" }, "補足": [] } */
ValidationResult validate_config(const PhysicsWorldConfig& config) {
    // fixed_dt は有限かつ正であることが必要（実時間の delta は使わない）
    if (!is_finite(config.fixed_dt) || config.fixed_dt <= 0.0) {
        return failure("fixed_dt は有限かつ正の値である必要があります");
    }
    if (config.steps == 0) {
        return failure("steps は1以上である必要があります");
    }
    if (config.steps > kV0MaxSteps) {
        return failure("steps が v0 の上限 kV0MaxSteps を超えています");
    }
    if (!is_finite(config.gravity)) {
        return failure("gravity の各成分は有限である必要があります");
    }
    return success();
}

/* { "責務": "1つの剛体の初期状態を検査する", "処理": ["位置・向き・速度・質量・物性が有限であることを確認する", "rotation がゼロ四元数でないことを確認する", "dynamic は mass が正、他は mass が 0 以上であることを確認する", "friction と restitution が 0 以上 1 以下であることを確認する", "形状ごとに寸法が範囲内であることを確認する"], "引数": { "body": "検査する剛体" }, "戻り値": { "result": "検査結果" }, "副作用": {}, "エラー": { "不正な値": "数値が有限でない、寸法・質量・摩擦・反発・向きが範囲外" }, "補足": ["box の half_extents は各成分が正であることを確認する", "capsule の half_height は 0 以上であることを確認する"] } */
ValidationResult validate_body(const PhysicsBodyDesc& body) {
    if (!is_finite(body.position) || !is_finite(body.rotation) || !is_finite(body.linear_velocity) ||
        !is_finite(body.angular_velocity)) {
        return failure("位置・向き・速度は有限な値である必要があります");
    }
    if (!is_finite(body.mass) || !is_finite(body.friction) || !is_finite(body.restitution)) {
        return failure("質量・摩擦・反発は有限な値である必要があります");
    }
    // 四元数の長さが0だと向きを定義できないため拒否する
    const Quaternion& q = body.rotation;
    if (q.x == 0.0 && q.y == 0.0 && q.z == 0.0 && q.w == 0.0) {
        return failure("rotation はゼロ四元数であってはいけません");
    }
    if (body.mode == BodyMode::kDynamic) {
        if (body.mass <= 0.0) {
            return failure("dynamic の剛体は mass が正である必要があります");
        }
    } else if (body.mass < 0.0) {
        return failure("mass は0以上である必要があります");
    }
    if (body.friction < 0.0 || body.friction > 1.0) {
        return failure("friction は0以上1以下である必要があります");
    }
    if (body.restitution < 0.0 || body.restitution > 1.0) {
        return failure("restitution は0以上1以下である必要があります");
    }

    const ShapeDesc& shape = body.shape;
    switch (shape.kind) {
    case ShapeKind::kSphere:
        if (!is_finite(shape.radius) || shape.radius <= 0.0) {
            return failure("sphere の radius は有限かつ正である必要があります");
        }
        break;
    case ShapeKind::kCapsule:
        if (!is_finite(shape.radius) || shape.radius <= 0.0) {
            return failure("capsule の radius は有限かつ正である必要があります");
        }
        if (!is_finite(shape.half_height) || shape.half_height < 0.0) {
            return failure("capsule の half_height は有限かつ0以上である必要があります");
        }
        break;
    case ShapeKind::kBox:
        if (!is_finite(shape.half_extents) || shape.half_extents.x <= 0.0 || shape.half_extents.y <= 0.0 ||
            shape.half_extents.z <= 0.0) {
            return failure("box の half_extents は各成分が有限かつ正である必要があります");
        }
        break;
    }
    return success();
}

/* { "責務": "シーン全体（実行条件と剛体の集まり）を検査する", "処理": ["validate_config で実行条件を確認する", "剛体数が kV0MaxBodies 以下であることを確認する", "id が重複しないことを確認する", "各剛体を validate_body で確認する"], "引数": { "config": "実行条件", "bodies": "剛体の一覧" }, "戻り値": { "result": "検査結果" }, "副作用": {}, "エラー": { "予算超過": "剛体数が kV0MaxBodies を超える", "重複": "同じ id の剛体がある" }, "補足": ["剛体が0個のシーンは有効とする"] } */
ValidationResult validate_scene(const PhysicsWorldConfig& config, const std::vector<PhysicsBodyDesc>& bodies) {
    const ValidationResult config_result = validate_config(config);
    if (!config_result.ok) {
        return config_result;
    }
    // 剛体数は v0 の予算（kV0MaxBodies）以下に限る
    if (bodies.size() > kV0MaxBodies) {
        return failure("剛体数が v0 の上限 kV0MaxBodies を超えています");
    }
    std::unordered_set<std::uint32_t> seen_ids;
    seen_ids.reserve(bodies.size());
    for (const PhysicsBodyDesc& body : bodies) {
        if (!seen_ids.insert(body.id).second) {
            return failure("剛体の id が重複しています");
        }
        const ValidationResult body_result = validate_body(body);
        if (!body_result.ok) {
            return body_result;
        }
    }
    return success();
}

/* { "責務": "step の要求が step 予算を超えないかを検査する", "処理": ["requested_steps が 1 以上であることを確認する", "completed_steps と requested_steps の和を 64 bit で求める", "和が config.steps 以下であることを確認する"], "引数": { "config": "実行条件", "completed_steps": "既に進んだ step 数", "requested_steps": "今回進めたい step 数" }, "戻り値": { "result": "検査結果" }, "副作用": {}, "エラー": { "要求が0": "requested_steps が 0", "予算超過": "completed_steps と requested_steps の和が config.steps を超える" }, "補足": ["和の計算は 64 bit で行い、桁あふれで検査をすり抜けないようにする"] } */
ValidationResult validate_step_input(const PhysicsWorldConfig& config, std::uint32_t completed_steps,
                                     std::uint32_t requested_steps) {
    if (requested_steps == 0) {
        return failure("requested_steps は1以上である必要があります");
    }
    const std::uint64_t total =
        static_cast<std::uint64_t>(completed_steps) + static_cast<std::uint64_t>(requested_steps);
    if (total > static_cast<std::uint64_t>(config.steps)) {
        return failure("completed_steps と requested_steps の和が config.steps を超えています");
    }
    return success();
}

/* { "責務": "実行条件の決定論的ハッシュを返す", "処理": ["backend・gravity・fixed_dt・steps・seed を固定の順序で FNV-1a 64 bit に入れる"], "引数": { "config": "ハッシュ化する実行条件" }, "戻り値": { "hash": "実行条件のハッシュ値" }, "副作用": {}, "エラー": {}, "補足": ["整数は little-endian の8バイト、実数は bit 表現で入れるため、環境に依らず同じ値を目標とする"] } */
std::uint64_t config_hash(const PhysicsWorldConfig& config) {
    Fnv1a64 hasher;
    add_config(hasher, config);
    return hasher.value();
}

/* { "責務": "実行条件と剛体の初期状態から、シーンの決定論的ハッシュを返す", "処理": ["剛体を id の昇順に並べたコピーを作る", "実行条件、剛体数、剛体を固定の順序で取り込む"], "引数": { "config": "実行条件", "bodies": "剛体の一覧。入力の順序は結果に影響しない" }, "戻り値": { "hash": "シーンのハッシュ値" }, "副作用": {}, "エラー": {}, "補足": ["呼び出し前に validate_scene を使う。重複 id がある場合の結果は保証しない"] } */
std::uint64_t scene_hash(const PhysicsWorldConfig& config, const std::vector<PhysicsBodyDesc>& bodies) {
    // 入力の順序に依らないよう、id の昇順に並べたコピーを使う
    std::vector<PhysicsBodyDesc> sorted = bodies;
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const PhysicsBodyDesc& a, const PhysicsBodyDesc& b) { return a.id < b.id; });

    Fnv1a64 hasher;
    add_config(hasher, config);
    hasher.add_u64(static_cast<std::uint64_t>(sorted.size()));
    for (const PhysicsBodyDesc& body : sorted) {
        add_body(hasher, body);
    }
    return hasher.value();
}

} // namespace kadoka::physics
