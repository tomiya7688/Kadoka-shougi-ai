#include "kadoka/tuning/evolution_search.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::tuning::CandidateConfig;
using kadoka::tuning::combine_fitness;
using kadoka::tuning::EvolutionOptions;
using kadoka::tuning::EvolutionResult;
using kadoka::tuning::EvolutionSearch;
using kadoka::tuning::FitnessComponents;
using kadoka::tuning::FitnessWeights;
using kadoka::tuning::ObjectiveResult;
using kadoka::tuning::ParameterSpace;
using kadoka::tuning::ParameterSpec;
using kadoka::tuning::validate_evolution_options;

/* {
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": ["1: 条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待条件が偽なら runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "expect_invalid: 処理が std::invalid_argument で拒否されることを確認する",
  "処理": ["1: 処理を実行する", "2: invalid_argument が送出されることを確認する"],
  "引数": {"action": "検査する処理", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "処理の副作用を受ける",
  "エラー": "拒否されない場合は runtime_error"
} */
template <typename Action> void expect_invalid(const Action& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "expect_logic_error: 処理が std::logic_error で拒否されることを確認する（呼び出し順の誤り）",
  "処理": ["1: 処理を実行する", "2: logic_error が送出されることを確認する"],
  "引数": {"action": "検査する処理", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "処理の副作用を受ける",
  "エラー": "拒否されない場合は runtime_error"
} */
template <typename Action> void expect_logic_error(const Action& action, const std::string& message) {
    try {
        action();
    } catch (const std::logic_error&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "make_space: 範囲の異なる2パラメータの探索空間を作る",
  "処理": ["1: x を [0, 1] に、y を [-1, 1] に置く"],
  "引数": {},
  "戻り値": "探索空間",
  "副作用": "なし",
  "エラー": "なし"
} */
ParameterSpace make_space() {
    ParameterSpace space;
    space.parameters.push_back(ParameterSpec{"x", 0.0, 1.0, 1});
    space.parameters.push_back(ParameterSpec{"y", -1.0, 1.0, 1});
    return space;
}

/* {
  "責務": "make_options: 試験で使う進化探索の設定を作る（個体数4、子8、突然変異幅の範囲 0.01 から 0.25）",
  "処理": ["1: 全項目を明示的に設定する"],
  "引数": {},
  "戻り値": "進化探索の設定",
  "副作用": "なし",
  "エラー": "なし"
} */
EvolutionOptions make_options() {
    EvolutionOptions options;
    options.population_size = 4;
    options.offspring_count = 8;
    options.initial_step = 0.2;
    options.min_step = 0.01;
    options.max_step = 0.25;
    options.crossover_rate = 0.5;
    return options;
}

/* {
  "責務": "objective_of: 試験用の目的関数（x=0.3, y=0.1 で最大値0になる山）の値を返す",
  "処理": ["1: 候補の x と y を取り出す", "2: 目標からの二乗誤差の和を負にして返す"],
  "引数": {"candidate": "評価する候補"},
  "戻り値": "目的関数の値（大きいほど良い）",
  "副作用": "なし",
  "エラー": "なし"
} */
double objective_of(const CandidateConfig& candidate) {
    double x = 0.0;
    double y = 0.0;
    for (const auto& value : candidate.values) {
        if (value.name == "x")
            x = value.value;
        else if (value.name == "y")
            y = value.value;
    }
    return -((x - 0.3) * (x - 0.3) + (y - 0.1) * (y - 0.1));
}

/* {
  "責務": "test_combine_fitness: 重み付き平均の計算と、不正な指標・重みの拒否を検証する",
  "処理": ["1: 重みの合計で割った平均を確かめる", "2: 範囲外の指標、負の重み、合計0の重みを拒否する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "検証に失敗したら runtime_error"
} */
void test_combine_fitness() {
    const FitnessComponents components{0.8, 0.4, 0.2};
    const FitnessWeights weights{1.0, 1.0, 2.0};
    /* (0.8 * 1 + 0.4 * 1 + 0.2 * 2) / 4 = 0.4 */
    require(std::abs(combine_fitness(components, weights) - 0.4) < 1e-12,
            "weighted mean must divide by the weight sum");

    /* 重みの大きさを全部何倍しても結果は変わらない */
    const FitnessWeights scaled{10.0, 10.0, 20.0};
    require(std::abs(combine_fitness(components, scaled) - 0.4) < 1e-12, "scaling the weights must not change fitness");

    /* 重みが0の指標は結果に入らない */
    const FitnessWeights rating_only{1.0, 0.0, 0.0};
    require(std::abs(combine_fitness(components, rating_only) - 0.8) < 1e-12, "zero weight must drop the component");

    expect_invalid([&] { combine_fitness(FitnessComponents{1.5, 0.0, 0.0}, weights); },
                   "components above 1 must be rejected");
    expect_invalid(
        [&] { combine_fitness(FitnessComponents{0.0, std::numeric_limits<double>::quiet_NaN(), 0.0}, weights); },
        "NaN component must be rejected");
    expect_invalid([&] { combine_fitness(components, FitnessWeights{-1.0, 1.0, 1.0}); },
                   "negative weight must be rejected");
    expect_invalid([&] { combine_fitness(components, FitnessWeights{0.0, 0.0, 0.0}); },
                   "zero weight sum must be rejected");
}

/* {
  "責務": "test_validate_options: 進化探索の設定の不正な組み合わせを拒否し、正しい設定は通すことを検証する",
  "処理": ["1: 正しい設定を通す", "2: 個体数、子の数、突然変異幅の順序と範囲、交叉率の不正を拒否する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "検証に失敗したら runtime_error"
} */
void test_validate_options() {
    validate_evolution_options(make_options());

    EvolutionOptions options = make_options();
    options.population_size = 0;
    expect_invalid([&] { validate_evolution_options(options); }, "zero population must be rejected");

    options = make_options();
    options.offspring_count = 0;
    expect_invalid([&] { validate_evolution_options(options); }, "zero offspring must be rejected");

    options = make_options();
    options.min_step = 0.3;
    expect_invalid([&] { validate_evolution_options(options); }, "min_step above initial_step must be rejected");

    options = make_options();
    options.max_step = 1.5;
    expect_invalid([&] { validate_evolution_options(options); }, "step above 1 must be rejected");

    options = make_options();
    options.initial_step = 0.0;
    expect_invalid([&] { validate_evolution_options(options); }, "zero step must be rejected");

    options = make_options();
    options.crossover_rate = 1.5;
    expect_invalid([&] { validate_evolution_options(options); }, "crossover rate above 1 must be rejected");
}

/* {
  "責務": "test_protocol: ask と tell の呼び出し順、結果の対応、失敗時に状態が変わらないことを検証する",
  "処理": ["1: tell を ask より前に呼ぶと拒否する", "2: ask を2回続けると拒否する", "3: 結果の数・index・値が不正なら拒否し、その後も正しい結果を受け付ける"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "検証に失敗したら runtime_error"
} */
void test_protocol() {
    EvolutionSearch search(make_space(), make_options(), 7);
    require(!search.best().has_value(), "no best before any tell");
    expect_logic_error([&] { search.tell(std::vector<ObjectiveResult>{}); }, "tell before ask must be rejected");

    const auto first = search.ask();
    require(first.size() == 4, "first generation must hold population_size candidates");
    require(first.front().index == 0 && first.back().index == 3, "indexes must be consecutive from 0");
    expect_logic_error([&] { search.ask(); }, "second ask before tell must be rejected");

    expect_invalid([&] { search.tell(std::vector<ObjectiveResult>{{0, 0.1}}); }, "short result list must be rejected");
    expect_invalid([&] { search.tell(std::vector<ObjectiveResult>{{0, 0.1}, {0, 0.2}, {1, 0.3}, {2, 0.4}}); },
                   "duplicate index must be rejected");
    expect_invalid([&] { search.tell(std::vector<ObjectiveResult>{{0, 0.1}, {1, 0.2}, {2, 0.3}, {9, 0.4}}); },
                   "index outside the batch must be rejected");
    expect_invalid(
        [&] {
            search.tell(std::vector<ObjectiveResult>{
                {0, std::numeric_limits<double>::quiet_NaN()}, {1, 0.2}, {2, 0.3}, {3, 0.4}});
        },
        "NaN objective must be rejected");
    require(search.generation() == 0, "rejected results must not complete a generation");

    std::vector<ObjectiveResult> results;
    for (const auto& candidate : first)
        results.push_back(ObjectiveResult{candidate.index, objective_of(candidate)});
    search.tell(results);
    require(search.generation() == 1, "a valid tell must complete one generation");
    const std::optional<EvolutionResult> best = search.best();
    require(best.has_value(), "best must exist after a valid tell");
}

/* {
  "責務": "run_search: 同じ設定と乱数初期値で探索を回し、全候補の値と最良の適応度を返す",
  "処理": ["1: 探索を作り、指定世代数だけ ask と tell を繰り返す", "2: 全候補の値を順に記録する"],
  "引数": {"seed": "乱数初期値", "generations": "回す世代数"},
  "戻り値": "全候補の値の列と、最後の最良の適応度",
  "副作用": "なし",
  "エラー": "探索の設定が不正なら invalid_argument"
} */
std::pair<std::vector<double>, double> run_search(const std::uint64_t seed, const std::size_t generations) {
    EvolutionSearch search(make_space(), make_options(), seed);
    std::vector<double> trace;
    for (std::size_t g = 0; g < generations; ++g) {
        const auto candidates = search.ask();
        std::vector<ObjectiveResult> results;
        for (const auto& candidate : candidates) {
            for (const auto& value : candidate.values)
                trace.push_back(value.value);
            results.push_back(ObjectiveResult{candidate.index, objective_of(candidate)});
        }
        search.tell(results);
    }
    return {trace, search.best()->objective};
}

/* {
  "責務": "test_deterministic_and_bounded: 同じ乱数初期値なら候補列が一致し、別の値なら変わり、全候補が範囲内にあることを検証する",
  "処理": ["1: 同じ seed で2回回して一致を確かめる", "2: 別の seed で値が変わることを確かめる", "3: 試行中の値が範囲内にあることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "検証に失敗したら runtime_error"
} */
void test_deterministic_and_bounded() {
    const auto [trace_a, best_a] = run_search(11, 6);
    const auto [trace_b, best_b] = run_search(11, 6);
    require(trace_a == trace_b, "same seed must produce the same candidates");
    require(best_a == best_b, "same seed must produce the same best");

    const auto [trace_c, best_c] = run_search(12, 6);
    require(trace_a != trace_c, "different seed must change the candidates");

    for (std::size_t i = 0; i < trace_a.size(); ++i) {
        const double lower = i % 2 == 0 ? 0.0 : -1.0;
        require(trace_a[i] >= lower && trace_a[i] <= 1.0, "candidate value must stay within its range");
    }
}

/* {
  "責務": "test_best_improves: 世代を重ねても最良の適応度が下がらず、初期より良くなることを検証する",
  "処理": ["1: 各世代の後の最良を記録する", "2: 記録が単調に非減少であることを確かめる", "3: 最後の最良が最初の最良より大きいことを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "検証に失敗したら runtime_error"
} */
void test_best_improves() {
    EvolutionSearch search(make_space(), make_options(), 21);
    std::vector<double> history;
    for (std::size_t g = 0; g < 40; ++g) {
        const auto candidates = search.ask();
        std::vector<ObjectiveResult> results;
        for (const auto& candidate : candidates)
            results.push_back(ObjectiveResult{candidate.index, objective_of(candidate)});
        search.tell(results);
        history.push_back(search.best()->objective);
    }
    for (std::size_t g = 1; g < history.size(); ++g)
        require(history[g] >= history[g - 1], "best objective must never decrease");
    require(history.back() > history.front(), "best objective must improve over the run");

    const EvolutionResult best = *search.best();
    for (const auto& value : best.candidate.values) {
        if (value.name == "x")
            require(value.value >= 0.0 && value.value <= 1.0, "best x must stay within range");
        else
            require(value.value >= -1.0 && value.value <= 1.0, "best y must stay within range");
    }
}

/* {
  "責務": "test_step_adaptation: 1/5成功則で突然変異幅が広がり、狭まり、上限と下限で止まることを検証する",
  "処理": ["1: 初回の評価では突然変異幅を変えないことを確かめる", "2: 全子が親の最良を上回る世代で広げる", "3: 全子が下回る世代で狭める", "4: 連続の成功で上限に止まることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "検証に失敗したら runtime_error"
} */
void test_step_adaptation() {
    EvolutionOptions options = make_options();
    options.population_size = 2;
    options.offspring_count = 4;
    options.initial_step = 0.2;
    options.min_step = 0.01;
    options.max_step = 0.25;
    EvolutionSearch search(make_space(), options, 5);

    auto run_generation = [&](const double objective) {
        const auto candidates = search.ask();
        std::vector<ObjectiveResult> results;
        for (const auto& candidate : candidates)
            results.push_back(ObjectiveResult{candidate.index, objective});
        search.tell(results);
    };

    run_generation(0.5);
    require(std::abs(search.step_size() - 0.2) < 1e-12, "the first evaluation must not change the step size");

    /* 全子が親（0.5）を上回る。成功率は1で1/5より高いので広がる */
    run_generation(1.0);
    require(std::abs(search.step_size() - 0.2 / 0.82) < 1e-12, "all successes must widen the step by 1/0.82");

    /* 全子が親の最良（1.0）を下回る。成功率は0で狭まる */
    run_generation(0.0);
    require(std::abs(search.step_size() - (0.2 / 0.82) * 0.82) < 1e-12, "no success must narrow the step by 0.82");

    /* 成功を続けると上限 0.25 で止まる */
    for (int g = 0; g < 4; ++g)
        run_generation(2.0 + g);
    require(std::abs(search.step_size() - 0.25) < 1e-12, "step must stop at max_step");
}

} /* namespace */

/* {
  "責務": "test_robustness_and_targets: robustness の最悪側の取り方、不正な成績の拒否、対象7項目の名前を検証する",
  "処理": ["1: 最小値が robustness になることを確かめる", "2: 空・範囲外・非有限の成績が拒否されることを確かめる", "3: 対象7項目がそれぞれ名前を持つことを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void test_robustness_and_targets() {
    const std::vector<double> scores{0.7, 0.4, 0.9};
    require(std::abs(kadoka::tuning::robustness_from_scores(scores) - 0.4) < 1e-12,
            "robustness must be the worst score");
    const std::vector<double> single{0.25};
    require(std::abs(kadoka::tuning::robustness_from_scores(single) - 0.25) < 1e-12,
            "a single score must be its own robustness");
    const std::vector<double> empty;
    expect_invalid([&] { kadoka::tuning::robustness_from_scores(empty); }, "empty scores must be rejected");
    const std::vector<double> above{0.5, 1.2};
    expect_invalid([&] { kadoka::tuning::robustness_from_scores(above); }, "scores above 1 must be rejected");
    const std::vector<double> nan{0.5, std::numeric_limits<double>::quiet_NaN()};
    expect_invalid([&] { kadoka::tuning::robustness_from_scores(nan); }, "NaN score must be rejected");

    const std::vector<kadoka::tuning::EvolutionTarget> targets{
        kadoka::tuning::EvolutionTarget::EvaluationWeights,   kadoka::tuning::EvolutionTarget::SearchConstants,
        kadoka::tuning::EvolutionTarget::MoveOrderingWeights, kadoka::tuning::EvolutionTarget::OrchestratorThresholds,
        kadoka::tuning::EvolutionTarget::Randomizer,          kadoka::tuning::EvolutionTarget::OpeningSelectionMixture,
        kadoka::tuning::EvolutionTarget::SpecialistRouting,
    };
    for (const auto target : targets) {
        require(!kadoka::tuning::evolution_target_name(target).empty(), "every target must have a name");
    }
    require(kadoka::tuning::evolution_target_name(kadoka::tuning::EvolutionTarget::Randomizer) == "randomizer",
            "randomizer target name must match the issue wording");
}

int main() {
    try {
        test_combine_fitness();
        test_validate_options();
        test_protocol();
        test_deterministic_and_bounded();
        test_best_improves();
        test_step_adaptation();
        test_robustness_and_targets();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_evolution_search_test: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
