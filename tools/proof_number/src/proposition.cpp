#include "kadoka/proof_number/proposition.hpp"

#include <stdexcept>

namespace kadoka::proof_number {

/* {"責務": "validate: 命題の項目が証明対象として妥当かを検査する", "処理": ["1: predicate・ruleset・history_context が空でないことを確認する", "2: horizon_plies があれば 0 でないことを確認する（0 手の期限は空の命題になる）"], "引数": {"spec": "検査する命題"}, "戻り値": {}, "副作用": "なし", "エラー": {"std::invalid_argument": "空の識別子、または 0 の期限がある場合"}} */
void validate(const PropositionSpec& spec) {
    // 述語・ルール版・履歴文脈が空だと、どの局面の命題か特定できないため受け付けない
    if (spec.predicate.empty())
        throw std::invalid_argument("命題の predicate が空です");
    if (spec.ruleset.empty())
        throw std::invalid_argument("命題の ruleset が空です");
    if (spec.history_context.empty())
        throw std::invalid_argument("命題の history_context が空です");
    // 0 手の期限は開始時点で手数切れになり、命題の意味を持たないため止める
    if (spec.horizon_plies.has_value() && *spec.horizon_plies == 0)
        throw std::invalid_argument("命題の horizon_plies が 0 です");
}

/* {"責務": "is_horizon_limited: 命題が手数の期限を持つかを判定する", "処理": ["1: horizon_plies に値があるかを返す"], "引数": {"spec": "判定する命題"}, "戻り値": {"limited": "期限があれば true"}, "副作用": "なし", "エラー": "なし"} */
bool is_horizon_limited(const PropositionSpec& spec) {
    return spec.horizon_plies.has_value();
}

} // namespace kadoka::proof_number
