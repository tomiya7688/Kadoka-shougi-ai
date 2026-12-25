#include "kadoka/physics/physics_contract.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace {

using kadoka::physics::BodyMode;
using kadoka::physics::PhysicsBodyDesc;
using kadoka::physics::PhysicsWorldConfig;
using kadoka::physics::Quaternion;
using kadoka::physics::ShapeDesc;
using kadoka::physics::ShapeKind;
using kadoka::physics::ValidationResult;
using kadoka::physics::Vec3;

// 失敗件数を数える
int failures = 0;

/* { "責務": "条件が成り立つことを確認し、成り立たなければ失敗件数を増やす", "処理": ["条件が偽なら名前を標準出力へ出し、失敗件数を1増やす"], "引数": { "condition": "確認する条件", "name": "失敗時に表示する検査名" }, "戻り値": {}, "副作用": { "failures": "失敗時に件数を増やす" }, "エラー": {}, "補足": [] } */
void check(bool condition, const std::string& name) {
    if (!condition) {
        ++failures;
        std::cout << "FAILED: " << name << '\n';
    }
}

/* { "責務": "有効な実行条件の例を作る", "処理": ["#384 本文の例（fixed_dt 1/60、steps 120）を入れた条件を返す"], "引数": {}, "戻り値": { "config": "有効な実行条件" }, "副作用": {}, "エラー": {}, "補足": ["値は #384 本文の Fixed timestep の例に従う"] } */
PhysicsWorldConfig valid_config() {
    PhysicsWorldConfig config;
    config.gravity = Vec3{0.0, -9.8, 0.0}; // 標準重力の値（#384 本文に数値の記載なし）
    config.fixed_dt = 1.0 / 60.0;          // (#384)
    config.steps = 120;                    // (#384)
    config.seed = 7;
    return config;
}

/* { "責務": "有効な剛体の例を作る", "処理": ["球の dynamic 剛体を id 指定で作る"], "引数": { "id": "剛体の識別子" }, "戻り値": { "body": "有効な剛体" }, "副作用": {}, "エラー": {}, "補足": [] } */
PhysicsBodyDesc valid_body(std::uint32_t id) {
    PhysicsBodyDesc body;
    body.id = id;
    body.shape.kind = ShapeKind::kSphere;
    body.shape.radius = 0.5;
    body.position = Vec3{static_cast<double>(id), 1.0, 0.0};
    body.mass = 1.0;
    body.friction = 0.5;
    body.restitution = 0.2;
    body.mode = BodyMode::kDynamic;
    return body;
}

/* { "責務": "実行条件の検査を確認する", "処理": ["有効な値が通ることと、範囲外の値が拒否されることを確認する"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": [] } */
void test_config_validation() {
    check(kadoka::physics::validate_config(valid_config()).ok, "有効な条件が通る");

    PhysicsWorldConfig config = valid_config();
    config.fixed_dt = 0.0;
    check(!kadoka::physics::validate_config(config).ok, "fixed_dt 0 は拒否する");
    config.fixed_dt = -1.0 / 60.0;
    check(!kadoka::physics::validate_config(config).ok, "負の fixed_dt は拒否する");
    config.fixed_dt = std::numeric_limits<double>::quiet_NaN();
    check(!kadoka::physics::validate_config(config).ok, "NaN の fixed_dt は拒否する");
    config.fixed_dt = std::numeric_limits<double>::infinity();
    check(!kadoka::physics::validate_config(config).ok, "無限大の fixed_dt は拒否する");

    config = valid_config();
    config.steps = 0;
    check(!kadoka::physics::validate_config(config).ok, "steps 0 は拒否する");
    config.steps = kadoka::physics::kV0MaxSteps;
    check(kadoka::physics::validate_config(config).ok, "steps が上限ちょうどは通る");
    config.steps = kadoka::physics::kV0MaxSteps + 1;
    check(!kadoka::physics::validate_config(config).ok, "steps が上限を超えると拒否する");

    config = valid_config();
    config.gravity.y = std::numeric_limits<double>::quiet_NaN();
    check(!kadoka::physics::validate_config(config).ok, "NaN の重力は拒否する");
}

/* { "責務": "剛体の検査を確認する", "処理": ["有効な剛体が通ることと、各種の不正な値が拒否されることを確認する"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": [] } */
void test_body_validation() {
    check(kadoka::physics::validate_body(valid_body(1)).ok, "有効な剛体が通る");

    PhysicsBodyDesc body = valid_body(1);
    body.mass = 0.0;
    check(!kadoka::physics::validate_body(body).ok, "dynamic で質量0は拒否する");
    body.mode = BodyMode::kStatic;
    check(kadoka::physics::validate_body(body).ok, "static で質量0は通る");
    body.mass = -1.0;
    check(!kadoka::physics::validate_body(body).ok, "負の質量は拒否する");

    body = valid_body(1);
    body.friction = 1.5;
    check(!kadoka::physics::validate_body(body).ok, "摩擦1超は拒否する");
    body = valid_body(1);
    body.restitution = -0.1;
    check(!kadoka::physics::validate_body(body).ok, "負の反発は拒否する");

    body = valid_body(1);
    body.rotation = Quaternion{0.0, 0.0, 0.0, 0.0};
    check(!kadoka::physics::validate_body(body).ok, "ゼロ四元数は拒否する");

    body = valid_body(1);
    body.position.x = std::numeric_limits<double>::quiet_NaN();
    check(!kadoka::physics::validate_body(body).ok, "NaN の位置は拒否する");

    body = valid_body(1);
    body.shape.radius = 0.0;
    check(!kadoka::physics::validate_body(body).ok, "半径0の球は拒否する");

    body = valid_body(1);
    body.shape.kind = ShapeKind::kBox;
    body.shape.half_extents = Vec3{0.5, 0.5, 0.5};
    check(kadoka::physics::validate_body(body).ok, "有効な箱が通る");
    body.shape.half_extents.z = -0.5;
    check(!kadoka::physics::validate_body(body).ok, "負の寸法の箱は拒否する");

    body = valid_body(1);
    body.shape.kind = ShapeKind::kCapsule;
    body.shape.half_height = 0.0;
    check(kadoka::physics::validate_body(body).ok, "円筒部0のカプセルは通る");
    body.shape.half_height = -1.0;
    check(!kadoka::physics::validate_body(body).ok, "負の円筒部のカプセルは拒否する");
}

/* { "責務": "シーンの検査（剛体数の予算と id の重複）を確認する", "処理": ["剛体数の上限ちょうどは通り、超過は拒否されることを確認する", "重複 id と空のシーンを確認する"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": [] } */
void test_scene_validation() {
    const PhysicsWorldConfig config = valid_config();

    check(kadoka::physics::validate_scene(config, {}).ok, "剛体0個のシーンは有効");

    std::vector<PhysicsBodyDesc> bodies;
    for (std::uint32_t i = 0; i < kadoka::physics::kV0MaxBodies; ++i) {
        bodies.push_back(valid_body(i));
    }
    check(kadoka::physics::validate_scene(config, bodies).ok, "剛体数の上限ちょうどは通る");
    bodies.push_back(valid_body(kadoka::physics::kV0MaxBodies));
    check(!kadoka::physics::validate_scene(config, bodies).ok, "剛体数の上限超過は拒否する");

    std::vector<PhysicsBodyDesc> duplicated = {valid_body(3), valid_body(3)};
    check(!kadoka::physics::validate_scene(config, duplicated).ok, "重複 id は拒否する");

    std::vector<PhysicsBodyDesc> with_bad_body = {valid_body(1)};
    with_bad_body[0].mass = 0.0;
    check(!kadoka::physics::validate_scene(config, with_bad_body).ok, "不正な剛体を含むシーンは拒否する");

    PhysicsWorldConfig bad_config = config;
    bad_config.steps = 0;
    check(!kadoka::physics::validate_scene(bad_config, {valid_body(1)}).ok, "不正な条件のシーンは拒否する");
}

/* { "責務": "step 入力の予算検査を確認する", "処理": ["予算ちょうどは通り、超過と0要求は拒否されることを確認する", "桁あふれを起こす大きな値も拒否されることを確認する"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": [] } */
void test_step_input() {
    const PhysicsWorldConfig config = valid_config();
    check(kadoka::physics::validate_step_input(config, 0, 120).ok, "予算ちょうどの step は通る");
    check(!kadoka::physics::validate_step_input(config, 0, 121).ok, "予算超過の step は拒否する");
    check(!kadoka::physics::validate_step_input(config, 1, 120).ok, "進行済みを含めて超過すると拒否する");
    check(kadoka::physics::validate_step_input(config, 119, 1).ok, "残り1 step は通る");
    check(!kadoka::physics::validate_step_input(config, 0, 0).ok, "0 step の要求は拒否する");
    check(!kadoka::physics::validate_step_input(config, 4294967295U, 4294967295U).ok, "大きな値の和も拒否する");
}

/* { "責務": "設定ハッシュの決定性と感度を確認する", "処理": ["同じ条件は同じ値になることを確認する", "-0.0 と 0.0 が同じ値になることを確認する", "seed・fixed_dt・backend の変化で値が変わることを確認する"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": [] } */
void test_config_hash() {
    const PhysicsWorldConfig config = valid_config();
    check(kadoka::physics::config_hash(config) == kadoka::physics::config_hash(valid_config()),
          "同じ条件は同じハッシュになる");

    PhysicsWorldConfig negative_zero = config;
    negative_zero.gravity.x = -0.0;
    PhysicsWorldConfig positive_zero = config;
    positive_zero.gravity.x = 0.0;
    check(kadoka::physics::config_hash(negative_zero) == kadoka::physics::config_hash(positive_zero),
          "-0.0 と 0.0 は同じハッシュになる");

    PhysicsWorldConfig other_seed = config;
    other_seed.seed = 8;
    check(kadoka::physics::config_hash(other_seed) != kadoka::physics::config_hash(config),
          "seed の変化でハッシュが変わる");

    PhysicsWorldConfig other_dt = config;
    other_dt.fixed_dt = 1.0 / 120.0;
    check(kadoka::physics::config_hash(other_dt) != kadoka::physics::config_hash(config),
          "fixed_dt の変化でハッシュが変わる");

    PhysicsWorldConfig other_backend = config;
    other_backend.backend = kadoka::physics::PhysicsBackend::kJolt;
    check(kadoka::physics::config_hash(other_backend) != kadoka::physics::config_hash(config),
          "backend の変化でハッシュが変わる");

    // 書式の変化を検出するための固定値（FNV-1a 64 bit と設定の書式を変えたら更新する）
    check(kadoka::physics::config_hash(config) == 0xf48567ef50a8086aULL, "設定ハッシュの書式が既知の値と一致する");
}

/* { "責務": "シーンハッシュの順序非依存性と感度を確認する", "処理": ["剛体の入力順を入れ替えても同じ値になることを確認する", "位置・seed の変化で値が変わることを確認する", "入力の検査（剛体0個）を確認する"], "引数": {}, "戻り値": {}, "副作用": {}, "エラー": {}, "補足": ["設定ハッシュの既知の値は test_config_hash で検査する"] } */
void test_scene_hash() {
    const PhysicsWorldConfig config = valid_config();
    const std::vector<PhysicsBodyDesc> ordered = {valid_body(1), valid_body(2), valid_body(3)};
    const std::vector<PhysicsBodyDesc> shuffled = {valid_body(3), valid_body(1), valid_body(2)};
    const std::uint64_t hash = kadoka::physics::scene_hash(config, ordered);

    check(hash == kadoka::physics::scene_hash(config, shuffled), "入力順を変えても同じハッシュになる");
    check(hash == kadoka::physics::scene_hash(config, ordered), "同じ入力は同じハッシュになる");

    std::vector<PhysicsBodyDesc> moved = ordered;
    moved[1].position.x += 0.25;
    check(kadoka::physics::scene_hash(config, moved) != hash, "位置の変化でハッシュが変わる");

    PhysicsWorldConfig other_seed = config;
    other_seed.seed = 99;
    check(kadoka::physics::scene_hash(other_seed, ordered) != hash, "seed の変化でシーンハッシュが変わる");

    check(kadoka::physics::scene_hash(config, {}) != hash, "剛体の有無でハッシュが変わる");
}

} // namespace

/* { "責務": "物理 backend 契約のテストを実行し、失敗件数を終了コードとして返す", "処理": ["各検査関数を順に実行する", "失敗件数を表示し、0なら成功として終了する"], "引数": {}, "戻り値": { "exit_code": "失敗件数が0なら0、それ以外は1" }, "副作用": { "標準出力": "失敗した検査名と結果を表示する" }, "エラー": {}, "補足": [] } */
int main() {
    test_config_validation();
    test_body_validation();
    test_scene_validation();
    test_step_input();
    test_config_hash();
    test_scene_hash();
    if (failures != 0) {
        std::cout << failures << " checks failed\n";
        return 1;
    }
    std::cout << "physics backend contract tests passed\n";
    return 0;
}
