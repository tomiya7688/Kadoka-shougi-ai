#undef NDEBUG
#include "kadoka/deep_cfr/reservoir_sampler.hpp"

#include <cassert>
#include <cmath>
#include <cstddef>
#include <random>
#include <stdexcept>
#include <vector>

using namespace kadoka::deep_cfr;

namespace {

// {
//   責務: [test_capacity_zero_throws: 容量0の指定が例外になることを検証する],
//   引数: [],
//   戻り値: [なし]
// }
void test_capacity_zero_throws() {
    bool thrown = false;
    try {
        ReservoirSampler<int> sampler(0);
        (void)sampler;
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);
}

// {
//   責務: [test_keeps_all_while_under_capacity: 容量未満の間は届いた順に全て保持することを検証する],
//   引数: [],
//   戻り値: [なし]
// }
void test_keeps_all_while_under_capacity() {
    std::mt19937_64 rng(7);
    ReservoirSampler<int> sampler(5);
    for (int value = 0; value < 3; ++value) {
        sampler.offer(value, rng);
    }
    assert(sampler.items().size() == 3);
    assert(sampler.seen_count() == 3);
    assert(sampler.items()[0] == 0);
    assert(sampler.items()[1] == 1);
    assert(sampler.items()[2] == 2);
}

// {
//   責務: [test_size_is_capped_at_capacity: 容量を超えても標本数が容量のままで、届いた数が正しく数えられることを検証する],
//   引数: [],
//   戻り値: [なし]
// }
void test_size_is_capped_at_capacity() {
    std::mt19937_64 rng(11);
    ReservoirSampler<int> sampler(3);
    for (int value = 0; value < 1000; ++value) {
        sampler.offer(value, rng);
    }
    assert(sampler.items().size() == 3);
    assert(sampler.seen_count() == 1000);
    assert(sampler.capacity() == 3);
    for (int item : sampler.items()) {
        assert(item >= 0 && item < 1000);
    }
}

// {
//   責務: [test_selection_is_uniform: 容量1で4要素を届けたとき、各要素が約1/4の確率で残ることを検証する],
//   引数: [],
//   戻り値: [なし]
// }
void test_selection_is_uniform() {
    constexpr int trials = 40000;
    constexpr double tolerance = 0.02;
    std::mt19937_64 rng(2026);
    std::vector<int> kept_counts(4, 0);
    for (int trial = 0; trial < trials; ++trial) {
        ReservoirSampler<int> sampler(1);
        for (int value = 0; value < 4; ++value) {
            sampler.offer(value, rng);
        }
        ++kept_counts[static_cast<std::size_t>(sampler.items()[0])];
    }
    for (int count : kept_counts) {
        const double frequency = static_cast<double>(count) / trials;
        assert(std::fabs(frequency - 0.25) <= tolerance);
    }
}

// {
//   責務: [test_same_seed_is_reproducible: 同じシードなら同じ標本になることを検証する],
//   引数: [],
//   戻り値: [なし]
// }
void test_same_seed_is_reproducible() {
    std::mt19937_64 first_rng(99);
    std::mt19937_64 second_rng(99);
    ReservoirSampler<int> first(4);
    ReservoirSampler<int> second(4);
    for (int value = 0; value < 200; ++value) {
        first.offer(value, first_rng);
        second.offer(value, second_rng);
    }
    assert(first.items() == second.items());
}

} // namespace

int main() {
    test_capacity_zero_throws();
    test_keeps_all_while_under_capacity();
    test_size_is_capped_at_capacity();
    test_selection_is_uniform();
    test_same_seed_is_reproducible();
    return 0;
}
