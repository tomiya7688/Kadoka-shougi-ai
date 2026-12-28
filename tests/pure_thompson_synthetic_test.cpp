#undef NDEBUG
#include "kadoka/thompson/thompson_sampling.hpp"

#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <stdexcept>
#include <vector>

using namespace kadoka::shogi::thompson;

namespace {

// {
//   責務: [SyntheticArm: 真の確率が分かる合成候補を表す（#541）],
//   フィールド: [win: 完了して勝つ確率] [loss: 完了して負ける確率] [draw: 真の引分の確率] [truncated: 打ち切りの確率] [hidden: 打ち切られた局面を最後まで指した場合の期待報酬]
// }
struct SyntheticArm {
    double win;
    double loss;
    double draw;
    double truncated;
    double hidden;
};

// {
//   責務: [Scenario: 合成候補の組と名前を保持する],
//   フィールド: [name: 条件名] [arms: 候補の列]
// }
struct Scenario {
    const char* name;
    std::vector<SyntheticArm> arms;
};

// {
//   責務: [Measurement: 1 条件・1 方式の実測値を保持する],
//   フィールド: [correct: 真の最良手を選んだ割合] [bias: 選んだ候補の事後平均 - 真の値の平均] [bias_all: 全試行済み候補の同じ差の平均] [draws: 真の引分の総数] [truncated: 打ち切りの総数]
// }
struct Measurement {
    double correct{0.0};
    double bias{0.0};
    double bias_all{0.0};
    std::uint64_t draws{0};
    std::uint64_t truncated{0};
};

// {
//   責務: [true_value: 打ち切りがなかった場合の期待報酬を返す],
//   引数: [arm: 合成候補],
//   戻り値: [win + 0.5 draw + truncated * hidden]
// }
double true_value(const SyntheticArm& arm) {
    return arm.win + 0.5 * arm.draw + arm.truncated * arm.hidden;
}

// {
//   責務: [draw_outcome: 合成候補から 1 回の結果を引く],
//   引数: [arm: 合成候補] [rng: 環境の乱数列],
//   戻り値: [結果の種類]
// }
RolloutOutcome draw_outcome(const SyntheticArm& arm, DeterministicRng& rng) {
    const double roll = rng.next_unit_open();
    if (roll <= arm.win) {
        return RolloutOutcome::Win;
    }
    if (roll <= arm.win + arm.loss) {
        return RolloutOutcome::Loss;
    }
    if (roll <= arm.win + arm.loss + arm.draw) {
        return RolloutOutcome::TrueDraw;
    }
    return RolloutOutcome::Truncated;
}

// {
//   責務: [measure: 固定 seed の列で Thompson sampling を繰り返し、最良手の正答率と推定の偏りを実測する（#541）],
//   引数: [scenario: 合成条件] [policy: 未完了の扱い] [budget: 1 回の探索の試行数] [repeats: seed の数],
//   戻り値: [実測値]
// }
Measurement measure(const Scenario& scenario, IncompletePolicy policy, int budget, int repeats) {
    Measurement result;
    std::size_t truth = 0;
    for (std::size_t index = 1; index < scenario.arms.size(); ++index) {
        if (true_value(scenario.arms[index]) > true_value(scenario.arms[truth])) {
            truth = index;
        }
    }
    double bias_all_count = 0.0;
    int chosen_count = 0;
    for (int seed = 1; seed <= repeats; ++seed) {
        ThompsonSelector selector(scenario.arms.size(), static_cast<std::uint64_t>(seed));
        DeterministicRng environment(static_cast<std::uint64_t>(seed) + 100000U);
        for (int trial = 0; trial < budget; ++trial) {
            const std::size_t arm = selector.select_arm();
            selector.record(arm, draw_outcome(scenario.arms[arm], environment), policy);
        }
        const std::optional<std::size_t> best = selector.best_mean_arm();
        if (best) {
            ++chosen_count;
            result.correct += *best == truth ? 1.0 : 0.0;
            result.bias += selector.posterior(*best).mean() - true_value(scenario.arms[*best]);
        }
        for (std::size_t index = 0; index < scenario.arms.size(); ++index) {
            result.draws += selector.tally(index).true_draws;
            result.truncated += selector.tally(index).truncated;
            if (selector.posterior(index).trials > 0) {
                result.bias_all += selector.posterior(index).mean() - true_value(scenario.arms[index]);
                bias_all_count += 1.0;
            }
        }
    }
    result.correct /= repeats;
    result.bias = chosen_count > 0 ? result.bias / chosen_count : 0.0;
    result.bias_all = bias_all_count > 0.0 ? result.bias_all / bias_all_count : 0.0;
    return result;
}

// {
//   責務: [test_sensitivity: 感度分析の最良候補が両端と中間で整合し、範囲外を拒否することを確かめる（#541）],
//   処理: [1: 完了の多い候補と打ち切りだけの候補を作る 2: x=0 と x=1 で最良が入れ替わることを確かめる 3: 範囲外を拒否する]
// }
void test_sensitivity() {
    ThompsonSelector selector(3, 1);
    assert(!selector.best_arm_if_incomplete(0.5).has_value());
    for (int round = 0; round < 3; ++round) {
        selector.record(0, RolloutOutcome::Win, IncompletePolicy::NeutralHalf);
        selector.record(0, RolloutOutcome::Loss, IncompletePolicy::NeutralHalf);
        selector.record(1, RolloutOutcome::Truncated, IncompletePolicy::Exclude);
    }
    assert(*selector.best_arm_if_incomplete(0.0) == 0);
    assert(*selector.best_arm_if_incomplete(1.0) == 1);
    bool rejected = false;
    try {
        (void)selector.best_arm_if_incomplete(1.5);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

// {
//   責務: [test_extreme_policies: AsLoss と AsWin が打ち切りを 0 と 1 で更新することを確かめる（#541）]
// }
void test_extreme_policies() {
    ThompsonSelector selector(2, 1);
    selector.record(0, RolloutOutcome::Truncated, IncompletePolicy::AsLoss);
    selector.record(1, RolloutOutcome::Truncated, IncompletePolicy::AsWin);
    assert(selector.posterior(0).alpha == 1.0 && selector.posterior(0).beta == 2.0);
    assert(selector.posterior(1).alpha == 2.0 && selector.posterior(1).beta == 1.0);
    assert(incomplete_policy_name(IncompletePolicy::AsLoss) == "as_loss");
    assert(incomplete_policy_name(IncompletePolicy::AsWin) == "as_win");
}

} // namespace

// {
//   責務: [main: 回帰を確かめ、合成条件ごとの実測表を出力し、採用判断の根拠を検査する（#541）],
//   戻り値: [成功なら 0]
// }
int main() {
    test_sensitivity();
    test_extreme_policies();

    // 打ち切り率と打ち切り局面の実際の値を変えた条件。候補は 3 つ
    const std::vector<Scenario> scenarios{
        {"same_rate_mcar", {{0.42, 0.28, 0.0, 0.3, 0.6}, {0.35, 0.35, 0.0, 0.3, 0.5}, {0.28, 0.42, 0.0, 0.3, 0.4}}},
        {"diff_rate_mcar", {{0.21, 0.09, 0.0, 0.7, 0.7}, {0.6, 0.4, 0.0, 0.0, 0.5}, {0.4, 0.6, 0.0, 0.0, 0.5}}},
        {"hidden_loss", {{0.3, 0.1, 0.0, 0.6, 0.05}, {0.5, 0.5, 0.0, 0.0, 0.5}, {0.4, 0.6, 0.0, 0.0, 0.5}}},
        {"hidden_win", {{0.1, 0.3, 0.0, 0.6, 0.95}, {0.5, 0.5, 0.0, 0.0, 0.5}, {0.4, 0.6, 0.0, 0.0, 0.5}}},
        {"true_draw", {{0.2, 0.2, 0.6, 0.0, 0.5}, {0.6, 0.4, 0.0, 0.0, 0.5}, {0.1, 0.1, 0.2, 0.6, 0.5}}},
        {"all_truncated", {{0.0, 0.0, 0.0, 1.0, 0.1}, {0.6, 0.4, 0.0, 0.0, 0.5}, {0.4, 0.6, 0.0, 0.0, 0.5}}},
    };
    const std::array<IncompletePolicy, 4> policies{IncompletePolicy::NeutralHalf, IncompletePolicy::Exclude,
                                                   IncompletePolicy::AsLoss, IncompletePolicy::AsWin};
    std::printf("scenario budget policy correct bias_chosen bias_all true_draws truncated\n");
    for (const Scenario& scenario : scenarios) {
        for (const int budget : {100, 1000}) {
            for (const IncompletePolicy policy : policies) {
                const Measurement m = measure(scenario, policy, budget, 400);
                std::printf("%s %d %s %.3f %+.3f %+.3f %llu %llu\n", scenario.name, budget,
                            incomplete_policy_name(policy).data(), m.correct, m.bias, m.bias_all,
                            static_cast<unsigned long long>(m.draws), static_cast<unsigned long long>(m.truncated));
            }
        }
    }
    // 打ち切り率が候補で違い、打ち切りが無作為なら、0.5 補完は順位を誤り、除外は当てる
    assert(measure(scenarios[1], IncompletePolicy::NeutralHalf, 1000, 400).correct < 0.2);
    assert(measure(scenarios[1], IncompletePolicy::Exclude, 1000, 400).correct > 0.9);
    // 打ち切りが結果に依存する場合は、0.5 補完も除外も当たらない。仮定が真値に合う側だけが当たる（#541）
    for (const std::size_t index : {std::size_t{2}, std::size_t{3}}) {
        assert(measure(scenarios[index], IncompletePolicy::NeutralHalf, 1000, 400).correct < 0.05);
        assert(measure(scenarios[index], IncompletePolicy::Exclude, 1000, 400).correct < 0.05);
    }
    assert(measure(scenarios[2], IncompletePolicy::AsLoss, 1000, 400).correct > 0.9);
    assert(measure(scenarios[3], IncompletePolicy::AsWin, 1000, 400).correct > 0.9);
    return 0;
}
