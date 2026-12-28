#include "kadoka/weed/player.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/weed/shared_schema.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>

namespace kadoka::weed {

using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::RepetitionStatus;

namespace {

// 1回の探索で下る深さの上限（仮の値 #398）
constexpr std::size_t kMaxDepth = 512;

/*
{
  "責務": {"Node": "PUCT の1局面（親からの手）の統計を保持する"},
  "処理": ["1: 手・事前確率・訪問回数・価値の和・子を格納する"],
  "引数": {},
  "戻り値": [],
  "フィールド": {
    "move": "親局面からの手",
    "prior": "事前確率",
    "visits": "訪問回数",
    "value_sum": "この局面の手番側から見た価値の和",
    "children": "展開した子"
  }
}
*/
struct Node {
    Move move{};
    float prior = 0.0f;
    uint32_t visits = 0;
    double value_sum = 0.0;
    std::vector<Node> children;
};

/*
{
  "責務": {"terminal_value": "千日手か合法手なしなら、手番側から見た価値を返す"},
  "処理": [
    "1: 千日手は引き分けを0、連続王手は王手した側の負けにする",
    "2: 合法手が無ければ手番側の負けにする"
  ],
  "引数": {"history": "現在局面までの列", "legal": "現在局面の合法手"},
  "戻り値": "終局なら価値、続行なら無し"
}
*/
std::optional<double> terminal_value(std::span<const Position> history, const std::vector<Move>& legal) {
    const auto repetition = kadoka::shogi::adjudicate_repetition(history).status;
    if (repetition == RepetitionStatus::Draw)
        return 0.0;
    if (repetition != RepetitionStatus::None) {
        const Color loser = repetition == RepetitionStatus::BlackLosesPerpetualCheck ? Color::Black : Color::White;
        return history.back().side_to_move() == loser ? -1.0 : 1.0;
    }
    if (legal.empty())
        return -1.0;
    return std::nullopt;
}

/*
{
  "責務": {"simulate": "PUCT の1回の探索を行い、この局面の手番側から見た価値を返す"},
  "処理": [
    "1: 終局ならその価値を使う",
    "2: 未展開ならモデルで評価して子を作る",
    "3: 展開済みなら -Q + c * P * sqrt(N) / (1 + n) が最大の子へ下る",
    "4: 訪問回数と価値の和を更新する"
  ],
  "引数": {
    "node": "現在の節点",
    "history": "現在局面までの列（下る間だけ伸ばす）",
    "model": "評価モデル",
    "c_puct": "探索の強さ",
    "depth": "根からの深さ",
    "evaluations": "モデル呼び出し回数（加算する）"
  },
  "戻り値": "手番側から見た価値"
}
*/
double simulate(Node& node, std::vector<Position>& history, const PolicyValueModel& model, const double c_puct,
                const std::size_t depth, uint32_t& evaluations) {
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(history.back());
    double value = 0.0;
    if (const auto terminal = terminal_value(history, legal)) {
        value = *terminal;
    } else if (node.children.empty() || depth >= kMaxDepth) {
        const Evaluation evaluation = model.evaluate(history.back(), legal);
        ++evaluations;
        value = evaluation.value;
        if (node.children.empty()) {
            node.children.resize(legal.size());
            for (std::size_t i = 0; i < legal.size(); ++i) {
                node.children[i].move = legal[i];
                node.children[i].prior = evaluation.priors[i];
            }
        }
    } else {
        const double scale = c_puct * std::sqrt(static_cast<double>(std::max(1u, node.visits)));
        Node* best = nullptr;
        double best_score = 0.0;
        for (auto& child : node.children) {
            // 未訪問の子の Q は 0（仮の値 #398）
            const double q = child.visits == 0 ? 0.0 : -child.value_sum / child.visits;
            const double score = q + scale * child.prior / (1.0 + child.visits);
            if (best == nullptr || score > best_score) {
                best = &child;
                best_score = score;
            }
        }
        history.push_back(history.back().after_move(best->move));
        value = -simulate(*best, history, model, c_puct, depth + 1, evaluations);
        history.pop_back();
    }
    ++node.visits;
    node.value_sum += value;
    return value;
}

} // namespace

WeedModel::WeedModel(const BoardConvNeXtModel& model) : model_(model) {
    if (model.spec().input_planes != kFeaturePlanes || model.spec().policy_size != kPolicyActions)
        throw std::invalid_argument("入力面か Policy の数が共有契約と一致しません");
}

Evaluation WeedModel::evaluate(const Position& position, std::span<const Move> legal_moves) const {
    const PolicyValueOutput output = model_.infer(encode_position(position));
    std::vector<uint32_t> indices;
    indices.reserve(legal_moves.size());
    for (const Move& move : legal_moves)
        indices.push_back(action_index(move));
    return {legal_policy_probabilities(output, indices),
            static_cast<double>(output.wdl_probs[0]) - static_cast<double>(output.wdl_probs[2])};
}

double time_budget_ms(const double remaining_ms, const double increment_ms, const double byoyomi_ms) {
    const double remaining = std::max(0.0, remaining_ms);
    const double main = std::min(remaining / 30.0 + 0.8 * std::max(0.0, increment_ms), remaining * 0.5); // 仮の値 #398
    return main + 0.8 * std::max(0.0, byoyomi_ms); // 仮の値 #398
}

MoveResult choose_move(const PolicyValueModel& model, std::span<const Position> history, const PlayMode mode,
                       const SearchBudget& budget) {
    if (history.empty())
        throw std::invalid_argument("局面の履歴が空です");
    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(history.back());
    MoveResult result;
    if (const auto terminal = terminal_value(history, legal)) {
        result.value = *terminal;
        return result;
    }
    /*
    {
      "責務": {"cancelled": "取消が要求されたか返す"},
      "処理": ["1: 取消の旗を読む"],
      "引数": {},
      "戻り値": "取消なら true"
    }
    */
    const auto cancelled = [&budget] { return budget.cancel != nullptr && budget.cancel->load(); };
    const Evaluation root_eval = model.evaluate(history.back(), legal);
    result.evaluations = 1;
    result.value = root_eval.value;
    const auto raw = static_cast<std::size_t>(std::max_element(root_eval.priors.begin(), root_eval.priors.end()) -
                                              root_eval.priors.begin());
    result.move = legal[raw];
    if (cancelled()) {
        result.stop_reason = StopReason::kCancelled;
        return result;
    }
    if (mode == PlayMode::kRaw) {
        result.stop_reason = StopReason::kRawPolicy;
        return result;
    }
    std::vector<Position> path(history.begin(), history.end());
    if (mode == PlayMode::kValueOnly) {
        double best = -2.0;
        result.stop_reason = StopReason::kValueOnly;
        for (const Move& move : legal) {
            if (cancelled()) {
                result.stop_reason = StopReason::kCancelled;
                break;
            }
            path.push_back(path.back().after_move(move));
            const std::vector<Move> replies = kadoka::shogi::generate_legal_moves(path.back());
            double value = 0.0;
            if (const auto terminal = terminal_value(path, replies)) {
                value = -*terminal;
            } else {
                value = -model.evaluate(path.back(), replies).value;
                ++result.evaluations;
            }
            path.pop_back();
            if (value > best) {
                best = value;
                result.move = move;
                result.value = value;
            }
        }
        return result;
    }
    Node root;
    root.visits = 1;
    root.value_sum = root_eval.value;
    root.children.resize(legal.size());
    for (std::size_t i = 0; i < legal.size(); ++i) {
        root.children[i].move = legal[i];
        root.children[i].prior = root_eval.priors[i];
    }
    /*
    {
      "責務": {"now": "現在時刻をミリ秒で返す"},
      "処理": ["1: 指定の時計か steady_clock を読む"],
      "引数": {},
      "戻り値": "ミリ秒"
    }
    */
    const auto now = [&budget] {
        if (budget.now_ms)
            return budget.now_ms();
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
    };
    const double start = mode == PlayMode::kFull ? now() : 0.0;
    result.stop_reason = StopReason::kNodeBudget;
    while (result.simulations < budget.max_simulations) {
        if (cancelled()) {
            result.stop_reason = StopReason::kCancelled;
            break;
        }
        if (mode == PlayMode::kFull && now() - start >= budget.time_ms) {
            result.stop_reason = StopReason::kTimeBudget;
            break;
        }
        simulate(root, path, model, budget.c_puct, 0, result.evaluations);
        ++result.simulations;
    }
    const Node* best = nullptr;
    for (const Node& child : root.children) {
        if (best == nullptr || child.visits > best->visits ||
            (child.visits == best->visits && child.prior > best->prior))
            best = &child;
    }
    result.move = best->move;
    if (best->visits > 0)
        result.value = -best->value_sum / best->visits;
    return result;
}

} // namespace kadoka::weed
