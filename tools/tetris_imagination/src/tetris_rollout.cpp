#include "kadoka/tetris/tetris_rollout.hpp"

#include "kadoka/tetris/tetris_state.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <vector>

namespace kadoka::tetris {

BoardFeatures extract_features(const TetrisState& state) {
    /* 各列の高さ（一番上の埋まったマスの行 + 1）を求める */
    std::vector<int> heights(kBoardWidth, 0);
    BoardFeatures features;
    for (int x = 0; x < kBoardWidth; ++x) {
        for (int y = kBoardHeight - 1; y >= 0; --y) {
            if (((state.rows[static_cast<std::size_t>(y)] >> x) & 1u) != 0) {
                heights[static_cast<std::size_t>(x)] = y + 1;
                break;
            }
        }
        /* 一番上の埋まったマスより下の空マスは穴になる */
        const int top = heights[static_cast<std::size_t>(x)];
        for (int y = 0; y < top; ++y) {
            if (((state.rows[static_cast<std::size_t>(y)] >> x) & 1u) == 0) {
                ++features.holes;
            }
        }
        features.aggregate_height += top;
        features.max_height = std::max(features.max_height, top);
    }
    /* 隣り合う列の高さの差を足す */
    for (int x = 0; x + 1 < kBoardWidth; ++x) {
        features.bumpiness += std::abs(heights[static_cast<std::size_t>(x)] - heights[static_cast<std::size_t>(x + 1)]);
    }
    return features;
}

double evaluate_board(const BoardFeatures& features, const EvaluationWeights& weights) {
    /* 盤面の特徴量を重みで足し合わせる（消した行の加点は呼び出し側で加える） */
    return weights.aggregate_height * features.aggregate_height + weights.holes * features.holes +
           weights.bumpiness * features.bumpiness;
}

RolloutResult run_real_rollout(const TetrisState& start, std::size_t depth, const EvaluationWeights& weights) {
    RolloutResult result;
    result.final_state = start;

    for (std::size_t step = 0; step < depth; ++step) {
        if (result.final_state.game_over) {
            break;
        }
        const std::vector<Placement> placements = legal_placements(result.final_state);
        if (placements.empty()) {
            /* 置ける手が無ければ、これ以上は進められない */
            result.final_state.game_over = true;
            break;
        }

        /* 候補ごとに実際のシミュレータで試し、評価値が最も高い結果を残す */
        std::optional<double> best_score;
        std::optional<TetrisState> best_state;
        int best_lines = 0;
        for (const Placement& placement : placements) {
            TetrisState trial = result.final_state;
            const StepResult applied = apply_placement(trial, placement);
            ++result.real_steps;
            /* 消した行の加点と、置いた後の盤面の評価値を足す */
            const double score =
                weights.lines * applied.lines_cleared + evaluate_board(extract_features(trial), weights);
            /* 同点は列挙順が先の手を残す */
            if (!best_score.has_value() || score > *best_score) {
                best_score = score;
                best_state = trial;
                best_lines = applied.lines_cleared;
            }
        }

        result.final_state = *best_state;
        result.total_lines += static_cast<std::uint64_t>(best_lines);
        ++result.steps;
    }

    result.game_over = result.final_state.game_over;
    return result;
}

} /* namespace kadoka::tetris */
