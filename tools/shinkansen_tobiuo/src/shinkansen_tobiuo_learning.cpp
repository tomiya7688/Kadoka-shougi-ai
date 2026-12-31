#include "kadoka/tobiuo/shinkansen_tobiuo_learning.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <stdexcept>
#include <utility>

namespace kadoka::tobiuo {

namespace {

// 重みの数（候補幅・合法手数・候補差・定数項）
constexpr std::size_t kWeights = 4;

// 正規方程式が退化しないための微小な正則化（#327 仮）
constexpr double kRidge = 1e-9; // #327 仮

} // namespace

// {
//   責務: [make_teacher_sample: 候補手の特徴量と実測の費用から教師標本を作る],
//   処理: [1: 応手ごとに自分の手の値から特徴量を求める] [2: 同じ応手の後を αβ 探索してノード数を平均する],
//   引数: [position: 局面] [move: 候補手] [config: 設定] [teacher_depth: 教師の深さ],
//   戻り値: [sample: 教師標本],
//   副作用: [なし],
//   エラー: [teacher_depth が1未満なら std::invalid_argument]
// }
TeacherSample make_teacher_sample(const shogi::Position& position, const shogi::Move& move, const TobiuoConfig& config,
                                  int teacher_depth) {
    if (teacher_depth < 1) {
        throw std::invalid_argument("teacher_depth must be at least 1");
    }
    const alpha_beta::MaterialEvaluator evaluator;
    const alpha_beta::AlphaBetaSearch search(evaluator);
    alpha_beta::SearchOptions options;
    options.max_depth = teacher_depth;

    TeacherSample sample;
    const shogi::Position child = position.after_move(move);
    const auto replies = shogi::generate_legal_moves(child);
    for (const shogi::Move& reply : replies) {
        const shogi::Position grand = child.after_move(reply);
        std::vector<int> values;
        for (const shogi::Move& own : shogi::generate_legal_moves(grand)) {
            values.push_back(-evaluator.evaluate(grand.after_move(own)));
        }
        if (values.empty()) {
            continue;
        }
        std::sort(values.begin(), values.end(), std::greater<int>());
        const int floor = values.front() - config.width_tolerance_cp;
        sample.features.expected_width += static_cast<double>(
            std::count_if(values.begin(), values.end(), [floor](int value) { return value >= floor; }));
        sample.features.expected_branch += static_cast<double>(values.size());
        // 候補差は Engine の特徴量と同じ上限（1000）で丸める
        sample.features.expected_gap += values.size() < 2 ? 1000 : std::min(values[0] - values[1], 1000);
        sample.future_compute += static_cast<double>(search.search(grand, options).nodes);
    }
    if (!replies.empty()) {
        const auto count = static_cast<double>(replies.size());
        sample.features.expected_width /= count;
        sample.features.expected_branch /= count;
        sample.features.expected_gap /= count;
        sample.features.replies = replies.size();
        sample.future_compute /= count;
    }
    return sample;
}

// {
//   責務: [fit_self_complexity_weights: 教師標本へ線形の重みを当てはめる],
//   処理: [1: 予測式と同じ入力の形で正規方程式を作る] [2: 部分ピボット付きの消去法で解く],
//   引数: [samples: 教師標本] [base: 元の設定],
//   戻り値: [config: 重みを置き換えた設定],
//   副作用: [なし],
//   エラー: [標本が4件未満か future_discount が0なら std::invalid_argument]
// }
TobiuoConfig fit_self_complexity_weights(const std::vector<TeacherSample>& samples, const TobiuoConfig& base) {
    if (samples.size() < kWeights || base.future_discount <= 0.0) {
        throw std::invalid_argument("fit needs at least four samples and a positive future_discount");
    }
    std::array<std::array<double, kWeights + 1>, kWeights> system{};
    for (const TeacherSample& sample : samples) {
        const std::array<double, kWeights> x = {sample.features.expected_width,
                                                base.future_discount * sample.features.expected_branch,
                                                -sample.features.expected_gap, 1.0};
        for (std::size_t row = 0; row < kWeights; ++row) {
            for (std::size_t col = 0; col < kWeights; ++col) {
                system[row][col] += x[row] * x[col];
            }
            system[row][kWeights] += x[row] * sample.future_compute;
        }
    }
    for (std::size_t i = 0; i < kWeights; ++i) {
        system[i][i] += kRidge;
    }
    for (std::size_t col = 0; col < kWeights; ++col) {
        std::size_t pivot = col;
        for (std::size_t row = col + 1; row < kWeights; ++row) {
            if (std::abs(system[row][col]) > std::abs(system[pivot][col])) {
                pivot = row;
            }
        }
        std::swap(system[col], system[pivot]);
        for (std::size_t row = 0; row < kWeights; ++row) {
            if (row == col) {
                continue;
            }
            const double factor = system[row][col] / system[col][col];
            for (std::size_t k = col; k <= kWeights; ++k) {
                system[row][k] -= factor * system[col][k];
            }
        }
    }
    TobiuoConfig fitted = base;
    fitted.weight_width = system[0][kWeights] / system[0][0];
    fitted.weight_branch = system[1][kWeights] / system[1][1];
    fitted.weight_gap = system[2][kWeights] / system[2][2];
    fitted.bias = system[3][kWeights] / system[3][3];
    return fitted;
}

// {
//   責務: [mean_prediction_error: 予測の平均絶対誤差を返す],
//   引数: [samples: 教師標本] [config: 重み],
//   戻り値: [error: 平均絶対誤差],
//   処理: [1: 差の絶対値を足して件数で割る]
// }
double mean_prediction_error(const std::vector<TeacherSample>& samples, const TobiuoConfig& config) {
    if (samples.empty()) {
        return 0.0;
    }
    double total = 0.0;
    for (const TeacherSample& sample : samples) {
        total +=
            std::abs(predict_self_complexity(sample.features, config, TobiuoVariant::Official) - sample.future_compute);
    }
    return total / static_cast<double>(samples.size());
}

} // namespace kadoka::tobiuo
