#include "kadoka/doors/doors_engine.hpp"

#include "kadoka/doors/doors_input.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::doors {

namespace {

/*
{
  "責務": { "to_score_cp": "手番側から見た価値 [-1, 1] を評価値 cp へ換算する" },
  "引数": { "value": "価値" },
  "戻り値": { "score": "換算した評価値。四捨五入した整数" }
}
*/
std::int32_t to_score_cp(double value) {
    return static_cast<std::int32_t>(std::lround(value * static_cast<double>(kDoorsScoreScaleCp)));
}

/*
{
  "責務": { "terminal_value": "終端局面を、指定した手番から見た価値へ変換する" },
  "処理": [
    "勝者が指定の手番なら 1、敗者なら -1",
    "どちらでもない（引分など）なら 0"
  ],
  "引数": {
    "terminal": "Core の終端判定結果",
    "side": "価値を見る手番"
  },
  "戻り値": { "value": "指定の手番から見た価値" }
}
*/
double terminal_value(const TerminalPositionResult& terminal, Color side) {
    if (terminal.winner && *terminal.winner == side) {
        return 1.0;
    }
    if (terminal.loser && *terminal.loser == side) {
        return -1.0;
    }
    return 0.0;
}

/*
{
  "責務": { "rank_by_policy": "合法手の添字を方策 logit の高い順に並べる" },
  "処理": [
    "各合法手の方策添字の logit を求める",
    "logit の降順に並べる。同点は合法手の列挙順（添字の小さい順）"
  ],
  "引数": {
    "logits": "方策 logit（次元 kPolicyDim）",
    "moves": "合法手"
  },
  "戻り値": { "order": "moves の添字を方策の高い順に並べた列" }
}
*/
std::vector<std::size_t> rank_by_policy(const std::vector<float>& logits, const std::vector<Move>& moves) {
    std::vector<std::size_t> order(moves.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    std::stable_sort(order.begin(), order.end(), [&](std::size_t lhs, std::size_t rhs) {
        return logits[policy_index(moves[lhs])] > logits[policy_index(moves[rhs])];
    });
    return order;
}

} // namespace

/*
{
  "責務": { "DirectPolicyEngine": "ネットワークを受け取って Engine を作る" },
  "引数": { "network": "使う未学習または学習済みのネットワーク" }
}
*/
DirectPolicyEngine::DirectPolicyEngine(DoorsNetwork network) : network_(std::move(network)) {}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "doors_direct_policy" }
}
*/
std::string DirectPolicyEngine::name() const {
    return "doors_direct_policy";
}

/*
{
  "責務": { "search": "1 回の順伝播の方策で合法手を 1 つ選ぶ" },
  "処理": [
    "根が終端なら指さずに info へ理由を書く",
    "合法手が無ければ指さずに info へ理由を書く",
    "低水準入力を作り、順伝播して合法手の方策 logit の最大を選ぶ"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "使わない（探索は 1 回の順伝播だけ）"
  },
  "戻り値": {
    "result": "best_move は合法手。nodes は 1。score_cp は根の価値の換算。info は停止理由"
  },
  "副作用": { "状態": "なし" }
}
*/
SearchResult DirectPolicyEngine::search(const Position& position, const SearchLimits& /*limits*/) {
    SearchResult result;
    if (adjudicate_terminal_position(position).status != TerminalPositionStatus::Ongoing) {
        result.info = "doors_direct_policy stop=terminal";
        return result;
    }
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        result.info = "doors_direct_policy stop=no_legal_moves";
        return result;
    }

    const DoorsNetwork::Output output = network_.forward(encode_low_level_input(position));
    const std::vector<std::size_t> order = rank_by_policy(output.policy_logits, moves);
    result.best_move = moves[order.front()];
    result.score_cp = to_score_cp(output.value);
    result.nodes = 1;
    result.info = "doors_direct_policy stop=policy_argmax";
    return result;
}

/*
{
  "責務": { "PolicyValueSearchEngine": "ネットワークと既定の予算を受け取って Engine を作る" },
  "引数": {
    "network": "使うネットワーク",
    "default_node_limit": "node_limit が無いときの予算。1 以上（初期値、#320）"
  },
  "エラー": { "std::invalid_argument": "default_node_limit が 0" }
}
*/
PolicyValueSearchEngine::PolicyValueSearchEngine(DoorsNetwork network, std::uint64_t default_node_limit)
    : network_(std::move(network)), default_node_limit_(default_node_limit) {
    if (default_node_limit == 0) {
        throw std::invalid_argument("doors default node limit must be positive");
    }
}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "doors_policy_value_search" }
}
*/
std::string PolicyValueSearchEngine::name() const {
    return "doors_policy_value_search";
}

/*
{
  "責務": { "search": "固定予算の方策と価値の探索で合法手を 1 つ選ぶ" },
  "処理": [
    "根が終端、または合法手が無ければ指さずに理由を info へ書く",
    "予算 = limits.node_limit、無ければ既定の予算。0 なら std::invalid_argument",
    "根の順伝播で方策を得て、候補を方策の順に並べる",
    "予算 1 なら方策の先頭を返す",
    "候補の子局面を予算の残りの数だけ評価し、子の価値（子の手番から見た値）を反転した値を候補の点とする。子が終端なら Core の判定を使い、順伝播を消費しない",
    "点が最大の候補を返す。同点は方策の順で先のもの"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "node_limit は順伝播の回数の上限。time_limit と depth_limit は使わない"
  },
  "戻り値": {
    "result": "best_move は合法手。nodes は使った順伝播の回数（予算以下）。score_cp は選んだ候補の点を cp へ換算した値。info は停止理由と予算"
  },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "node_limit が 0" }
}
*/
SearchResult PolicyValueSearchEngine::search(const Position& position, const SearchLimits& limits) {
    SearchResult result;
    if (adjudicate_terminal_position(position).status != TerminalPositionStatus::Ongoing) {
        result.info = "doors_policy_value_search stop=terminal";
        return result;
    }
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        result.info = "doors_policy_value_search stop=no_legal_moves";
        return result;
    }
    const std::uint64_t budget = limits.node_limit.value_or(default_node_limit_);
    if (budget == 0) {
        throw std::invalid_argument("doors node limit must be positive");
    }

    // 根の順伝播（予算 1 回目）
    const DoorsNetwork::Output root = network_.forward(encode_low_level_input(position));
    const std::vector<std::size_t> order = rank_by_policy(root.policy_logits, moves);
    std::uint64_t nodes = 1;
    result.depth = 1;

    if (budget == 1) {
        result.best_move = moves[order.front()];
        result.score_cp = to_score_cp(root.value);
        result.nodes = nodes;
        result.info = "doors_policy_value_search stop=budget budget=1";
        return result;
    }

    // 予算の残りで方策の上位候補の子局面を評価する
    const std::size_t candidates = static_cast<std::size_t>(std::min<std::uint64_t>(budget - 1, moves.size()));
    double best_point = -std::numeric_limits<double>::infinity();
    std::size_t best_index = order.front();
    for (std::size_t rank = 0; rank < candidates; ++rank) {
        const std::size_t index = order[rank];
        const Position child = position.after_move(moves[index]);
        const Color child_side = child.side_to_move();
        double child_value = 0.0;
        const TerminalPositionResult child_terminal = adjudicate_terminal_position(child);
        if (child_terminal.status != TerminalPositionStatus::Ongoing) {
            // 終端は Core の判定を使い、順伝播を消費しない
            child_value = terminal_value(child_terminal, child_side);
        } else {
            child_value = static_cast<double>(network_.forward_value(encode_low_level_input(child)));
            ++nodes;
        }
        // 子の手番から見た価値を、根の手番から見た点へ反転する
        const double point = -child_value;
        if (point > best_point) {
            best_point = point;
            best_index = index;
        }
    }

    result.best_move = moves[best_index];
    result.score_cp = to_score_cp(best_point);
    result.nodes = nodes;
    result.info = "doors_policy_value_search stop=budget budget=" + std::to_string(budget) +
                  " candidates=" + std::to_string(candidates);
    return result;
}

} // namespace kadoka::shogi::doors
