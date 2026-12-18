#include "kadoka/ego_guitar/ego_guitar_search.hpp"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <random>
#include <utility>
#include <vector>

namespace {

// {
//   責務: [uniform01: 乱数器から (0,1) の一様値を作る（処理系に依存しない変換）],
//   処理: [1: 64ビット値の上位53ビットを使う] [2: 中央値を加えて0と1を避ける],
//   引数: [engine: 乱数器（更新される）],
//   戻り値: [value: (0,1) の一様値],
//   副作用: [engine を進める],
//   エラー: [なし]
// }
double uniform01(std::mt19937_64& engine) {
    const std::uint64_t bits = engine() >> 11;
    return (static_cast<double>(bits) + 0.5) * 0x1.0p-53;
}

// {
//   責務: [run_trial: 1試行分の合成問題を作り、Gumbel と PUCT が最善手を選んだかを返す],
//   処理: [1: 手ごとの真の価値と事前確率を試行 seed から作る] [2: 真の価値に雑音を加えた評価を返す simulate を作る] [3: 両方式で探索し最善手と比べる],
//   引数: [trial: 試行番号（seed の元）] [budget: シミュレーション数] [arms: 合法手数],
//   戻り値: [results: Gumbel と PUCT が最善手を選べたか（順に）],
//   副作用: [なし],
//   エラー: [探索側の invalid_argument はそのまま送出する]
// }
std::pair<bool, bool> run_trial(const std::uint64_t trial, const std::uint64_t budget, const std::size_t arms) {
    std::mt19937_64 problem(1000 + trial);
    std::vector<double> priors(arms);
    std::vector<double> means(arms);
    double prior_sum = 0.0;
    for (std::size_t i = 0; i < arms; ++i) {
        priors[i] = uniform01(problem);
        prior_sum += priors[i];
        means[i] = uniform01(problem) - 0.5;
    }
    for (double& prior : priors)
        prior /= prior_sum;
    const std::size_t best =
        static_cast<std::size_t>(std::distance(means.begin(), std::max_element(means.begin(), means.end())));

    // 評価の雑音は試行ごとに別の seed で再現させる。
    auto make_simulate = [&](std::uint64_t noise_seed) {
        auto noise = std::make_shared<std::mt19937_64>(noise_seed);
        return [&means, noise](std::size_t index) {
            const double value = means[index] + 0.8 * (uniform01(*noise) - 0.5);
            return std::clamp(value, -1.0, 1.0);
        };
    };

    kadoka::ego_guitar::GumbelConfig config;
    config.candidate_count = 16;
    const kadoka::ego_guitar::GumbelRootSearch gumbel(config);
    const auto gumbel_result = gumbel.search(priors, {}, 0.0, budget, 7000 + trial, make_simulate(9000 + trial));

    const kadoka::ego_guitar::PuctRootBaseline puct(1.5);
    const auto puct_result = puct.search(priors, 0.0, budget, make_simulate(9000 + trial));

    return {gumbel_result.selected == std::optional<std::size_t>(best),
            puct_result.selected == std::optional<std::size_t>(best)};
}

} // namespace

// {
//   責務: [main: 10〜256 simulation の合成問題で Gumbel と PUCT の最善手一致率を CSV で出す],
//   処理: [1: 予算ごとに試行を回す] [2: 一致率を数えて表示する],
//   引数: [なし],
//   戻り値: [終了コード: 0],
//   副作用: [標準出力へ CSV を書く。合成問題であり実戦強度の測定ではない],
//   エラー: [なし]
// }
int main() {
    const std::vector<std::uint64_t> budgets = {10, 16, 32, 64, 128, 256};
    const std::uint64_t trials = 200;
    const std::size_t arms = 30;
    std::cout << "budget,trials,gumbel_best_rate,puct_best_rate\n";
    for (const std::uint64_t budget : budgets) {
        std::uint64_t gumbel_hits = 0;
        std::uint64_t puct_hits = 0;
        for (std::uint64_t trial = 0; trial < trials; ++trial) {
            const auto [gumbel_ok, puct_ok] = run_trial(trial, budget, arms);
            gumbel_hits += gumbel_ok ? 1 : 0;
            puct_hits += puct_ok ? 1 : 0;
        }
        std::cout << budget << ',' << trials << ',' << static_cast<double>(gumbel_hits) / static_cast<double>(trials)
                  << ',' << static_cast<double>(puct_hits) / static_cast<double>(trials) << '\n';
    }
    return 0;
}
