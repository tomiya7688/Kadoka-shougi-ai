#include "kadoka/pure_decision_transformer/decision_transformer.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::pure_decision_transformer {
namespace {

// 手番が 0 か 1 であることを確かめる。範囲外なら例外を投げる。
void require_side(int side) {
    if (side != 0 && side != 1) {
        throw std::invalid_argument("手番は 0 か 1 でなければなりません");
    }
}

// 割引率が 0 以上 1 以下で有限であることを確かめる。
void require_discount(double discount) {
    if (!std::isfinite(discount) || discount < 0.0 || discount > 1.0) {
        throw std::invalid_argument("割引率は 0 以上 1 以下の有限値でなければなりません");
    }
}

// 指定した手番の視点での終局の報酬（勝ち +1、負け -1、引き分け 0）を返す。
double terminal_reward(int side, GameResult result) {
    if (result == GameResult::kDraw) {
        return 0.0;
    }
    const int winner = result == GameResult::kSide0Win ? 0 : 1;
    return side == winner ? 1.0 : -1.0;
}

} // namespace

std::vector<double> compute_return_to_go(const std::vector<DecisionStep>& steps, GameResult result, double discount) {
    if (steps.empty()) {
        throw std::invalid_argument("手列が空です");
    }
    require_discount(discount);
    for (const DecisionStep& step : steps) {
        require_side(step.side);
    }

    const std::size_t last = steps.size() - 1;
    std::vector<double> returns(steps.size(), 0.0);
    // 最後の手に終局の報酬を置く。途中の手の報酬は 0。
    returns[last] = terminal_reward(steps[last].side, result);
    // 終局から前へ累積する。手番が変わる手では、次の手の視点の値を符号反転する。
    for (std::size_t t = last; t > 0; --t) {
        const std::size_t prev = t - 1;
        const double sign = steps[prev].side == steps[t].side ? 1.0 : -1.0;
        returns[prev] = discount * sign * returns[t];
    }
    return returns;
}

std::vector<ContextToken> build_conditioned_context(const std::vector<DecisionStep>& history,
                                                    const std::vector<double>& current_state,
                                                    const DecisionTransformerConfig& config) {
    if (config.context_length == 0) {
        throw std::invalid_argument("文脈長は 1 以上でなければなりません");
    }
    if (!std::isfinite(config.target_return)) {
        throw std::invalid_argument("目標 return は有限値でなければなりません");
    }
    for (const DecisionStep& step : history) {
        if (step.state.size() != current_state.size()) {
            throw std::invalid_argument("局面の特徴量の次元が一致しません");
        }
    }

    // 過去の手は末尾の (context_length - 1) 個だけを使う。
    const std::size_t past_count = config.context_length - 1;
    const std::size_t first = history.size() > past_count ? history.size() - past_count : 0;

    std::vector<ContextToken> tokens;
    tokens.reserve(history.size() - first + 1);
    for (std::size_t i = first; i < history.size(); ++i) {
        ContextToken token;
        token.return_to_go = config.target_return;
        token.state = history[i].state;
        token.action = history[i].action;
        tokens.push_back(std::move(token));
    }
    // 現在の局面の token は指し手が未確定のため kUnknownAction にする。
    ContextToken current;
    current.return_to_go = config.target_return;
    current.state = current_state;
    current.action = kUnknownAction;
    tokens.push_back(std::move(current));
    return tokens;
}

int select_conditioned_action(const std::vector<ActionCandidate>& candidates) {
    bool found = false;
    int best_action = kUnknownAction;
    double best_score = 0.0;
    for (const ActionCandidate& candidate : candidates) {
        if (!std::isfinite(candidate.score)) {
            throw std::invalid_argument("評価値は有限値でなければなりません");
        }
        if (!candidate.legal) {
            continue;
        }
        if (candidate.action < 0) {
            throw std::invalid_argument("合法な指し手の ID は 0 以上でなければなりません");
        }
        // 同点は先に現れた候補を残すため、厳密な大小で比べる。
        if (!found || candidate.score > best_score) {
            found = true;
            best_score = candidate.score;
            best_action = candidate.action;
        }
    }
    if (!found) {
        throw std::invalid_argument("合法な候補がありません");
    }
    return best_action;
}

} // namespace kadoka::pure_decision_transformer
