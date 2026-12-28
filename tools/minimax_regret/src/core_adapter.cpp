#include "kadoka/minimax_regret/core_adapter.hpp"

#include "kadoka/movegen.hpp"

#include <limits>
#include <stdexcept>
#include <utility>

namespace kadoka::minimax_regret {
namespace {

/* {
  "責務": {
    "evaluate_under_policy": "着手後の局面を、相手方策に従って評価する（相手の応手を含む評価）"
  },
  "処理": [
    "NoReply なら着手後の局面をそのまま評価する",
    "AdversarialReply で応手が無ければ着手後の局面を評価する",
    "応手ごとに評価し、最小を返す"
  ],
  "引数": {
    "after": "自分の着手後の局面",
    "combo": "場合の組（評価器と相手方策）",
    "evaluate": "評価の差し替え口",
    "evaluation_count": "評価器の呼び出し回数（更新する）"
  },
  "戻り値": {
    "value": "根の手番側から見た評価値"
  },
  "副作用": [
    "evaluation_count を増やす"
  ],
  "エラー": [
    "なし"
  ]
} */
double evaluate_under_policy(const shogi::Position& after, const ScenarioCombo& combo,
                             const PositionEvaluator& evaluate, std::size_t& evaluation_count) {
    // 相手の応手を考えない方策、または相手に合法応手が無い局面は、着手後の局面をそのまま評価する。
    const std::vector<shogi::Move> replies = combo.opponent == OpponentPolicy::AdversarialReply
                                                 ? shogi::generate_legal_moves(after)
                                                 : std::vector<shogi::Move>{};
    if (replies.empty()) {
        ++evaluation_count;
        return evaluate(after, combo.evaluator_index);
    }

    // 相手は根の手番側の評価を最も下げる応手を指すとみなし、その最小を値にする。
    double worst = std::numeric_limits<double>::infinity();
    for (const shogi::Move& reply : replies) {
        ++evaluation_count;
        const double value = evaluate(after.after_move(reply), combo.evaluator_index);
        if (value < worst)
            worst = value;
    }
    return worst;
}

} // namespace

CoreRegretProblem build_core_regret_matrix(const shogi::Position& root, std::vector<ScenarioCombo> combos,
                                           const PositionEvaluator& evaluate,
                                           const std::function<bool()>& is_cancelled) {
    if (!evaluate)
        throw std::invalid_argument("position evaluator must be set");

    const shogi::TerminalPositionStatus terminal_status = shogi::adjudicate_terminal_position(root).status;
    std::vector<shogi::Move> candidates = shogi::generate_legal_moves(root);

    std::vector<Scenario> scenarios;
    scenarios.reserve(combos.size());
    for (const ScenarioCombo& combo : combos)
        scenarios.push_back(combo.scenario);
    RegretMatrix matrix(candidates.size(), std::move(scenarios));

    std::size_t evaluation_count = 0;
    bool complete = true;
    for (std::size_t c = 0; c < candidates.size(); ++c) {
        // 取消が要求されたら、以降の候補手は欠損のまま残す（欠損はゼロ補完しない）。
        if (is_cancelled && is_cancelled()) {
            complete = false;
            break;
        }
        const shogi::Position after = root.after_move(candidates[c]);
        for (std::size_t s = 0; s < combos.size(); ++s)
            matrix.set_value(c, s, evaluate_under_policy(after, combos[s], evaluate, evaluation_count));
    }

    return CoreRegretProblem{std::move(candidates), std::move(combos), std::move(matrix),
                             evaluation_count,      complete,          terminal_status};
}

} // namespace kadoka::minimax_regret
