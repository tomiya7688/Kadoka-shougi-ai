#include "kadoka/nfsp/anticipatory.hpp"
#include "kadoka/nfsp/average_policy.hpp"
#include "kadoka/nfsp/reservoir.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::nfsp::AveragePolicy;
using kadoka::nfsp::BehaviorSource;
using kadoka::nfsp::choose_behavior_source;
using kadoka::nfsp::mix_policies;
using kadoka::nfsp::ReservoirBuffer;

/* {
  "責務": {
    "require": "Release でも回帰条件を評価し、失敗理由を報告する"
  },
  "処理": [
    "条件が偽なら例外を送出する"
  ],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "条件が偽なら std::runtime_error"
  ]
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {
    "near": "2つの実数が許容誤差内で等しいかを確かめる"
  },
  "処理": [
    "差の絶対値が許容誤差以下かを返す"
  ],
  "引数": {
    "a": "比較する値",
    "b": "比較する値",
    "tolerance": "許容誤差"
  },
  "戻り値": {
    "near": "誤差内なら true"
  },
  "副作用": [],
  "エラー": []
} */
bool near(const double a, const double b, const double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/* {
  "責務": {
    "test_reservoir_keeps_all_below_capacity": "容量未満の間は全要素を保持することを検証する"
  },
  "処理": [
    "3件を容量5へ追加し、全件保持と総件数を確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待と異なる時は std::runtime_error"
  ]
} */
void test_reservoir_keeps_all_below_capacity() {
    ReservoirBuffer<int> buffer(5, 1);
    buffer.add(10);
    buffer.add(20);
    buffer.add(30);
    require(buffer.size() == 3, "reservoir below capacity must keep every item");
    require(buffer.seen_count() == 3, "seen count must count every add");
    require(buffer.items().size() == 3, "items must match size");
}

/* {
  "責務": {
    "test_reservoir_respects_capacity": "容量を超えても保持件数が容量に収まり、総件数は増え続けることを検証する"
  },
  "処理": [
    "1000件を容量4へ追加し、保持件数と総件数を確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待と異なる時は std::runtime_error"
  ]
} */
void test_reservoir_respects_capacity() {
    ReservoirBuffer<int> buffer(4, 7);
    for (int i = 0; i < 1000; ++i)
        buffer.add(i);
    require(buffer.size() == 4, "reservoir must hold exactly capacity items");
    require(buffer.seen_count() == 1000, "seen count must reach 1000");
    require(buffer.capacity() == 4, "capacity must be kept");
}

/* {
  "責務": {
    "test_reservoir_inclusion_is_uniform": "各要素の保持確率が capacity / n に近いことを、種を変えた多数試行で検証する"
  },
  "処理": [
    "10件を容量3へ入れる試行を種を変えて20000回行う",
    "各要素が保持された割合が 0.3 に近いかを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待と異なる時は std::runtime_error"
  ]
} */
void test_reservoir_inclusion_is_uniform() {
    constexpr int kTrials = 20000;
    constexpr int kItems = 10;
    constexpr std::size_t kCapacity = 3;
    std::vector<int> kept(kItems, 0);
    for (int trial = 0; trial < kTrials; ++trial) {
        ReservoirBuffer<int> buffer(kCapacity, static_cast<std::uint64_t>(trial) + 1);
        for (int i = 0; i < kItems; ++i)
            buffer.add(i);
        for (const int item : buffer.items())
            ++kept[static_cast<std::size_t>(item)];
    }
    const double expected = static_cast<double>(kCapacity) / kItems;
    for (int i = 0; i < kItems; ++i) {
        const double rate = static_cast<double>(kept[static_cast<std::size_t>(i)]) / kTrials;
        require(std::fabs(rate - expected) < 0.02, "inclusion rate must be near capacity / n");
    }
}

/* {
  "責務": {
    "test_reservoir_sample_is_distinct_and_deterministic": "抽出が重複なしで、同じ種なら同じ結果になることを検証する"
  },
  "処理": [
    "20件を容量20へ入れ、8件を2回抽出して比較する",
    "件数が保持件数を超える時は全件を返すことを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待と異なる時は std::runtime_error"
  ]
} */
void test_reservoir_sample_is_distinct_and_deterministic() {
    ReservoirBuffer<int> first(20, 42);
    ReservoirBuffer<int> second(20, 42);
    for (int i = 0; i < 20; ++i) {
        first.add(i);
        second.add(i);
    }
    const std::vector<int> a = first.sample(8);
    const std::vector<int> b = second.sample(8);
    require(a.size() == 8, "sample must return the requested count");
    require(a == b, "same seed must give the same sample");
    const std::set<int> distinct(a.begin(), a.end());
    require(distinct.size() == 8, "sample must not repeat items");
    require(first.sample(100).size() == 20, "sample must cap at the held count");
}

/* {
  "責務": {
    "test_reservoir_rejects_zero_capacity": "容量0の補助記憶を拒否することを検証する"
  },
  "処理": [
    "容量0で作り、std::invalid_argument が出ることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "例外が出ない時は std::runtime_error"
  ]
} */
void test_reservoir_rejects_zero_capacity() {
    bool thrown = false;
    try {
        ReservoirBuffer<int> buffer(0, 1);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "zero capacity must throw invalid_argument");
}

/* {
  "責務": {
    "test_average_policy_uniform_when_unseen": "未観測の情報集合は一様分布になることを検証する"
  },
  "処理": [
    "合法手数3の未観測情報集合の確率を求め、各値が 1/3 かを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待と異なる時は std::runtime_error"
  ]
} */
void test_average_policy_uniform_when_unseen() {
    const AveragePolicy policy;
    const std::vector<double> probs = policy.probabilities("unseen", 3);
    require(probs.size() == 3, "uniform policy must match legal count");
    for (const double p : probs)
        require(near(p, 1.0 / 3.0), "unseen state must be uniform");
    require(!policy.contains("unseen"), "probabilities must not record a state");
}

/* {
  "責務": {
    "test_average_policy_weighted_frequency": "重み付きの頻度が平均戦略の確率になることを検証する"
  },
  "処理": [
    "行動0を重み1で2回、行動2を重み2で1回観測し、確率 [0.5, 0, 0.5] を確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待と異なる時は std::runtime_error"
  ]
} */
void test_average_policy_weighted_frequency() {
    AveragePolicy policy;
    policy.observe("s", 3, 0, 1.0);
    policy.observe("s", 3, 0, 1.0);
    policy.observe("s", 3, 2, 2.0);
    const std::vector<double> probs = policy.probabilities("s", 3);
    require(near(probs[0], 0.5) && near(probs[1], 0.0) && near(probs[2], 0.5),
            "weighted frequency must give the average policy");
    require(policy.contains("s") && policy.state_count() == 1, "state must be recorded once");
}

/* {
  "責務": {
    "test_average_policy_rejects_bad_input": "不正な観測と合法手数の食い違いを拒否することを検証する"
  },
  "処理": [
    "重み0、行動の範囲外、合法手数の不一致、合法手数0をそれぞれ与えて例外を確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "例外が出ない時は std::runtime_error"
  ]
} */
void test_average_policy_rejects_bad_input() {
    AveragePolicy policy;
    policy.observe("s", 2, 0, 1.0);
    bool thrown = false;
    const auto expect_throw = [&thrown](auto&& call) {
        thrown = false;
        try {
            call();
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        return thrown;
    };
    require(expect_throw([&] { policy.observe("s", 2, 1, 0.0); }), "zero weight must throw");
    require(expect_throw([&] { policy.observe("s", 2, 2, 1.0); }), "action out of range must throw");
    require(expect_throw([&] { policy.observe("s", 3, 0, 1.0); }), "legal count mismatch must throw");
    require(expect_throw([&] { policy.probabilities("s", 3); }), "probability mismatch must throw");
    require(expect_throw([&] { policy.probabilities("s", 0); }), "zero legal count must throw");
}

/* {
  "責務": {
    "test_mix_policies_endpoints_and_blend": "混合比 0 と 1 で各方策に一致し、中間では線形に混ざることを検証する"
  },
  "処理": [
    "eta=0 で平均戦略、eta=1 で最良応答、eta=0.25 で 0.25 対 0.75 の混合を確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待と異なる時は std::runtime_error"
  ]
} */
void test_mix_policies_endpoints_and_blend() {
    const std::vector<double> best{1.0, 0.0};
    const std::vector<double> average{0.2, 0.8};
    const std::vector<double> at_zero = mix_policies(best, average, 0.0);
    const std::vector<double> at_one = mix_policies(best, average, 1.0);
    require(near(at_zero[0], 0.2) && near(at_zero[1], 0.8), "eta 0 must be the average policy");
    require(near(at_one[0], 1.0) && near(at_one[1], 0.0), "eta 1 must be the best response");
    const std::vector<double> mid = mix_policies(best, average, 0.25);
    require(near(mid[0], 0.25 * 1.0 + 0.75 * 0.2), "blend must be linear");
    require(near(mid[0] + mid[1], 1.0), "mixture must sum to 1");
}

/* {
  "責務": {
    "test_mix_policies_rejects_bad_input": "混合比・長さ・分布の不正を拒否することを検証する"
  },
  "処理": [
    "eta の範囲外、長さの不一致、合計が1でない分布、負の値をそれぞれ与えて例外を確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "例外が出ない時は std::runtime_error"
  ]
} */
void test_mix_policies_rejects_bad_input() {
    const std::vector<double> good{0.5, 0.5};
    const auto expect_throw = [](auto&& call) {
        try {
            call();
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    require(expect_throw([&] { mix_policies(good, good, 1.5); }), "eta above 1 must throw");
    require(expect_throw([&] { mix_policies(good, good, -0.1); }), "eta below 0 must throw");
    require(expect_throw([&] { mix_policies(good, {1.0}, 0.5); }), "size mismatch must throw");
    require(expect_throw([&] { mix_policies({0.5, 0.2}, good, 0.5); }), "sum not 1 must throw");
    require(expect_throw([&] { mix_policies({1.5, -0.5}, good, 0.5); }), "negative value must throw");
}

/* {
  "責務": {
    "test_choose_behavior_source_boundaries": "供給元の判定が混合比の境界で正しく切り替わることを検証する"
  },
  "処理": [
    "eta=0 は常に平均戦略、eta=1 は常に最良応答を確かめる",
    "eta=0.3 で境界の直前は最良応答、境界の値は平均戦略になることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待と異なる時は std::runtime_error"
  ]
} */
void test_choose_behavior_source_boundaries() {
    require(choose_behavior_source(0.0, 0.0) == BehaviorSource::kAverage, "eta 0 must always pick the average policy");
    require(choose_behavior_source(1.0, 0.999999) == BehaviorSource::kBestResponse,
            "eta 1 must always pick the best response");
    require(choose_behavior_source(0.3, 0.29) == BehaviorSource::kBestResponse,
            "draw below eta must pick the best response");
    require(choose_behavior_source(0.3, 0.3) == BehaviorSource::kAverage,
            "draw equal to eta must pick the average policy");
}

/* {
  "責務": {
    "test_choose_behavior_source_fraction": "一様乱数で供給元を選んだ時、最良応答の割合が eta に近いことを検証する"
  },
  "処理": [
    "種を固定した乱数で 20000 回判定し、最良応答の割合が 0.2 に近いかを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待と異なる時は std::runtime_error"
  ]
} */
void test_choose_behavior_source_fraction() {
    std::mt19937_64 rng(2026);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    constexpr int kDraws = 20000;
    int best = 0;
    for (int i = 0; i < kDraws; ++i) {
        if (choose_behavior_source(0.2, unit(rng)) == BehaviorSource::kBestResponse)
            ++best;
    }
    require(std::fabs(static_cast<double>(best) / kDraws - 0.2) < 0.02, "best response share must be near eta");
}

/* {
  "責務": {
    "test_reservoir_feeds_average_policy": "補助記憶から抽出した観測を平均戦略へ積む接続の形を検証する"
  },
  "処理": [
    "行動1だけを観測した経験を補助記憶へ入れ、抽出結果を平均戦略へ積んで行動1の確率が1になることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待と異なる時は std::runtime_error"
  ]
} */
void test_reservoir_feeds_average_policy() {
    ReservoirBuffer<std::size_t> buffer(4, 9);
    for (int i = 0; i < 10; ++i)
        buffer.add(1);
    AveragePolicy policy;
    for (const std::size_t action : buffer.sample(4))
        policy.observe("state", 3, action, 1.0);
    const std::vector<double> probs = policy.probabilities("state", 3);
    require(near(probs[1], 1.0) && near(probs[0], 0.0), "average must follow the stored actions");
}

} // namespace

int main() {
    const std::vector<std::pair<std::string, void (*)()>> tests{
        {"reservoir_keeps_all_below_capacity", test_reservoir_keeps_all_below_capacity},
        {"reservoir_respects_capacity", test_reservoir_respects_capacity},
        {"reservoir_inclusion_is_uniform", test_reservoir_inclusion_is_uniform},
        {"reservoir_sample_is_distinct_and_deterministic", test_reservoir_sample_is_distinct_and_deterministic},
        {"reservoir_rejects_zero_capacity", test_reservoir_rejects_zero_capacity},
        {"average_policy_uniform_when_unseen", test_average_policy_uniform_when_unseen},
        {"average_policy_weighted_frequency", test_average_policy_weighted_frequency},
        {"average_policy_rejects_bad_input", test_average_policy_rejects_bad_input},
        {"mix_policies_endpoints_and_blend", test_mix_policies_endpoints_and_blend},
        {"mix_policies_rejects_bad_input", test_mix_policies_rejects_bad_input},
        {"choose_behavior_source_boundaries", test_choose_behavior_source_boundaries},
        {"choose_behavior_source_fraction", test_choose_behavior_source_fraction},
        {"reservoir_feeds_average_policy", test_reservoir_feeds_average_policy},
    };
    try {
        for (const auto& [name, fn] : tests) {
            fn();
            std::cout << "ok " << name << '\n';
        }
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
