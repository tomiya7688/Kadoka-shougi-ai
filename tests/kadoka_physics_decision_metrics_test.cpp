#include "kadoka/physics/physics_decision_metrics.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::physics::choose_move_index;
using kadoka::physics::direct_agreement;
using kadoka::physics::kNoDecision;
using kadoka::physics::physics_contribution;
using kadoka::physics::PhysicsObservation;
using kadoka::physics::seed_sensitivity;

/* {
  "責務": { "require": "条件が偽なら失敗理由付きの例外を送出する（Release でも検査する）" },
  "処理": ["条件が偽なら runtime_error を送出する"],
  "引数": {
    "condition": "期待する条件",
    "message": "失敗理由"
  },
  "戻り値": {},
  "エラー": { "std::runtime_error": "条件が偽" }
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": { "make_observation": "穴ごとの質量と到達時刻だけを持つ結果を作る" },
  "処理": ["move_mass・arrival_time・他の配列の長さを揃えて返す"],
  "引数": {
    "mass": "穴ごとの捕獲質量",
    "arrival": "穴ごとの最初の捕獲時刻"
  },
  "戻り値": { "observation": "検査用の結果" }
} */
PhysicsObservation make_observation(const std::vector<double>& mass, const std::vector<double>& arrival) {
    PhysicsObservation observation;
    observation.move_mass = mass;
    observation.arrival_time = arrival;
    observation.collision_impulse.assign(mass.size(), 0.0);
    observation.occupancy.assign(mass.size(), 0);
    return observation;
}

void test_choose_move_index() {
    const double inf = std::numeric_limits<double>::infinity();

    // 最も質量が多い穴を選ぶ
    require(choose_move_index(make_observation({0.0, 2.0, 1.0}, {inf, 0.5, 0.1})) == 1, "最大質量の穴を選ぶこと");

    // 同じ質量なら先に到達した穴を選ぶ
    require(choose_move_index(make_observation({1.0, 1.0}, {0.4, 0.2})) == 1, "同質量では到達が早い方を選ぶこと");

    // 質量と到達時刻が同じなら添字の小さい方を選ぶ
    require(choose_move_index(make_observation({1.0, 1.0}, {0.2, 0.2})) == 0, "完全な同点では添字の小さい方を選ぶこと");

    // 捕獲が無ければ決められない
    require(choose_move_index(make_observation({0.0, 0.0}, {inf, inf})) == kNoDecision, "捕獲が無ければ決めないこと");

    // 長さの不一致と空は拒否する
    bool rejected = false;
    try {
        choose_move_index(make_observation({}, {}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "空の結果を拒否すること");
}

void test_seed_sensitivity() {
    require(std::abs(seed_sensitivity({3, 3, 3})) <= 1e-12, "全 seed が同じなら感度は0");
    require(std::abs(seed_sensitivity({0, 1, 2, 3}) - 0.75) <= 1e-12, "4 通りに割れたら 0.75");
    require(std::abs(seed_sensitivity({1, 1, 2, 2}) - 0.5) <= 1e-12, "半々なら 0.5");
    require(std::abs(seed_sensitivity({1, kNoDecision}) - 0.5) <= 1e-12, "kNoDecision も1つの値として数えること");

    bool rejected = false;
    try {
        seed_sensitivity({});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "空の決定列を拒否すること");
}

void test_agreement_and_contribution() {
    const std::vector<std::size_t> physics = {1, 2, 3};
    const std::vector<std::size_t> evaluator = {1, 2, 4};
    require(std::abs(direct_agreement(physics, evaluator) - 2.0 / 3.0) <= 1e-12, "一致率は 2/3");
    require(std::abs(physics_contribution(physics, evaluator) - 1.0 / 3.0) <= 1e-12, "物理の寄与は 1/3");

    // kNoDecision 同士は一致とみなさない
    require(std::abs(direct_agreement({kNoDecision}, {kNoDecision})) <= 1e-12, "kNoDecision 同士は一致しない");

    bool rejected = false;
    try {
        direct_agreement({1}, {1, 2});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "長さの違う決定列を拒否すること");
}

} // namespace

int main() {
    try {
        test_choose_move_index();
        test_seed_sensitivity();
        test_agreement_and_contribution();
    } catch (const std::exception& error) {
        std::cerr << "physics_decision_metrics_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "physics_decision_metrics_test passed\n";
    return 0;
}
