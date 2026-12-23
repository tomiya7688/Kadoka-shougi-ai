#include "kadoka/pbt/population_based_training.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::pbt::derive_seed;
using kadoka::pbt::explore;
using kadoka::pbt::GenerationStep;
using kadoka::pbt::HyperparameterSpec;
using kadoka::pbt::HyperparameterValue;
using kadoka::pbt::initial_population;
using kadoka::pbt::Member;
using kadoka::pbt::run_generation;
using kadoka::pbt::select_exploit_pairs;
using kadoka::pbt::validate_space;

// {
//   "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
//   "処理": "1: 条件が偽なら例外を送出する",
//   "引数": "condition: 期待条件 message: 失敗理由",
//   "戻り値": "なし",
//   "エラー": "期待条件が偽ならruntime_error"
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   "責務": "expect_invalid: 処理が不正入力として拒否されることを確認する",
//   "処理": "1: 処理を実行する 2: invalid_argumentが送出されることを確認する",
//   "引数": "action: 検査する処理 message: 失敗理由",
//   "戻り値": "なし",
//   "エラー": "invalid_argumentが送出されなければruntime_error"
// }
void expect_invalid(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("expected invalid_argument: " + message);
}

// {
//   "責務": "near: 2つの実数がほぼ等しいことを確認する",
//   "処理": "1: 差の絶対値が許容差以下か調べる",
//   "引数": "a: 値 b: 期待値 tolerance: 許容差",
//   "戻り値": "等しければtrue",
//   "副作用": "なし",
//   "エラー": "なし",
//   "補足": "浮動小数点の丸め誤差を吸収するために使う"
// }
bool near(const double a, const double b, const double tolerance = 1e-12) {
    return std::abs(a - b) <= tolerance;
}

// {
//   "責務": "sample_space: 検証に使う2項目の探索空間を作る",
//   "処理": "1: 学習率相当（0.001〜0.1）と重み相当（0〜1）の項目を並べる",
//   "引数": "なし",
//   "戻り値": "space: 探索空間",
//   "副作用": "なし",
//   "エラー": "なし"
// }
std::vector<HyperparameterSpec> sample_space() {
    return {HyperparameterSpec{"learning_rate", 0.001, 0.1}, HyperparameterSpec{"entropy", 0.0, 1.0}};
}

// {
//   "責務": "evaluated_member: 評価値と重み参照を持つ個体を作る",
//   "処理": "1: 学習設定を空間の値で埋める 2: 評価値と重み参照を設定する",
//   "引数": "index: 個体番号 score: 評価値 rate: 学習率 entropy: エントロピー係数",
//   "戻り値": "member: 評価済みの個体",
//   "副作用": "なし",
//   "エラー": "なし"
// }
Member evaluated_member(const std::size_t index, const double score, const double rate, const double entropy) {
    Member member;
    member.index = index;
    member.hyperparameters = {HyperparameterValue{"learning_rate", rate}, HyperparameterValue{"entropy", entropy}};
    member.checkpoint_ref = "ckpt-" + std::to_string(index);
    member.score = score;
    return member;
}

// {
//   "責務": "test_space_validation: 探索空間の不正な入力が拒否されることを確認する",
//   "処理": "1: 空・名前の空・重複・負の範囲・順序の逆転・非有限を拒否する 2: 正しい空間は受け入れる",
//   "引数": "なし",
//   "戻り値": "なし",
//   "副作用": "なし",
//   "エラー": "期待と異なればruntime_error"
// }
void test_space_validation() {
    validate_space(sample_space());
    expect_invalid([] { validate_space(std::vector<HyperparameterSpec>{}); }, "empty space");
    expect_invalid([] { validate_space(std::vector<HyperparameterSpec>{HyperparameterSpec{"", 0.0, 1.0}}); },
                   "empty name");
    expect_invalid(
        [] {
            validate_space(
                std::vector<HyperparameterSpec>{HyperparameterSpec{"a", 0.0, 1.0}, HyperparameterSpec{"a", 0.0, 1.0}});
        },
        "duplicate name");
    expect_invalid([] { validate_space(std::vector<HyperparameterSpec>{HyperparameterSpec{"a", -0.1, 1.0}}); },
                   "negative minimum");
    expect_invalid([] { validate_space(std::vector<HyperparameterSpec>{HyperparameterSpec{"a", 2.0, 1.0}}); },
                   "reversed range");
    expect_invalid(
        [] {
            validate_space(
                std::vector<HyperparameterSpec>{HyperparameterSpec{"a", 0.0, std::numeric_limits<double>::infinity()}});
        },
        "infinite maximum");
}

// {
//   "責務": "test_initial_population: 初期個体群が範囲内で再現でき、未評価で作られることを確認する",
//   "処理": "1: 個体数と個体番号を確かめる 2: 値が範囲内で空間の順に並ぶことを確かめる 3: 同じseedで同じ結果になることを確かめる 4: 0個体を拒否する",
//   "引数": "なし",
//   "戻り値": "なし",
//   "副作用": "なし",
//   "エラー": "期待と異なればruntime_error"
// }
void test_initial_population() {
    const auto space = sample_space();
    const auto first = initial_population(space, 6, 42);
    const auto second = initial_population(space, 6, 42);
    require(first.size() == 6, "population size must match the request");
    for (std::size_t i = 0; i < first.size(); ++i) {
        const auto& member = first[i];
        require(member.index == i, "member index must be sequential");
        require(!member.score.has_value(), "initial member must not be evaluated");
        require(member.checkpoint_ref.empty(), "initial member must not have a checkpoint");
        require(member.generation == 0, "initial generation must be zero");
        require(member.hyperparameters.size() == space.size(), "hyperparameters must follow the space");
        for (std::size_t p = 0; p < space.size(); ++p) {
            require(member.hyperparameters[p].name == space[p].name, "name order must follow the space");
            const double value = member.hyperparameters[p].value;
            require(value >= space[p].min && value <= space[p].max, "initial value must be inside the range");
            require(value == second[i].hyperparameters[p].value, "same seed must reproduce the population");
        }
    }
    expect_invalid([space] { initial_population(space, 0, 1); }, "zero population");
}

// {
//   "責務": "test_exploit_pairs: 打ち切りと複製の組が割合・評価・同点の規則に従うことを確認する",
//   "処理": "1: 割合に従う件数と上位・下位の組を確かめる 2: 割合0では組が空になることを確かめる 3: 同点は並び順が先の個体を上位にすることを確かめる 4: 未評価と範囲外の割合を拒否する",
//   "引数": "なし",
//   "戻り値": "なし",
//   "副作用": "なし",
//   "エラー": "期待と異なればruntime_error"
// }
void test_exploit_pairs() {
    const std::vector<Member> population = {evaluated_member(0, 0.1, 0.01, 0.2), evaluated_member(1, 0.9, 0.02, 0.3),
                                            evaluated_member(2, 0.5, 0.03, 0.4), evaluated_member(3, 0.3, 0.04, 0.5),
                                            evaluated_member(4, 0.7, 0.05, 0.6)};

    // 割合0.4なら件数は2で、最良の組と次点の組になる
    const auto pairs = select_exploit_pairs(population, 0.4);
    require(pairs.size() == 2, "0.4 of five members must give two pairs");
    require(pairs[0].winner == 1 && pairs[0].loser == 0, "best member must replace the worst");
    require(pairs[1].winner == 4 && pairs[1].loser == 3, "second best must replace the second worst");

    require(select_exploit_pairs(population, 0.2).size() == 1, "0.2 of five members must give one pair");
    require(select_exploit_pairs(population, 0.0).empty(), "zero ratio must give no pairs");

    // 全員が同点なら並び順が先の個体が上位になる
    const std::vector<Member> tied = {evaluated_member(0, 0.5, 0.01, 0.1), evaluated_member(1, 0.5, 0.01, 0.1),
                                      evaluated_member(2, 0.5, 0.01, 0.1), evaluated_member(3, 0.5, 0.01, 0.1)};
    const auto tied_pairs = select_exploit_pairs(tied, 0.5);
    require(tied_pairs.size() == 2, "half of four tied members must give two pairs");
    require(tied_pairs[0].winner == 0 && tied_pairs[0].loser == 3, "tie must favor the earlier position");
    require(tied_pairs[1].winner == 1 && tied_pairs[1].loser == 2, "tie must favor the earlier position");

    std::vector<Member> unevaluated = population;
    unevaluated[2].score = std::nullopt;
    expect_invalid([&unevaluated] { select_exploit_pairs(unevaluated, 0.2); }, "unevaluated member");
    expect_invalid([&population] { select_exploit_pairs(population, 0.6); }, "ratio above one half");
    expect_invalid([&population] { select_exploit_pairs(population, -0.1); }, "negative ratio");
    expect_invalid([&population] { select_exploit_pairs(population, std::numeric_limits<double>::quiet_NaN()); },
                   "NaN ratio");
}

// {
//   "責務": "test_explore: 摂動が0.8倍か1.2倍を範囲内で切り詰めた値になり、再現できることを確認する",
//   "処理": "1: 値が元の0.8倍・1.2倍、または範囲の端になることを確かめる 2: 同じseedで同じ結果になることを確かめる 3: 0は0のままになることを確かめる 4: 不一致の値を拒否する",
//   "引数": "なし",
//   "戻り値": "なし",
//   "副作用": "なし",
//   "エラー": "期待と異なればruntime_error"
// }
void test_explore() {
    const auto space = std::vector<HyperparameterSpec>{HyperparameterSpec{"entropy", 0.0, 1.0}};
    for (std::uint64_t seed = 0; seed < 32; ++seed) {
        const auto moved = explore(std::vector<HyperparameterValue>{HyperparameterValue{"entropy", 0.5}}, space, seed);
        const double value = moved[0].value;
        require(near(value, 0.4) || near(value, 0.6), "0.5 must become 0.4 or 0.6");
        require(value >= 0.0 && value <= 1.0, "perturbed value must stay inside the range");
    }

    // 上限に近い値は1.2倍で切り詰められ、上限と一致する
    const auto clipped = explore(std::vector<HyperparameterValue>{HyperparameterValue{"entropy", 0.95}}, space, 7);
    require(near(clipped[0].value, 0.76) || near(clipped[0].value, 1.0), "value near the maximum must be clipped");

    const auto zero = explore(std::vector<HyperparameterValue>{HyperparameterValue{"entropy", 0.0}}, space, 3);
    require(zero[0].value == 0.0, "zero must stay zero");

    const auto again = explore(std::vector<HyperparameterValue>{HyperparameterValue{"entropy", 0.5}}, space, 11);
    const auto same = explore(std::vector<HyperparameterValue>{HyperparameterValue{"entropy", 0.5}}, space, 11);
    require(again[0].value == same[0].value, "same seed must reproduce the perturbation");

    expect_invalid([&space] { explore(std::vector<HyperparameterValue>{HyperparameterValue{"other", 0.5}}, space, 1); },
                   "mismatched name");
    expect_invalid([&space] { explore(std::vector<HyperparameterValue>{}, space, 1); }, "mismatched size");
}

// {
//   "責務": "test_generation_step: 1世代の打ち切り・複製・評価の取り消しと入力の不変性を確認する",
//   "処理": "1: 下位個体が上位個体の重み参照を受け取り評価が未設定になることを確かめる 2: 上位個体は変わらないことを確かめる 3: 世代数が全員1増えることを確かめる 4: 入力が変わらないことを確かめる 5: 参照や評価が無い入力を拒否する",
//   "引数": "なし",
//   "戻り値": "なし",
//   "副作用": "なし",
//   "エラー": "期待と異なればruntime_error"
// }
void test_generation_step() {
    const auto space = sample_space();
    const std::vector<Member> population = {evaluated_member(0, 0.1, 0.01, 0.2), evaluated_member(1, 0.9, 0.08, 0.7),
                                            evaluated_member(2, 0.5, 0.03, 0.4), evaluated_member(3, 0.3, 0.04, 0.5)};
    const std::vector<Member> before = population;

    const GenerationStep step = run_generation(population, space, 0.25, 99);
    require(step.decisions.size() == 1, "0.25 of four members must give one decision");
    require(step.decisions[0].winner == 1 && step.decisions[0].loser == 0, "best must replace worst");

    const Member& loser = step.population[0];
    require(loser.checkpoint_ref == "ckpt-1", "loser must take the winner's checkpoint reference");
    require(!loser.score.has_value(), "copied member must wait for re-evaluation");
    require(loser.generation == 1, "generation must advance for every member");
    const double rate = loser.hyperparameters[0].value;
    const double entropy = loser.hyperparameters[1].value;
    require(rate >= 0.001 && rate <= 0.1 && entropy >= 0.0 && entropy <= 1.0, "perturbed values must stay in range");
    require(near(rate, 0.08 * 0.8) || near(rate, 0.08 * 1.2), "rate must be 0.8 or 1.2 times the winner's value");
    require(near(entropy, 0.7 * 0.8) || near(entropy, 0.7 * 1.2),
            "entropy must be 0.8 or 1.2 times the winner's value");

    for (std::size_t i = 1; i < step.population.size(); ++i) {
        require(step.population[i].checkpoint_ref == before[i].checkpoint_ref, "winners must keep their checkpoint");
        require(step.population[i].score == before[i].score, "non-exploited members must keep their score");
        require(step.population[i].generation == 1, "generation must advance for non-exploited members");
    }
    require(before[0].checkpoint_ref == "ckpt-0" && before[0].score == 0.1, "input must not change");

    const GenerationStep again = run_generation(population, space, 0.25, 99);
    require(again.population[0].hyperparameters[0].value == loser.hyperparameters[0].value,
            "same seed must reproduce the generation");

    std::vector<Member> without_checkpoint = population;
    without_checkpoint[2].checkpoint_ref.clear();
    expect_invalid([&space, &without_checkpoint] { run_generation(without_checkpoint, space, 0.25, 1); },
                   "missing checkpoint reference");
    std::vector<Member> without_score = population;
    without_score[2].score = std::nullopt;
    expect_invalid([&space, &without_score] { run_generation(without_score, space, 0.25, 1); }, "missing score");
    expect_invalid([&space] { run_generation(std::vector<Member>{}, space, 0.25, 1); }, "empty population");
}

// {
//   "責務": "test_seed_derivation: 乱数の初期値の派生が決定的で、添字ごとに異なることを確認する",
//   "処理": "1: 同じ入力で同じ値になることを確かめる 2: 添字が違えば値が違うことを確かめる",
//   "引数": "なし",
//   "戻り値": "なし",
//   "副作用": "なし",
//   "エラー": "期待と異なればruntime_error"
// }
void test_seed_derivation() {
    require(derive_seed(5, 1) == derive_seed(5, 1), "same input must give the same seed");
    require(derive_seed(5, 1) != derive_seed(5, 2), "different salt must give a different seed");
    require(derive_seed(5, 1) != derive_seed(6, 1), "different base must give a different seed");
}

} // namespace

// {
//   "責務": "main: PBTの純粋部分（探索空間、初期個体群、打ち切り、摂動、世代更新、seed派生）の回帰を実行する",
//   "処理": "1: 各検証を順に実行する 2: 失敗があれば理由を表示して終了コードを1にする",
//   "引数": "なし",
//   "戻り値": "exit_code: 全件成功なら0",
//   "副作用": "失敗時に標準エラーへ理由を出力する",
//   "エラー": "検証の失敗は終了コード1で報告する"
// }
int main() {
    try {
        test_space_validation();
        test_initial_population();
        test_exploit_pairs();
        test_explore();
        test_generation_step();
        test_seed_derivation();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_pbt_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
