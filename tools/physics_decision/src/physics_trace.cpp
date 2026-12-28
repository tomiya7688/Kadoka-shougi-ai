#include "kadoka/physics/physics_trace.hpp"

#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace kadoka::physics {

namespace {

/* {
  "責務": { "write_array": "配列を JSON の配列として書き出す" },
  "処理": ["要素ごとに write を呼び、カンマで区切る"],
  "引数": {
    "out": "出力先",
    "values": "要素の列",
    "write": "1要素を書き出す関数"
  },
  "戻り値": {}
} */
template <typename Values, typename Write> void write_array(std::ostream& out, const Values& values, Write write) {
    out << '[';
    bool first = true;
    for (const auto& value : values) {
        if (!first) {
            out << ',';
        }
        first = false;
        write(value);
    }
    out << ']';
}

} // namespace

PhysicsTrace trace_point_mass(const PhysicsWorldSpec& spec, const PhysicsBudget& budget, const std::uint32_t stride) {
    if (stride == 0) {
        throw std::invalid_argument("stride は 1 以上である必要があります");
    }
    validate_budget(budget, spec.body_count);
    PointMassWorld world;
    world.reset(spec, budget.seed);
    PhysicsTrace trace;
    trace.world = spec;
    trace.seed = budget.seed;
    trace.frames.push_back(PhysicsFrame{0, world.bodies()});
    for (std::uint32_t s = 0; s < budget.max_steps && !world.all_absorbed(); ++s) {
        world.step(budget.fixed_dt);
        if (world.steps() % stride == 0) {
            trace.frames.push_back(PhysicsFrame{world.steps(), world.bodies()});
        }
    }
    if (trace.frames.back().step != world.steps()) {
        trace.frames.push_back(PhysicsFrame{world.steps(), world.bodies()});
    }
    trace.observation = world.observation();
    return trace;
}

std::string to_json(const PhysicsTrace& trace) {
    std::ostringstream out;
    out << std::setprecision(std::numeric_limits<double>::max_digits10);
    out << "{\"schema_version\":1,\"seed\":\"" << trace.seed << "\",\"width\":" << trace.world.width
        << ",\"height\":" << trace.world.height << ",\"targets\":";
    write_array(out, trace.world.targets, [&out](const PhysicsTarget& t) {
        out << "{\"move_id\":" << t.move_id << ",\"x\":" << t.x << ",\"y\":" << t.y << ",\"r\":" << t.capture_radius
            << '}';
    });
    out << ",\"obstacles\":";
    write_array(out, trace.world.obstacles, [&out](const PhysicsObstacle& o) {
        out << "{\"x\":" << o.x << ",\"y\":" << o.y << ",\"r\":" << o.radius << '}';
    });
    out << ",\"frames\":";
    write_array(out, trace.frames, [&out](const PhysicsFrame& frame) {
        out << "{\"step\":" << frame.step << ",\"bodies\":";
        write_array(out, frame.bodies, [&out](const PhysicsBody& b) {
            out << '[' << b.x << ',' << b.y << ',' << (b.active ? 1 : 0) << ']';
        });
        out << '}';
    });
    out << ",\"occupancy\":";
    write_array(out, trace.observation.occupancy, [&out](const std::uint32_t v) { out << v; });
    out << ",\"arrival_time\":";
    write_array(out, trace.observation.arrival_time, [&out](const double v) {
        if (std::isfinite(v)) {
            out << v;
        } else {
            out << "null";
        }
    });
    out << ",\"steps\":" << trace.observation.steps << ",\"state_hash\":\"" << trace.observation.state_hash << "\"}";
    return out.str();
}

} // namespace kadoka::physics
