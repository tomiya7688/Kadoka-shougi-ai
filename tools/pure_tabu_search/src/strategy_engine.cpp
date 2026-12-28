#include "kadoka/tabu/strategy_engine.hpp"

#include "core_rules.hpp"
#include "kadoka/movegen.hpp"

#include <memory>
#include <vector>

namespace kadoka::tabu {

namespace {

// {
//   責務: [move_key: 指し手を移動元・移動先・打つ駒・成りの識別子にする],
//   引数: [move: 指し手],
//   戻り値: [識別子],
//   処理: [1: 各要素を桁に分けて詰める]
// }
std::uint64_t move_key(const shogi::Move& move) {
    const auto square = [](const shogi::Square& s) {
        return static_cast<std::uint64_t>(s.file) * 16U + static_cast<std::uint64_t>(s.rank);
    };
    const std::uint64_t from = move.from ? square(*move.from) + 1U : 0U;
    return (from << 24U) | (square(move.to) << 8U) | (static_cast<std::uint64_t>(move.drop_piece) << 1U) |
           (move.promote ? 1U : 0U);
}

// {
//   責務: [Expanded: 展開した根の応手・返し手の指し手と局面を保持する],
//   フィールド: [root: 探索へ渡す応手一覧] [positions: 応手後の局面] [answers: 応手ごとの返し手]
// }
struct Expanded {
    StrategyRoot root{};
    std::vector<shogi::Position> positions{};
    std::vector<std::vector<shogi::Move>> answers{};
};

} // namespace

// {
//   責務: [PureTabuStrategyEngine: 設定を検査して保持する],
//   引数: [options: 設定],
//   戻り値: [探索器],
//   エラー: [answer_neighborhood か default_node_limit が0ならinvalid_argument]
// }
PureTabuStrategyEngine::PureTabuStrategyEngine(PureTabuStrategyOptions options) : options_(options) {
    if (options_.search.answer_neighborhood == 0 || options_.default_node_limit == 0) {
        throw std::invalid_argument("answer_neighborhood and default_node_limit must be at least 1");
    }
}

// {
//   責務: [name: 表示名を返す],
//   戻り値: [name: "pure_tabu_strategy"]
// }
std::string PureTabuStrategyEngine::name() const {
    return "pure_tabu_strategy";
}

// {
//   責務: [search: 1局面の履歴で履歴つき探索を呼ぶ],
//   引数: [position: 局面] [limits: 制限],
//   戻り値: [探索結果],
//   処理: [1: 履歴を作って委譲する]
// }
shogi::SearchResult PureTabuStrategyEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    const std::vector<shogi::Position> history{position};
    return search(shogi::SearchRequest{position, limits, {history}});
}

// {
//   責務: [search: 戦略表現のTabu Searchで根の手を選ぶ],
//   処理: [1: 履歴を検証し、浅いdepth_limitは対照へ委譲する] [2: 合法手と予算を用意する] [3: 応手の展開と葉の評価をcallbackにする]
//   [4: 結果を変換し、未評価なら合法fallbackを返す],
//   引数: [request: 局面・制限・履歴],
//   戻り値: [探索結果],
//   副作用: [last_ を更新する],
//   エラー: [履歴が不正ならinvalid_argument]
// }
shogi::SearchResult PureTabuStrategyEngine::search(const shogi::SearchRequest& request) {
    detail::check_history(request);
    const auto& limits = request.limits;
    if (limits.depth_limit && *limits.depth_limit > 0 && *limits.depth_limit < 3) {
        PureTabuOptions control;
        control.seed = options_.search.seed;
        return PureTabuSearchEngine(control).search(request);
    }

    auto budget = detail::make_budget(limits, options_.default_node_limit);
    shogi::SearchResult out;
    last_ = StrategyResult{};
    const auto root_moves = shogi::generate_legal_moves(request.position);
    if (root_moves.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = "pure_tabu_strategy no_legal_moves";
        return out;
    }

    const alpha_beta::MaterialEvaluator evaluator;
    std::vector<shogi::Position> path(request.history.positions.begin(), request.history.positions.end());
    std::vector<std::unique_ptr<Expanded>> expanded(root_moves.size());

    StrategyProblem problem;
    problem.root_count = root_moves.size();
    problem.should_stop = [&budget] { return budget.timed_out(); };
    problem.related = [&root_moves](std::size_t lhs, std::size_t rhs) {
        const shogi::Move& a = root_moves[lhs];
        const shogi::Move& b = root_moves[rhs];
        const bool same_piece =
            a.from && b.from ? *a.from == *b.from : !a.from && !b.from && a.drop_piece == b.drop_piece;
        return same_piece || a.to == b.to;
    };
    // 根の手の後の応手と返し手を作る。終局は応手側・根側の値として持つ
    problem.expand = [&](std::size_t index) -> const StrategyRoot* {
        if (!budget.take()) {
            return nullptr;
        }
        auto data = std::make_unique<Expanded>();
        const shogi::Position child = request.position.after_move(root_moves[index]);
        path.push_back(child);
        const auto replies = shogi::generate_legal_moves(child);
        if (const auto repeated = detail::repetition_value(path, 1)) {
            data->root.terminal = -*repeated;
        } else if (replies.empty()) {
            data->root.terminal = alpha_beta::kMateScore - 1;
        } else {
            for (const auto& reply_move : replies) {
                if (!budget.take()) {
                    path.pop_back();
                    return nullptr;
                }
                const shogi::Position after = child.after_move(reply_move);
                path.push_back(after);
                StrategyReply reply;
                reply.key = move_key(reply_move);
                auto answers = shogi::generate_legal_moves(after);
                if (const auto repeated_reply = detail::repetition_value(path, 2)) {
                    reply.terminal = *repeated_reply;
                } else if (answers.empty()) {
                    reply.terminal = -alpha_beta::kMateScore + 2;
                } else {
                    for (const auto& answer : answers) {
                        reply.answer_keys.push_back(move_key(answer));
                    }
                }
                path.pop_back();
                data->root.replies.push_back(std::move(reply));
                data->positions.push_back(after);
                data->answers.push_back(std::move(answers));
            }
        }
        path.pop_back();
        expanded[index] = std::move(data);
        return &expanded[index]->root;
    };
    // 3手後の局面を根の手番側の値で返す
    problem.leaf = [&](std::size_t index, std::size_t reply, std::size_t answer) -> std::optional<int> {
        if (!budget.take()) {
            return std::nullopt;
        }
        const Expanded& data = *expanded[index];
        const shogi::Position leaf_position = data.positions[reply].after_move(data.answers[reply][answer]);
        path.push_back(request.position.after_move(root_moves[index]));
        path.push_back(data.positions[reply]);
        path.push_back(leaf_position);
        const auto repeated = detail::repetition_value(path, 3);
        path.resize(path.size() - 3);
        if (repeated) {
            return -*repeated;
        }
        if (shogi::generate_legal_moves(leaf_position).empty()) {
            return alpha_beta::kMateScore - 3;
        }
        return -evaluator.evaluate(leaf_position);
    };

    last_ = run_strategy_search(problem, options_.search);
    out.nodes = budget.nodes;
    const char* stop = "iteration_limit";
    if (budget.out_of_time) {
        stop = "time_limit";
    } else if (last_.stop == StrategyStop::BudgetExhausted) {
        stop = "node_limit";
    } else if (last_.stop == StrategyStop::SpaceExhausted) {
        stop = "space_exhausted";
    }
    if (last_.best_root) {
        out.best_move = root_moves[*last_.best_root];
        out.score_cp = last_.best_value;
        out.depth = 3;
        out.info = std::string("pure_tabu_strategy stop=") + stop;
    } else {
        // どの根も全応手を評価できていないので、評価済みとは扱わず合法手の先頭を返す
        out.best_move = root_moves.front();
        out.info = std::string("pure_tabu_strategy stop=fallback cause=") + stop;
    }
    out.info += " seed=" + std::to_string(options_.search.seed) + " iterations=" + std::to_string(last_.iterations) +
                " evaluations=" + std::to_string(last_.evaluations) + " revisits=" + std::to_string(last_.revisits) +
                " escapes=" + std::to_string(last_.escapes);
    return out;
}

} // namespace kadoka::tabu
