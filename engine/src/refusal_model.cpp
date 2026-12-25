#include "kadoka/refusal_model.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::shogi {
namespace {

// 値が 0 以上の有限な数であることを検査する。
/*
{
  "責務": { "require_non_negative": "値が 0 以上の有限な数であることを検査する" },
  "引数": { "value": "検査する値", "name": "エラー文に出す名前" },
  "エラー": { "std::invalid_argument": "負、または非有限のとき" }
}
*/
void require_non_negative(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0) {
        throw std::invalid_argument(std::string(name) + " must be a finite non-negative number");
    }
}

} // namespace

// 千日手を拒否する代償を、成分の重み付き和として計算する。
double refusal_cost(const RefusalComponents& components, const RefusalWeights& weights) {
    require_non_negative(components.eval_loss, "eval_loss");
    require_non_negative(components.king_safety_loss, "king_safety_loss");
    require_non_negative(components.pawn_weakness, "pawn_weakness");
    require_non_negative(components.material_concession, "material_concession");
    require_non_negative(components.time_cost, "time_cost");
    require_non_negative(components.complexity, "complexity");
    require_non_negative(weights.eval_loss, "weights.eval_loss");
    require_non_negative(weights.king_safety_loss, "weights.king_safety_loss");
    require_non_negative(weights.pawn_weakness, "weights.pawn_weakness");
    require_non_negative(weights.material_concession, "weights.material_concession");
    require_non_negative(weights.time_cost, "weights.time_cost");
    require_non_negative(weights.complexity, "weights.complexity");

    return weights.eval_loss * components.eval_loss + weights.king_safety_loss * components.king_safety_loss +
           weights.pawn_weakness * components.pawn_weakness +
           weights.material_concession * components.material_concession + weights.time_cost * components.time_cost +
           weights.complexity * components.complexity;
}

} // namespace kadoka::shogi
