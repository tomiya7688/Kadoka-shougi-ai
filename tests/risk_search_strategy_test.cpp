#include "kadoka/risk_search/risk_search_strategy.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::risk_search::CvarStrategy;
using kadoka::risk_search::kProvisionalCvarAlpha;
using kadoka::risk_search::select_safest;
using kadoka::risk_search::WorstCaseStrategy;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [near: 2つの浮動小数が許容誤差内で等しいかを判定する],
//   処理: [1: 差の絶対値を許容誤差と比べる],
//   引数: [lhs: 比較値] [rhs: 比較値],
//   戻り値: [same: 許容誤差内ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-12;
}

// {
//   責務: [test_worst_case_is_minimum: 最悪ケースが最小値を返すことを確かめる],
//   処理: [1: 評価の列を渡す] [2: 最小値が返るか確かめる] [3: 空がnulloptになるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_worst_case_is_minimum() {
    WorstCaseStrategy worst;
    const std::vector<double> replies{0.4, -0.3, 0.9};
    const auto value = worst.aggregate(replies);
    require(value.has_value() && near(*value, -0.3), "worst case must be the minimum");
    require(!worst.aggregate(std::span<const double>{}).has_value(), "empty replies must give nullopt");
    require(worst.name() == "worst_case", "worst case name");
}

// {
//   責務: [test_cvar_averages_worst_tail: CVaRが悪い側の割合の平均を返すことを確かめる],
//   処理: [1: 10件の評価で alpha=0.2（悪い2件）を使う] [2: 最悪2件の平均になるか確かめる] [3: alpha=1 が全体の平均になるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_cvar_averages_worst_tail() {
    const std::vector<double> replies{1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    // 悪い側2件は 1 と 2。平均は 1.5。
    const auto tail = CvarStrategy(0.2).aggregate(replies);
    require(tail.has_value() && near(*tail, 1.5), "CVaR(0.2) must average the worst two replies");
    // alpha=1 は全体の平均 5.5。
    const auto whole = CvarStrategy(1.0).aggregate(replies);
    require(whole.has_value() && near(*whole, 5.5), "CVaR(1.0) must be the overall mean");
    // 件数が少なくても、最低1件は使う（0.01×3 を切り上げて1件）。
    const std::vector<double> three{0.5, 0.2, 0.9};
    const auto single = CvarStrategy(0.01).aggregate(three);
    require(single.has_value() && near(*single, 0.2), "CVaR must use at least one reply");
}

// {
//   責務: [test_cvar_bounds_worst_case: CVaRが最悪ケース以上で平均以下に収まることを確かめる],
//   処理: [1: 評価の列で3つの方式の値を比べる] [2: 最悪 ≤ CVaR ≤ 平均 になるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_cvar_bounds_worst_case() {
    const std::vector<double> replies{-1.0, 0.5, 2.0, 3.0, -0.2};
    const auto worst = WorstCaseStrategy().aggregate(replies);
    const auto cvar = CvarStrategy(0.4).aggregate(replies);
    const auto mean = CvarStrategy(1.0).aggregate(replies);
    require(worst.has_value() && cvar.has_value() && mean.has_value(), "all strategies must answer");
    require(*worst <= *cvar && *cvar <= *mean, "worst <= CVaR <= mean must hold");
}

// {
//   責務: [test_select_safest_prefers_robust_move: 平均が高くても応手が悪い手より、最悪の評価が良い手を選ぶことを確かめる],
//   処理: [1: 平均は高いが最悪が悪い手と、平均は低いが安定した手を用意する] [2: 最悪ケースでは安定した手が選ばれるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_select_safest_prefers_robust_move() {
    const std::vector<double> risky{3.0, 3.0, -5.0}; // 平均は高いが最悪は-5
    const std::vector<double> steady{0.5, 0.6, 0.4}; // 平均は低いが最悪は0.4
    const std::vector<std::span<const double>> moves{risky, steady};
    const auto chosen = select_safest(WorstCaseStrategy(), moves);
    require(chosen.has_value() && *chosen == 1, "worst case must prefer the robust move");

    const std::vector<double> empty;
    const std::vector<std::span<const double>> none{empty};
    require(!select_safest(WorstCaseStrategy(), none).has_value(), "moves without replies must give nullopt");
}

// {
//   責務: [test_invalid_inputs_rejected: 不正な alpha と非有限の評価を拒否することを確かめる],
//   処理: [1: alphaが0・負・1超・非有限の場合を試す] [2: 非有限の評価を試す] [3: いずれもinvalid_argumentになるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [例外が出ない場合はruntime_error]
// }
void test_invalid_inputs_rejected() {
    const auto bad_alpha = [](double alpha) {
        try {
            (void)CvarStrategy(alpha);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    require(bad_alpha(0.0), "alpha 0 must be rejected");
    require(bad_alpha(-0.1), "negative alpha must be rejected");
    require(bad_alpha(1.5), "alpha above 1 must be rejected");
    require(bad_alpha(std::numeric_limits<double>::infinity()), "infinite alpha must be rejected");

    const std::vector<double> poisoned{0.1, std::numeric_limits<double>::quiet_NaN()};
    bool thrown = false;
    try {
        (void)WorstCaseStrategy().aggregate(poisoned);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "NaN reply must be rejected");
}

// {
//   責務: [uniform01: 処理系に依らず同じ列になる (0, 1) の一様乱数を作る],
//   処理: [1: 生成器の上位53ビットを使う] [2: 0を避けるため半刻みずらす],
//   引数: [engine: 乱数生成器],
//   戻り値: [value: 0より大きく1より小さい値],
//   副作用: [engine の状態が進む]
// }
double uniform01(std::mt19937_64& engine) {
    return (static_cast<double>(engine() >> 11) + 0.5) * 0x1.0p-53;
}

// {
//   責務: [normal: 処理系に依らない正規乱数を作る],
//   処理: [1: 一様乱数2個に Box-Muller 法を適用する],
//   引数: [engine: 乱数生成器] [mean: 平均] [sigma: 標準偏差],
//   戻り値: [value: 正規乱数],
//   副作用: [engine の状態が進む]
// }
double normal(std::mt19937_64& engine, const double mean, const double sigma) {
    const double radius = std::sqrt(-2.0 * std::log(uniform01(engine)));
    const double angle = 2.0 * 3.14159265358979323846 * uniform01(engine);
    return mean + sigma * radius * std::cos(angle);
}

// {
//   責務: [synthetic_loss_rates: 合成局面で各 alpha の CVaR が選んだ手の敗率の期待値を求める],
//   処理: [1: 候補8手、各20応手の真の評価と、誤差を足した推定値を作る] [2: 同じ局面を全ての alpha に使い、推定値から select_safest で手を選ぶ]
//         [3: 相手が確率 best_reply で最善応手、残りは一様に応手するときの敗率を足し、局面数で割る],
//   引数: [alphas: 比べる CVaR の割合の列] [best_reply: 相手が最善応手を選ぶ確率] [noise: 推定誤差の標準偏差]
//         [threshold: 真の評価が -threshold 未満なら敗けとする値],
//   戻り値: [rates: alphas と同じ順の敗率の期待値],
//   副作用: [なし（乱数の種は固定）]
// }
std::vector<double> synthetic_loss_rates(const std::span<const double> alphas, const double best_reply,
                                         const double noise, const double threshold) {
    constexpr std::size_t kPositions = 2000;
    constexpr std::size_t kMoves = 8;
    constexpr std::size_t kReplies = 20;
    std::mt19937_64 engine(54);
    std::vector<double> totals(alphas.size(), 0.0);
    std::vector<std::vector<double>> estimates(kMoves, std::vector<double>(kReplies));
    std::vector<double> losses(kMoves);
    for (std::size_t position = 0; position < kPositions; ++position) {
        for (std::size_t move = 0; move < kMoves; ++move) {
            const double mean = normal(engine, 0.0, 0.5);
            const double spread = 0.2 + 1.8 * uniform01(engine);
            std::size_t losing = 0;
            for (double& estimate : estimates[move]) {
                const double truth = normal(engine, mean, spread);
                estimate = truth + normal(engine, 0.0, noise);
                losing += truth < -threshold ? 1U : 0U;
            }
            losses[move] = (losing > 0 ? best_reply : 0.0) +
                           (1.0 - best_reply) * static_cast<double>(losing) / static_cast<double>(kReplies);
        }
        const std::vector<std::span<const double>> columns(estimates.begin(), estimates.end());
        for (std::size_t i = 0; i < alphas.size(); ++i) {
            const auto chosen = select_safest(CvarStrategy(alphas[i]), columns);
            require(chosen.has_value(), "synthetic position must have a choice");
            totals[i] += losses[*chosen];
        }
    }
    for (double& total : totals)
        total /= static_cast<double>(kPositions);
    return totals;
}

// {
//   責務: [test_provisional_alpha_is_best_on_synthetic_data: 仮の alpha（#54） が合成データの候補中で敗率最小であることを確かめる],
//   処理: [1: 相手の強さ・推定誤差・敗けの境界の12条件で候補ごとの敗率を平均する] [2: 仮の値（#54）の平均が最小か確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [候補ごとの平均敗率を標準出力へ書く],
//   エラー: [より敗率の低い候補があればruntime_error]
// }
void test_provisional_alpha_is_best_on_synthetic_data() { // 仮の値（#54）
    const std::vector<double> alphas{kProvisionalCvarAlpha, 0.05, 0.2, 0.3, 0.4, 0.5, 0.6, 0.8, 1.0};
    std::vector<double> means(alphas.size(), 0.0);
    for (const double best_reply : {0.25, 0.5, 0.75})
        for (const double noise : {0.5, 1.0})
            for (const double threshold : {1.0, 2.0}) {
                const auto rates = synthetic_loss_rates(alphas, best_reply, noise, threshold);
                for (std::size_t i = 0; i < means.size(); ++i)
                    means[i] += rates[i] / 12.0;
            }
    for (std::size_t i = 0; i < alphas.size(); ++i)
        std::cout << "alpha " << alphas[i] << " loss " << means[i] << '\n';
    for (const double mean : means)
        require(means.front() <= mean, "provisional alpha must minimise the synthetic loss rate"); // 仮の値（#54）
}

} // namespace

int main() {
    try {
        test_worst_case_is_minimum();
        test_cvar_averages_worst_tail();
        test_cvar_bounds_worst_case();
        test_select_safest_prefers_robust_move();
        test_invalid_inputs_rejected();
        test_provisional_alpha_is_best_on_synthetic_data(); // 仮の値（#54）
    } catch (const std::exception& error) {
        std::cerr << "risk_search_strategy_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
