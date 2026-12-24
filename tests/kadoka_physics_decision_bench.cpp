#include "kadoka/physics/physics_decision.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <new>
#include <vector>

// 計測中に行われた動的確保の回数。global operator new が加算する
std::uint64_t g_allocation_count = 0;

/* {
  "責務": { "operator new": "計測中の動的確保の回数を数えたうえで、通常の確保を行う" },
  "処理": [
    "確保の回数を1つ増やす",
    "std::malloc で領域を確保し、失敗時は std::bad_alloc を投げる"
  ],
  "引数": { "size": "確保するバイト数" },
  "戻り値": { "pointer": "確保した領域の先頭" },
  "エラー": { "std::bad_alloc": "確保に失敗した" },
  "補足": ["計測用の実行ファイルだけで有効。ライブラリや CTest の合否判定には影響しない"]
} */
void* operator new(std::size_t size) {
    ++g_allocation_count;
    if (void* pointer = std::malloc(size == 0 ? 1 : size)) {
        return pointer;
    }
    throw std::bad_alloc{};
}

/* {
  "責務": { "operator delete": "operator new で確保した領域を解放する" },
  "処理": ["std::free で領域を解放する"],
  "引数": { "pointer": "解放する領域の先頭（nullptr 可）" },
  "戻り値": {},
  "補足": ["サイズ付きの版も同じ解放を行う"]
} */
void operator delete(void* pointer) noexcept {
    std::free(pointer);
}

/* {
  "責務": { "operator delete": "サイズ付きの削除を通常の解放へ委ねる" },
  "処理": ["operator delete(void*) と同じ解放を行う"],
  "引数": {
    "pointer": "解放する領域の先頭（nullptr 可）",
    "size": "確保時のバイト数（使わない）"
  },
  "戻り値": {}
} */
void operator delete(void* pointer, std::size_t) noexcept {
    std::free(pointer);
}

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
  "責務": { "Measurement": "1組み合わせの計測結果を保持する" },
  "フィールド": {
    "best_reset_us": "reset の所要時間の最小値（マイクロ秒）",
    "best_run_us": "run の所要時間の最小値（マイクロ秒）",
    "allocations": "最後の繰り返し（再利用後）の reset と run の動的確保の回数",
    "observation": "最後の run の結果"
  }
} */
struct Measurement {
    double best_reset_us = std::numeric_limits<double>::infinity();
    double best_run_us = std::numeric_limits<double>::infinity();
    std::uint64_t allocations = 0;
    PhysicsObservation observation;
};

/* {
  "責務": { "measure_one": "1組み合わせについて reset と run を繰り返し、それぞれの最小の所要時間と確保回数を返す" },
  "処理": [
    "同じ PointMassBackend を reset で作り直しながら run を kRepeats 回行う",
    "reset と run の所要時間をそれぞれ測り、最小値を残す",
    "最後の繰り返しの動的確保の回数を残す（容量の再利用後の値）"
  ],
  "引数": {
    "target_count": "穴の数",
    "body_count": "物体の数",
    "steps": "max_steps"
  },
  "戻り値": "Measurement（最小の所要時間、確保回数、最後の run の結果）",
  "エラー": { "std::invalid_argument": "世界または上限が不正" }
} */
Measurement measure_one(const std::uint32_t target_count, const std::uint32_t body_count, const std::uint32_t steps) {
    Measurement result;
    PointMassBackend backend;
    const PhysicsWorldSpec spec = make_spec(target_count, body_count);
    PhysicsBudget budget;
    budget.max_steps = steps;
    budget.max_bodies = 512; // #383 benchmark の最大物体数
    budget.seed = 1;
    for (int r = 0; r < kRepeats; ++r) {
        const std::uint64_t allocations_before = g_allocation_count;
        const auto start = std::chrono::steady_clock::now();
        backend.reset(spec, budget.seed);
        const auto after_reset = std::chrono::steady_clock::now();
        result.observation = backend.run(budget);
        const auto stop = std::chrono::steady_clock::now();
        result.allocations = g_allocation_count - allocations_before;
        const double reset_us = std::chrono::duration<double, std::micro>(after_reset - start).count();
        const double run_us = std::chrono::duration<double, std::micro>(stop - after_reset).count();
        if (reset_us < result.best_reset_us) {
            result.best_reset_us = reset_us;
        }
        if (run_us < result.best_run_us) {
            result.best_run_us = run_us;
        }
    }
    return result;
}

} // namespace

/* {
  "責務": { "main": "Issue #383 の benchmark 範囲（穴 8/16/32/64、物体 32/128/512、ステップ 30/60/120/300）で PointMassBackend の reset と run の時間・確保回数を表で出力する" },
  "処理": [
    "全組み合わせを順に計測する",
    "1組ごとに 穴数・物体数・上限ステップ・実際のステップ・reset と run の最小マイクロ秒・確保回数・状態ハッシュを1行で出力する"
  ],
  "引数": {},
  "戻り値": { "exit_code": "常に0。計測結果は標準出力に出す（合否の判定はしない）" },
  "補足": ["この実行ファイルは計測用であり、CTest の合否には使わない", "状態ハッシュは再実行の再現性の確認（replay hash）に使う"]
} */
int main() {
    std::printf("targets bodies max_steps steps us_per_reset us_per_run allocations state_hash\n");
    for (const std::uint32_t targets : kTargetCounts) {
        for (const std::uint32_t bodies : kBodyCounts) {
            for (const std::uint32_t steps : kStepCounts) {
                const Measurement m = measure_one(targets, bodies, steps);
                std::printf("%u %u %u %llu %.1f %.1f %llu %016llx\n", targets, bodies, steps,
                            static_cast<unsigned long long>(m.observation.steps), m.best_reset_us, m.best_run_us,
                            static_cast<unsigned long long>(m.allocations),
                            static_cast<unsigned long long>(m.observation.state_hash));
            }
        }
    }
    return 0;
}
