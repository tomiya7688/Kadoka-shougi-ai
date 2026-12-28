#include "kadoka/physics/physics_ai.hpp"
#include "kadoka/physics/physics_decision_metrics.hpp"
#include "kadoka/physics/physics_trace.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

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
  "責務": { "rejects": "関数が std::invalid_argument を投げるかを返す" },
  "引数": { "call": "実行する関数" },
  "戻り値": { "rejected": "投げたら true" }
} */
template <typename Call> bool rejects(Call call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* {
  "責務": { "make_moves": "魅力度の異なる合法手の一覧を作る" },
  "引数": { "count": "件数" },
  "戻り値": { "moves": "move_id が100からの合法手" }
} */
std::vector<MoveFeature> make_moves(const std::uint32_t count) {
    std::vector<MoveFeature> moves;
    for (std::uint32_t i = 0; i < count; ++i) {
        moves.push_back(MoveFeature{100 + i, static_cast<double>(i % 5) / 4.0});
    }
    return moves;
}

/* {
  "責務": { "check_encoder": "1つの encoder の再現性、入力順への非依存、合法手の返却、入力検査を確かめる" },
  "引数": {
    "encoder": "検査対象",
    "name": "検査の名前"
  },
  "戻り値": {}
} */
void check_encoder(const PhysicsWorldEncoder& encoder, const std::string& name) {
    PointMassBackend backend;
    PhysicsBudget budget;
    budget.max_steps = 300;
    int decided = 0;
    std::vector<std::uint32_t> chosen;
    for (std::uint64_t seed = 0; seed < 16; ++seed) {
        budget.seed = seed;
        std::vector<MoveFeature> moves = make_moves(8);
        const PhysicsDecision first = decide_move(encoder, backend, moves, budget);
        std::reverse(moves.begin(), moves.end());
        const PhysicsDecision second = decide_move(encoder, backend, moves, budget);
        check(first.move_id == second.move_id && first.observation.state_hash == second.observation.state_hash,
              name + ": 入力順に依らず再現する");
        if (first.move_id) {
            ++decided;
            chosen.push_back(*first.move_id);
            check(*first.move_id >= 100 && *first.move_id < 108, name + ": 合法手を返す");
        }
    }
    check(decided > 0, name + ": 決定できる seed がある");
    std::sort(chosen.begin(), chosen.end());
    check(std::unique(chosen.begin(), chosen.end()) - chosen.begin() > 1, name + ": seed で決定が変わる");
    budget.seed = 1;
    check(decide_move(encoder, backend, make_moves(64), budget).world.targets.size() == 64, name + ": 64手を扱う");
    check(decide_move(encoder, backend, make_moves(1), budget).world.targets.size() == 1, name + ": 1手を扱う");
    check(rejects([&] { encoder.encode({}, 0); }), name + ": 空を拒否");
    check(rejects([&] { encoder.encode(make_moves(65), 0); }), name + ": 65手を拒否");
    check(rejects([&] { encoder.encode({{1, 0.5}, {1, 0.5}}, 0); }), name + ": 重複を拒否");
    check(rejects([&] { encoder.encode({{1, 1.5}}, 0); }), name + ": 範囲外の appeal を拒否");
}

} // namespace

/* {
  "責務": { "main": "アリの巣 adapter・玉転がし試作・傾斜と障害物・trace を検証する（Issue #383）" },
  "引数": {},
  "戻り値": { "exit_code": "失敗が無ければ0、あれば1" }
} */
int main() {
    check_encoder(AntNestEncoder{}, "ant");
    check_encoder(BallRollingEncoder{}, "ball");

    PhysicsObservation observation;
    observation.move_mass = {0.0, 1.0, 2.0, 3.0};
    observation.arrival_time = {0.1, 0.5, 0.2, 0.2};
    check(choose_first_arrival(observation) == 3, "最初の到達は時刻、次に質量で選ぶ");
    observation.move_mass = {0.0, 0.0, 0.0, 0.0};
    check(choose_first_arrival(observation) == kNoDecision, "捕獲が無ければ決定なし");

    // 障害物を置いた世界では、物体が障害物の内側に残らない
    PhysicsWorldSpec spec;
    spec.targets = {{1, 0.9, 0.5, 0.01}};
    spec.body_count = 16;
    spec.gravity_x = 0.5;
    spec.obstacles = {{0.5, 0.5, 0.1}};
    PhysicsBudget budget;
    budget.seed = 3;
    const PhysicsTrace trace = trace_point_mass(spec, budget, 10);
    for (const PhysicsFrame& frame : trace.frames) {
        for (const PhysicsBody& body : frame.bodies) {
            check(frame.step == 0 || !body.active || std::hypot(body.x - 0.5, body.y - 0.5) > 0.1,
                  "物体は障害物の外にいる");
        }
    }
    PointMassBackend backend;
    backend.reset(spec, budget.seed);
    check(backend.run(budget).state_hash == trace.observation.state_hash, "trace は backend の結果と一致する");
    check(trace.frames.front().step == 0 && trace.frames.back().step == trace.observation.steps,
          "trace は初期と最終を含む");
    const std::string json = to_json(trace);
    check(json.starts_with("{\"schema_version\":1,") && json.back() == '}' && json.find("inf") == std::string::npos,
          "JSON は版を持ち、無限大を含まない");
    check(rejects([&] { trace_point_mass(spec, budget, 0); }), "stride 0 を拒否");
    spec.obstacles = {{2.0, 0.5, 0.1}};
    check(rejects([&] { backend.reset(spec, 0); }), "世界の外の障害物を拒否");
    spec.obstacles.clear();
    spec.spawn_scale = 0.0;
    check(rejects([&] { backend.reset(spec, 0); }), "spawn_scale 0 を拒否");

    return g_failures == 0 ? 0 : 1;
}
