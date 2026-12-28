#include "kadoka/physics/engine_backends.hpp"

#include <cstdio>
#include <numeric>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::physics;

// 失敗した検査の件数
int g_failures = 0;

/* {
  "責務": { "check": "条件が偽なら失敗として記録する" },
  "引数": {
    "condition": "検査する条件",
    "name": "検査の名前"
  },
  "戻り値": {}
} */
void check(const bool condition, const std::string& name) {
    if (!condition) {
        ++g_failures;
        std::printf("FAIL: %s\n", name.c_str());
    }
}

/* {
  "責務": { "check_engine": "固定刻みと seed の再現、捕獲の保存則、障害物を含む実行、入力検査を確かめる" },
  "引数": {
    "name": "engine の名前"
  },
  "戻り値": {}
} */
template <typename Backend> void check_engine(const std::string& name) {
    PhysicsWorldSpec spec;
    spec.targets = {{1, 0.25, 0.5, 0.08}, {2, 0.75, 0.5, 0.08}};
    spec.obstacles = {{0.5, 0.5, 0.05}};
    spec.body_count = 64;
    PhysicsBudget budget;
    budget.max_steps = 300;
    budget.seed = 7;

    Backend backend;
    bool logic_error = false;
    try {
        backend.run(budget);
    } catch (const std::logic_error&) {
        logic_error = true;
    }
    check(logic_error, name + ": reset 前の run を拒否");
    backend.reset(spec, budget.seed);
    const PhysicsObservation first = backend.run(budget);
    const PhysicsObservation again = backend.run(budget);
    Backend other;
    other.reset(spec, budget.seed);
    check(first.state_hash == again.state_hash, name + ": 再実行が一致");
    check(first.state_hash == other.run(budget).state_hash, name + ": 別の instance が一致");
    const std::uint32_t captured = std::accumulate(first.occupancy.begin(), first.occupancy.end(), 0U);
    check(captured > 0 && captured <= spec.body_count, name + ": 捕獲数が範囲内");
    for (std::size_t i = 0; i < spec.targets.size(); ++i) {
        check(first.move_mass[i] == static_cast<double>(first.occupancy[i]), name + ": 質量は捕獲数と一致");
    }
    budget.seed = 8;
    backend.reset(spec, budget.seed);
    check(backend.run(budget).state_hash != first.state_hash, name + ": seed で結果が変わる");
}

} // namespace

/* {
  "責務": { "main": "Box2D と Chipmunk2D の backend を検証する（Issue #383）" },
  "引数": {},
  "戻り値": { "exit_code": "失敗が無ければ0、あれば1" }
} */
int main() {
    check_engine<Box2DBackend>("box2d");
    check_engine<ChipmunkBackend>("chipmunk");
    return g_failures == 0 ? 0 : 1;
}
