#include "kadoka/physics/physics_decision.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

namespace {

using kadoka::physics::PhysicsBudget;
using kadoka::physics::PhysicsObservation;
using kadoka::physics::PhysicsTarget;
using kadoka::physics::PhysicsWorldSpec;
using kadoka::physics::PointMassBackend;

// 計測に使う合法手数（穴の数）の並び。Issue #383 の benchmark 範囲
constexpr std::array<std::uint32_t, 4> kTargetCounts{8, 16, 32, 64};
// 計測に使う物体数の並び。Issue #383 の benchmark 範囲
constexpr std::array<std::uint32_t, 3> kBodyCounts{32, 128, 512};
// 計測に使うステップ数の並び。Issue #383 の benchmark 範囲
constexpr std::array<std::uint32_t, 4> kStepCounts{30, 60, 120, 300};
// 1つの組み合わせを計測する繰り返し数。最小値を採用して揺れを減らす
constexpr int kRepeats = 5; // 計測の繰り返し数（Issue #383 の benchmark 用。仮の値ではなく計測手順の既定）

/* {
  "責務": { "make_spec": "穴の数と物体数を指定して、計測用の世界の定義を作る" },
  "処理": [
    "穴を上下2段に等間隔で並べ、move_id を添字にする",
    "物体数と既定の物理量を設定する"
  ],
  "引数": {
    "target_count": "穴の数",
    "body_count": "物体の数"
  },
  "戻り値": { "spec": "計測用の世界の定義" }
} */
PhysicsWorldSpec make_spec(const std::uint32_t target_count, const std::uint32_t body_count) {
    PhysicsWorldSpec spec;
    spec.targets.reserve(target_count);
    for (std::uint32_t i = 0; i < target_count; ++i) {
        const double x = (static_cast<double>(i / 2) + 0.5) / static_cast<double>((target_count + 1) / 2);
        const double y = (i % 2 == 0) ? 0.2 : 0.8;
        spec.targets.push_back(PhysicsTarget{i, x, y, 0.05});
    }
    spec.body_count = body_count;
    return spec;
}

/* {
  "責務": { "measure_one": "1組み合わせについて reset と run を繰り返し、最小の所要時間をマイクロ秒で返す" },
  "処理": [
    "同じ PointMassBackend を reset で作り直しながら run を kRepeats 回行う",
    "各回の所要時間を測り、最小値と最後の結果を返す"
  ],
  "引数": {
    "target_count": "穴の数",
    "body_count": "物体の数",
    "steps": "max_steps"
  },
  "戻り値": {
    "best_us": "reset と run の所要時間の最小値（マイクロ秒）",
    "observation": "最後の run の結果"
  },
  "エラー": { "std::invalid_argument": "世界または上限が不正" }
} */
struct Measurement {
    double best_us = std::numeric_limits<double>::infinity();
    PhysicsObservation observation;
};

Measurement measure_one(const std::uint32_t target_count, const std::uint32_t body_count, const std::uint32_t steps) {
    Measurement result;
    PointMassBackend backend;
    const PhysicsWorldSpec spec = make_spec(target_count, body_count);
    PhysicsBudget budget;
    budget.max_steps = steps;
    budget.max_bodies = 512; // #383 benchmark の最大物体数
    budget.seed = 1;
    for (int r = 0; r < kRepeats; ++r) {
        const auto start = std::chrono::steady_clock::now();
        backend.reset(spec, budget.seed);
        result.observation = backend.run(budget);
        const auto stop = std::chrono::steady_clock::now();
        const double us = std::chrono::duration<double, std::micro>(stop - start).count();
        if (us < result.best_us) {
            result.best_us = us;
        }
    }
    return result;
}

} // namespace

/* {
  "責務": { "main": "Issue #383 の benchmark 範囲（穴 8/16/32/64、物体 32/128/512、ステップ 30/60/120/300）で PointMassBackend の reset と run の時間を表で出力する" },
  "処理": [
    "全組み合わせを順に計測する",
    "1組ごとに 穴数・物体数・上限ステップ・実際のステップ・最小のマイクロ秒・状態ハッシュを1行で出力する"
  ],
  "引数": {},
  "戻り値": { "exit_code": "常に0。計測結果は標準出力に出す（合否の判定はしない）" },
  "補足": ["この実行ファイルは計測用であり、CTest の合否には使わない"]
} */
int main() {
    std::printf("targets bodies max_steps steps us_per_reset_run state_hash\n");
    for (const std::uint32_t targets : kTargetCounts) {
        for (const std::uint32_t bodies : kBodyCounts) {
            for (const std::uint32_t steps : kStepCounts) {
                const Measurement m = measure_one(targets, bodies, steps);
                std::printf("%u %u %u %llu %.1f %016llx\n", targets, bodies, steps,
                            static_cast<unsigned long long>(m.observation.steps), m.best_us,
                            static_cast<unsigned long long>(m.observation.state_hash));
            }
        }
    }
    return 0;
}
