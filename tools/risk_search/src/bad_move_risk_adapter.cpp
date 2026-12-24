#include "kadoka/risk_search/bad_move_risk_adapter.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <stdexcept>

namespace kadoka::risk_search {

/* {
  "責務": {"apply_bad_move_risk": "合法手ごとの悪手評価を効用に直して集約し、risk を入れた評価を返す"},
  "処理": [
    "1: full_loss_value を検査する",
    "2: 手ごとに badness を検査する",
    "3: 効用の列を作って集約する",
    "4: risk を求めて入力順に並べる"
  ],
  "引数": {
    "strategy": "集約方式",
    "evaluation": "悪手評価",
    "full_loss_value": "駒損の上限価値"
  },
  "戻り値": {"evaluation": "risk を入れた評価"},
  "エラー": {"std::invalid_argument": "不正な full_loss_value または badness"}
} */
bad_move::BadMoveEvaluation apply_bad_move_risk(const RiskSearchStrategy& strategy,
                                                const bad_move::BadMoveEvaluation& evaluation,
                                                const double full_loss_value) {
    if (!std::isfinite(full_loss_value) || full_loss_value <= 0.0)
        throw std::invalid_argument("full_loss_value must be positive and finite");

    bad_move::BadMoveEvaluation result;
    result.moves.reserve(evaluation.moves.size());
    for (const bad_move::BadMoveScore& score : evaluation.moves) {
        if (!std::isfinite(score.badness) || score.badness < 0.0 || score.badness > 1.0)
            throw std::invalid_argument("badness must be finite and within [0, 1]");

        /* 効用は駒損の符号反転（高いほど良い）。v1 では長さ1の列として集約する。 */
        const std::array<double, 1> utilities{-(score.badness * full_loss_value)};
        const std::optional<double> agg = strategy.aggregate(utilities);
        if (!agg.has_value())
            throw std::logic_error("aggregate must return a value for a non-empty utility list");

        /* 効用の符号を戻して駒損の割合にし、[0, 1] に収める。 */
        bad_move::BadMoveScore out = score;
        out.risk = std::clamp(-*agg / full_loss_value, 0.0, 1.0);
        result.moves.push_back(out);
    }
    return result;
}

} /* namespace kadoka::risk_search */
