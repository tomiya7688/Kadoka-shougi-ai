#include "kadoka/alpha_beta/risk_backup_search.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>

namespace kadoka::alpha_beta {
namespace {

using shogi::Move;
using shogi::Position;

// 標準偏差の下限（cp）。0 だと調整点が平均だけになり、リスクの区別が消えるため、葉の見積りに小さな床を置く。
constexpr double kStdFloor = 10.0; // 初期値。A/B で決める（#308）
// 時刻を確認するノード数の間隔（2 の冪）。
constexpr std::uint64_t kTimeCheckInterval = 1024;

// { 責務: [RiskState: 1 回の探索で共有する評価関数・ノード数・打ち切りの状態を保持する] }
struct RiskState {
    const Evaluator& evaluator;
    double lambda;
    std::uint64_t nodes = 0;
    std::uint64_t node_limit = 0;
    bool aborted = false;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
};

// {
//   責務: [enter: ノードを 1 つ数え、上限・時間切れなら打ち切りにする],
//   引数: [state: 探索の状態],
//   戻り値: [entered: 入れたら true]
// }
bool enter(RiskState& state) {
    if (state.nodes >= state.node_limit) {
        state.aborted = true;
        return false;
    }
    ++state.nodes;
    if (state.deadline && state.nodes % kTimeCheckInterval == 0 &&
        std::chrono::steady_clock::now() >= *state.deadline) {
        state.aborted = true;
        return false;
    }
    return true;
}

// {
//   責務: [leaf_value: 葉の局面の分布を作る],
//   処理: [1: 評価関数の値を平均にする] [2: 取る手を 1 手指した後の値のうち最大の改善幅を、標準偏差の見積りにする（静止探索の 1 手版）],
//   引数: [position: 葉の局面] [state: 探索の状態],
//   戻り値: [value: 平均と標準偏差]
// }
RiskValue leaf_value(const Position& position, RiskState& state) {
    const double stand = state.evaluator.evaluate(position);
    double swing = 0.0;
    for (const auto& move : shogi::generate_legal_moves(position)) {
        if (position.at(move.to).empty())
            continue;
        const double after = -state.evaluator.evaluate(position.after_move(move));
        swing = std::max(swing, after - stand);
    }
    return RiskValue{stand, std::max(kStdFloor, swing)};
}

// { 責務: [adjusted: 調整点（平均 - lambda * 標準偏差）を返す], 引数: [value: 分布] [lambda: リスク係数], 戻り値: [点] }
double adjusted(const RiskValue& value, double lambda) {
    return value.mean - lambda * value.stddev;
}

// {
//   責務: [risk_negamax: 子の分布のうち調整点が最大のものを選んで引き継ぐ],
//   引数: [position: 局面] [depth: 残りの深さ] [ply: 根からの手数] [state: 探索の状態] [pv: 読み筋の書き込み先（空なら作らない）],
//   戻り値: [value: 手番側の視点の分布]
// }
RiskValue risk_negamax(const Position& position, int depth, int ply, RiskState& state, std::vector<Move>* pv) {
    if (pv)
        pv->clear();
    if (!enter(state))
        return RiskValue{};
    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty())
        return RiskValue{static_cast<double>(-kMateScore + ply), 0.0};
    if (depth == 0)
        return leaf_value(position, state);
    RiskValue best{};
    bool have = false;
    std::vector<Move> child_pv;
    for (const auto& move : moves) {
        const RiskValue child =
            risk_negamax(position.after_move(move), depth - 1, ply + 1, state, pv ? &child_pv : nullptr);
        if (state.aborted)
            return RiskValue{};
        const RiskValue mine{-child.mean, child.stddev};
        if (!have || adjusted(mine, state.lambda) > adjusted(best, state.lambda)) {
            best = mine;
            have = true;
            if (pv) {
                pv->assign(1, move);
                pv->insert(pv->end(), child_pv.begin(), child_pv.end());
            }
        }
    }
    return best;
}

} // namespace

RiskBackupSearch::RiskBackupSearch(const Evaluator& evaluator, double lambda) : evaluator_(evaluator), lambda_(lambda) {
    if (!std::isfinite(lambda))
        throw std::invalid_argument("lambda must be finite");
}

RiskSearchResult RiskBackupSearch::search(const Position& position, const SearchOptions& options) const {
    if (options.max_depth <= 0)
        throw std::invalid_argument("max_depth must be 1 or more");
    if (options.node_limit <= 0)
        throw std::invalid_argument("node_limit must be 1 or more");
    if (options.time_limit_ms && *options.time_limit_ms <= 0)
        throw std::invalid_argument("time_limit_ms must be 1 or more");
    RiskState state{evaluator_, lambda_, 0, static_cast<std::uint64_t>(options.node_limit), false};
    if (options.time_limit_ms)
        state.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(*options.time_limit_ms);
    RiskSearchResult result;
    const auto root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        result.value = RiskValue{static_cast<double>(-kMateScore), 0.0};
        return result;
    }
    for (int depth = 1; depth <= options.max_depth; ++depth) {
        std::vector<RiskCandidate> candidates;
        bool done = true;
        for (const auto& move : root_moves) {
            std::vector<Move> child_pv;
            const RiskValue child = risk_negamax(position.after_move(move), depth - 1, 1, state, &child_pv);
            if (state.aborted) {
                done = false;
                break;
            }
            RiskCandidate candidate;
            candidate.move = move;
            candidate.value = RiskValue{-child.mean, child.stddev};
            candidate.pv.push_back(move);
            candidate.pv.insert(candidate.pv.end(), child_pv.begin(), child_pv.end());
            candidates.push_back(std::move(candidate));
        }
        if (!done)
            break;
        std::stable_sort(candidates.begin(), candidates.end(), [&](const RiskCandidate& a, const RiskCandidate& b) {
            return adjusted(a.value, lambda_) > adjusted(b.value, lambda_);
        });
        result.candidates = std::move(candidates);
        result.depth_reached = depth;
    }
    if (result.candidates.empty()) {
        // 深さ 1 も終わらなかった時は、合法手の先頭を返す。
        RiskCandidate fallback;
        fallback.move = root_moves.front();
        fallback.value = RiskValue{static_cast<double>(state.evaluator.evaluate(position)), kStdFloor};
        fallback.pv.push_back(fallback.move);
        result.candidates.push_back(fallback);
    }
    result.best_move = result.candidates.front().move;
    result.value = result.candidates.front().value;
    result.nodes = state.nodes;
    return result;
}

} // namespace kadoka::alpha_beta
