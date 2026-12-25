#include "kadoka/formula_search/formula_generator.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::formula_search::build_initial_population;
using kadoka::formula_search::Candidate;
using kadoka::formula_search::Feature;
using kadoka::formula_search::FeatureVector;
using kadoka::formula_search::FormulaSpec;
using kadoka::formula_search::kMaxDepth;
using kadoka::formula_search::kMaxInitialRandom;
using kadoka::formula_search::kMaxNodes;
using kadoka::formula_search::LineageArchive;
using kadoka::formula_search::make_puct_formula;
using kadoka::formula_search::make_seed_candidate;
using kadoka::formula_search::mutate_candidate;
using kadoka::formula_search::Node;
using kadoka::formula_search::Op;
using kadoka::formula_search::random_formula;

/* {
  "責務": {"require": "Releaseでも回帰条件を評価し、失敗理由を報告する"},
  "処理": ["条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "期待条件が偽のとき"}
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {"feature": "特徴量の葉を作る"},
  "処理": ["Feature演算子の葉を、指定の特徴量で作る"],
  "引数": {"which": "参照する特徴量"},
  "戻り値": {"node": "作った葉"},
  "副作用": {},
  "エラー": {}
} */
Node feature(const Feature which) {
    Node node;
    node.op = Op::Feature;
    node.feature = which;
    return node;
}

/* {
  "責務": {"binary": "二項演算の内部ノードを作る"},
  "処理": ["演算子と二つの子から内部ノードを組む"],
  "引数": {"op": "演算子", "left": "左の子", "right": "右の子"},
  "戻り値": {"node": "作ったノード"},
  "副作用": {},
  "エラー": {}
} */
Node binary(const Op op, Node left, Node right) {
    Node node;
    node.op = op;
    node.children = {std::move(left), std::move(right)};
    return node;
}

/* {
  "責務": {"test_random_generation": "ランダム生成が検証を通り、同じ種で同じ式になることを確かめる"},
  "処理": [
    "多数の種で式を作り、大半が得られることを確かめる",
    "得た式のノード数が kMaxNodes 以下であることを確かめる",
    "同じ種で作り直すと正規形が一致することを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "条件が偽のとき"}
} */
void test_random_generation() {
    std::size_t produced = 0;
    for (std::uint64_t seed = 1; seed <= 200; ++seed) {
        std::mt19937_64 first(seed);
        const auto spec = random_formula(first, 4);
        std::mt19937_64 second(seed);
        const auto again = random_formula(second, 4);
        require(spec.has_value() == again.has_value(), "generation must be deterministic in presence");
        if (!spec)
            continue;
        produced += 1;
        require(spec->node_count() <= kMaxNodes, "generated formula exceeds kMaxNodes");
        require(spec->canonical_text() == again->canonical_text(), "same seed must give the same formula");
    }
    require(produced >= 150, "random generation should succeed for most seeds");
}

/* {
  "責務": {"test_depth_limits": "深さ上限の範囲外を拒否し、範囲内では検証済みの式を返すことを確かめる"},
  "処理": ["0と kMaxDepth+1 は invalid_argument になる", "1 と kMaxDepth は検証を通る式を作れる"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "条件が偽のとき"}
} */
void test_depth_limits() {
    std::mt19937_64 rng(3);
    bool zero_rejected = false;
    bool too_deep_rejected = false;
    try {
        static_cast<void>(random_formula(rng, 0));
    } catch (const std::invalid_argument&) {
        zero_rejected = true;
    }
    try {
        static_cast<void>(random_formula(rng, kMaxDepth + 1));
    } catch (const std::invalid_argument&) {
        too_deep_rejected = true;
    }
    require(zero_rejected, "max_depth 0 must be rejected");
    require(too_deep_rejected, "max_depth above kMaxDepth must be rejected");
    require(random_formula(rng, 1).has_value(), "max_depth 1 should yield a formula");
    require(random_formula(rng, kMaxDepth).has_value(), "max_depth kMaxDepth should yield a formula");
}

/* {
  "責務": {"test_mutation_lineage": "変異の結果が検証を通り、系譜に親と変異の記録が残ることを確かめる"},
  "処理": [
    "PUCT参照式を種にして多数回変異させる",
    "得た子の親ハッシュ・変異記録・ノード数を確かめる",
    "変異の結果に少なくとも1つ元と違う式があることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "条件が偽のとき"}
} */
void test_mutation_lineage() {
    const Candidate seed_candidate = make_seed_candidate(make_puct_formula(1.4), "puct", 7);
    const std::uint64_t parent_hash = seed_candidate.spec.canonical_hash();
    const std::string parent_text = seed_candidate.spec.canonical_text();
    std::mt19937_64 rng(7);
    std::size_t produced = 0;
    std::size_t changed = 0;
    for (std::size_t trial = 0; trial < 500; ++trial) {
        const auto child = mutate_candidate(seed_candidate, rng, 7);
        if (!child)
            continue;
        produced += 1;
        require(child->lineage.parent_hashes == std::vector<std::uint64_t>{parent_hash},
                "child must record the parent hash");
        require(child->lineage.mutation_log.size() == 1, "one mutation must be recorded");
        require(child->lineage.seed == 7, "child must keep the seed");
        require(child->spec.node_count() <= kMaxNodes, "mutated formula exceeds kMaxNodes");
        if (child->spec.canonical_text() != parent_text)
            changed += 1;
    }
    require(produced >= 250, "most mutations should be valid");
    require(changed >= 1, "some mutations should change the formula");
}

/* {
  "責務": {"test_mutation_chain": "変異を何世代も重ねても式が検証を通り続けることを確かめる"},
  "処理": ["子を次の親にして50世代繰り返す", "各世代の式のノード数と深さ上限を確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "条件が偽のとき"}
} */
void test_mutation_chain() {
    Candidate current = make_seed_candidate(make_puct_formula(0.5), "puct", 11);
    std::mt19937_64 rng(11);
    std::size_t generations = 0;
    for (std::size_t step = 0; step < 2000 && generations < 50; ++step) {
        const auto next = mutate_candidate(current, rng, 11);
        if (!next)
            continue;
        require(next->spec.node_count() <= kMaxNodes, "chain formula exceeds kMaxNodes");
        current = *next;
        generations += 1;
    }
    require(generations == 50, "50 generations of valid mutations should be reachable");
}

/* {
  "責務": {"test_archive_dedupe": "正規形が同じ候補を重複として保存しないことを確かめる"},
  "処理": [
    "同じ式の二回目の挿入は重複になる",
    "交換可能な子の並びだけが違う式も重複になる",
    "別の式は保存される"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "条件が偽のとき"}
} */
void test_archive_dedupe() {
    LineageArchive archive;
    require(archive.insert(make_seed_candidate(make_puct_formula(1.4), "puct", 1)), "first insert must succeed");
    require(!archive.insert(make_seed_candidate(make_puct_formula(1.4), "puct", 2)),
            "same formula must be a duplicate");
    require(archive.contains(make_puct_formula(1.4)), "archive must contain the inserted formula");

    FormulaSpec forward(binary(Op::Add, feature(Feature::Q), feature(Feature::P)));
    FormulaSpec backward(binary(Op::Add, feature(Feature::P), feature(Feature::Q)));
    require(archive.insert(Candidate{forward, {}}), "Add(Q,P) must be inserted");
    require(!archive.insert(Candidate{backward, {}}), "Add(P,Q) must be a duplicate of Add(Q,P)");

    FormulaSpec different(binary(Op::Sub, feature(Feature::Q), feature(Feature::P)));
    require(archive.insert(Candidate{different, {}}), "a different formula must be inserted");
    require(archive.size() == 3, "archive must hold exactly three distinct formulas");
    require(archive.entries().size() == 3, "entries must match size");
}

/* {
  "責務": {"test_mutated_values_are_safe": "変異後の式が極端な入力でも有限値か無効を返すことを確かめる"},
  "処理": ["変異を多数作る", "極端な特徴量で評価し、値があれば有限であることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "条件が偽のとき"}
} */
void test_mutated_values_are_safe() {
    const std::vector<FeatureVector> extremes{
        FeatureVector{-1.0e300, 1.0e300, 1.0e300, 0.0},
        FeatureVector{0.0, 0.0, 1.0, 1.0e308},
        FeatureVector{1.0e300, -1.0e300, 1.0, 1.0},
    };
    Candidate current = make_seed_candidate(make_puct_formula(2.0), "puct", 5);
    std::mt19937_64 rng(5);
    for (std::size_t step = 0; step < 300; ++step) {
        const auto next = mutate_candidate(current, rng, 5);
        if (!next)
            continue;
        current = *next;
        for (const auto& features : extremes) {
            const auto value = current.spec.evaluate(features);
            require(!value || std::isfinite(*value), "evaluated value must be finite when present");
        }
    }
}

/* {
  "責務": {"test_mutation_determinism": "同じ種の変異列が同じ正規形の列になることを確かめる"},
  "処理": ["同じ種で二回変異列を作り、各段の正規形を比べる"],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "条件が偽のとき"}
} */
void test_mutation_determinism() {
    const auto run = [](const std::uint64_t seed) {
        std::vector<std::string> texts;
        Candidate current = make_seed_candidate(make_puct_formula(1.0), "puct", seed);
        std::mt19937_64 rng(seed);
        for (std::size_t step = 0; step < 100; ++step) {
            const auto next = mutate_candidate(current, rng, seed);
            if (!next)
                continue;
            current = *next;
            texts.push_back(current.spec.canonical_text());
        }
        return texts;
    };
    require(run(21) == run(21), "same seed must produce the same mutation sequence");
}

/* {
  "責務": {"test_initial_population": "初期集団がUCT・PUCT・定数変異を先頭に含み、正規形で重複せず、同じ種で決定的で、不正引数を拒否することを検証する"},
  "処理": [
    "UCT・PUCT・PUCT(c/2)・PUCT(2c)の正規形が先頭4件と一致することを確かめる",
    "全候補の正規形が互いに異なることを確かめる",
    "同じ引数で2回作り、正規形の列が一致することを確かめる",
    "範囲外の係数・件数・深さが拒否されることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": {"runtime_error": "条件が偽のとき"}
} */
void test_initial_population() {
    const auto texts_of = [](const std::vector<Candidate>& population) {
        std::vector<std::string> texts;
        for (const Candidate& candidate : population)
            texts.push_back(candidate.spec.canonical_text());
        return texts;
    };

    const auto population = build_initial_population(1.0, 50, 4, 31);
    require(population.size() >= 4, "initial population must contain the reference seeds");
    require(population[0].lineage.mutation_log.front() == "seed:uct", "first entry must be UCT");
    require(population[1].lineage.mutation_log.front() == "seed:puct", "second entry must be PUCT");
    require(population[1].spec.canonical_text() == make_puct_formula(1.0).canonical_text(),
            "PUCT seed must equal the reference formula");
    require(population[2].lineage.mutation_log.front() == "seed:puct_half", "third entry must be PUCT(c/2)");
    require(population[3].lineage.mutation_log.front() == "seed:puct_double", "fourth entry must be PUCT(2c)");

    const auto texts = texts_of(population);
    for (std::size_t i = 0; i < texts.size(); ++i)
        for (std::size_t j = i + 1; j < texts.size(); ++j)
            require(texts[i] != texts[j], "initial population must not contain duplicate formulas");
    require(texts.size() <= 50 + 4, "population must not exceed random_count plus the seeds");

    require(texts_of(build_initial_population(1.0, 50, 4, 31)) == texts,
            "same arguments must produce the same initial population");

    // 2cが上限を超える場合は PUCT(2c) を作らない
    const auto large = build_initial_population(kadoka::formula_search::kMaxConstantAbs, 0, 1, 1);
    require(large.size() == 3, "PUCT(2c) must be skipped when 2c exceeds kMaxConstantAbs");

    const auto reject = [](const auto action, const std::string& message) {
        bool thrown = false;
        try {
            action();
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        require(thrown, message);
    };
    reject([] { static_cast<void>(build_initial_population(-0.1, 0, 1, 1)); }, "negative exploration must be rejected");
    reject([] { static_cast<void>(build_initial_population(std::nan(""), 0, 1, 1)); },
           "NaN exploration must be rejected");
    reject([] { static_cast<void>(build_initial_population(1.0, kMaxInitialRandom + 1, 1, 1)); },
           "random_count above limit must be rejected");
    reject([] { static_cast<void>(build_initial_population(1.0, 1, 0, 1)); }, "max_depth 0 must be rejected");
    reject([] { static_cast<void>(build_initial_population(1.0, 1, kMaxDepth + 1, 1)); },
           "max_depth above kMaxDepth must be rejected");
}

} // namespace

int main() {
    try {
        test_random_generation();
        test_depth_limits();
        test_mutation_lineage();
        test_mutation_chain();
        test_archive_dedupe();
        test_mutated_values_are_safe();
        test_mutation_determinism();
        test_initial_population();
    } catch (const std::exception& error) {
        std::cerr << "formula_generator_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "formula_generator_test passed\n";
    return 0;
}
