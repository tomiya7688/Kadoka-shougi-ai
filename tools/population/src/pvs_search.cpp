#include "kadoka/population/pvs_search.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <chrono>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

namespace kadoka::population {

namespace {

constexpr int kInfinity = 2 * alpha_beta::kMateScore;
constexpr std::uint64_t kTimeCheckInterval = 1024;

/* {
  "責務": "PvsState: 探索中の評価関数・ノード数・打ち切りの状態を保持する",
  "フィールド": {
    "evaluator": "葉の評価関数（参照）",
    "nodes": "数えたノード数",
    "node_limit": "ノード数の上限",
    "deadline": "時間の期限（空なら時間制限なし）",
    "aborted": "上限に達して打ち切られたか"
  }
} */
struct PvsState {
    const alpha_beta::Evaluator& evaluator;
    std::uint64_t nodes{0};
    std::uint64_t node_limit{0};
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    bool aborted{false};
};

/* {
  "責務": "enter_node: 1ノードを数え、上限に達したら打ち切りの状態にする",
  "処理": ["1: ノード数を1増やす", "2: ノード上限か時間上限を超えたら aborted にする"],
  "引数": {"state": "探索の状態"},
  "戻り値": "探索を続けてよければ true",
  "副作用": "state のノード数と aborted が変わる",
  "エラー": "なし"
} */
bool enter_node(PvsState& state) {
    if (state.aborted)
        return false;
    ++state.nodes;
    if (state.nodes > state.node_limit) {
        state.aborted = true;
        return false;
    }
    if (state.deadline && state.nodes % kTimeCheckInterval == 0 &&
        std::chrono::steady_clock::now() >= *state.deadline) {
        state.aborted = true;
        return false;
    }
    return true;
}

/* {
  "責務": "order_captures_first: 取る手を先に並べて枝の打ち切りを早める",
  "処理": ["1: 行き先に駒がある手を前に、残りを後ろに安定に並べ替える"],
  "引数": {"position": "並べる局面", "moves": "合法手（並べ替える）"},
  "戻り値": "なし",
  "副作用": "moves の順序が変わる",
  "エラー": "なし"
} */
void order_captures_first(const shogi::Position& position, std::vector<shogi::Move>& moves) {
    std::stable_partition(moves.begin(), moves.end(),
                          [&](const shogi::Move& move) { return !position.at(move.to).empty(); });
}

/* {
  "責務": "pvs: fail-hard の主変化探索で、手番側の視点の評価値を返す",
  "処理": ["1: ノードを数える", "2: 合法手が無ければ詰み点を返す", "3: 深さ0なら評価関数の値を返す", "4: 最初の手は全窓、以降はゼロ窓で探索し、窓の中なら全窓で再探索する"],
  "引数": {"position": "局面", "depth": "残りの深さ", "alpha": "下限", "beta": "上限", "ply": "根からの手数", "state": "探索の状態"},
  "戻り値": "評価値（窓の外なら窓の端）",
  "副作用": "探索状態のノード数や打ち切りの状態が変わる",
  "エラー": "なし"
} */
int pvs(const shogi::Position& position, int depth, int alpha, int beta, int ply, PvsState& state) {
    if (!enter_node(state))
        return alpha;
    auto moves = shogi::generate_legal_moves(position);
    if (moves.empty())
        return -alpha_beta::kMateScore + ply;
    if (depth == 0)
        return state.evaluator.evaluate(position);

    order_captures_first(position, moves);
    bool first = true;
    for (const auto& move : moves) {
        const shogi::Position child = position.after_move(move);
        int score = 0;
        if (first) {
            score = -pvs(child, depth - 1, -beta, -alpha, ply + 1, state);
        } else {
            score = -pvs(child, depth - 1, -alpha - 1, -alpha, ply + 1, state);
            if (!state.aborted && score > alpha && score < beta)
                score = -pvs(child, depth - 1, -beta, -alpha, ply + 1, state);
        }
        if (state.aborted)
            return alpha;
        if (score >= beta)
            return beta;
        if (score > alpha)
            alpha = score;
        first = false;
    }
    return alpha;
}

} // namespace

/* {
  "責務": "pvs_search: 評価関数を葉に使う反復深化の主変化探索で、局面の最善手と評価値を求める",
  "処理": ["1: 設定を検証する", "2: 深さを1から順に、根の最初の手は全窓、以降はゼロ窓で探索する", "3: 上限に達した深さの結果は捨てる。完了した深さが無ければ、読めた最善手か合法手の先頭を返す"],
  "引数": {"evaluator": "葉の評価関数", "position": "探索する局面（変更しない）", "options": "深さ・ノード数・時間の上限"},
  "戻り値": "最善手・評価値・完了した深さ・ノード数",
  "副作用": "なし",
  "エラー": "上限が1未満なら std::invalid_argument"
} */
alpha_beta::SearchResult pvs_search(const alpha_beta::Evaluator& evaluator, const shogi::Position& position,
                                    const alpha_beta::SearchOptions& options) {
    if (options.max_depth < 1)
        throw std::invalid_argument("max_depth must be 1 or more");
    if (options.node_limit < 1)
        throw std::invalid_argument("node_limit must be 1 or more");
    if (options.time_limit_ms && *options.time_limit_ms <= 0)
        throw std::invalid_argument("time_limit_ms must be 1 or more");

    PvsState state{evaluator, 0, static_cast<std::uint64_t>(options.node_limit), std::nullopt, false};
    if (options.time_limit_ms)
        state.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(*options.time_limit_ms);

    alpha_beta::SearchResult result;
    auto root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        result.score = -alpha_beta::kMateScore;
        result.nodes = state.nodes;
        return result;
    }

    for (int depth = 1; depth <= options.max_depth; ++depth) {
        PvsState iteration{evaluator, state.nodes, state.node_limit, state.deadline, false};
        std::optional<shogi::Move> best_move;
        int best_score = -kInfinity;
        order_captures_first(position, root_moves);
        bool first = true;
        for (const auto& move : root_moves) {
            const shogi::Position child = position.after_move(move);
            int score = 0;
            if (first) {
                score = -pvs(child, depth - 1, -kInfinity, kInfinity, 1, iteration);
            } else {
                score = -pvs(child, depth - 1, -best_score - 1, -best_score, 1, iteration);
                if (!iteration.aborted && score > best_score)
                    score = -pvs(child, depth - 1, -kInfinity, -best_score, 1, iteration);
            }
            if (iteration.aborted)
                break;
            if (!best_move || score > best_score) {
                best_score = score;
                best_move = move;
            }
            first = false;
        }
        state.nodes = iteration.nodes;
        if (iteration.aborted) {
            // 完了した深さが無いまま打ち切られた時は、読めた最善手か合法手の先頭を入れ、合法手があるのに手が空になるのを防ぐ
            if (!result.best_move)
                result.best_move = best_move ? *best_move : root_moves.front();
            break;
        }
        result.best_move = best_move;
        result.score = best_score;
        result.depth_reached = depth;
    }
    result.nodes = state.nodes;
    return result;
}

} // namespace kadoka::population
