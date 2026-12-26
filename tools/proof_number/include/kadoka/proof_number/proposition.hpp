#pragma once

/* {"責務": "命題（証明対象）の型 PropositionSpec と、その妥当性検査を提供する。Issue #436 の命題型の最小部品で、局面・Core への依存を持たない", "依存": [], "未実装": {"predicate の意味解釈・終局判定契約": "依存: #217（Core の履歴・終局判定）", "独立証明 checker": "依存: #217"}} */

#include <cstdint>
#include <optional>
#include <string>

namespace kadoka::proof_number {

/* {"責務": "TargetSide: 命題の対象側。根側は命題の証明者、相手側は命題を崩す側", "値": {"Root": "根側（探索の根の手番）", "Opponent": "相手側"}, "補足": ["根側の勝利の反証と、相手側の勝利の証明を同じ値として扱わない"]} */
enum class TargetSide {
    Root,
    Opponent,
};

/* {"責務": "Quantifier: 対象側について何を主張する命題かを表す", "値": {"ForcedWin": "対象側が強制的に勝てる", "NonLoss": "対象側が負けない", "ForcedLoss": "対象側が強制的に負ける"}, "補足": ["戦術的目標（駒得など）はここに含めない。補助命題として別に扱い、勝敗の証明に昇格させない"]} */
enum class Quantifier {
    ForcedWin,
    NonLoss,
    ForcedLoss,
};

/* {"責務": "PropositionSpec: 証明対象の命題を、判定に必要な項目すべてで表す", "フィールド": {"predicate": "判定する述語の識別子（空不可）。意味の解釈は後続の Core 契約（#217）で定める", "target_side": "命題の対象側", "quantifier": "命題の量化（勝ち・非敗北・負け）", "horizon_plies": "手数の期限（半手単位）。nullopt は無期限、値があれば有限手数内の命題", "ruleset": "ルール版の識別子（空不可）", "history_context": "履歴依存の文脈の識別子（空不可）。履歴の異なる局面を同じ証明として再利用しないために使う"}, "補足": ["期限付き命題では残りの手数を証明のキーに含める（後続実装）", "手数切れを無期限命題の反証にしない"]} */
struct PropositionSpec {
    std::string predicate;
    TargetSide target_side = TargetSide::Root;
    Quantifier quantifier = Quantifier::ForcedWin;
    std::optional<std::uint32_t> horizon_plies;
    std::string ruleset;
    std::string history_context;

    /* {"責務": "operator==: 2つの命題が全項目で一致するかを判定する", "処理": ["1: 全フィールドを比較する"], "引数": {"other": "比較する命題"}, "戻り値": {"equal": "全項目が一致すれば true"}, "副作用": "なし", "エラー": "なし"} */
    bool operator==(const PropositionSpec& other) const = default;
};

/* {"責務": "validate: 命題の項目が証明対象として妥当かを検査する", "処理": ["1: predicate・ruleset・history_context が空でないことを確認する", "2: horizon_plies があれば 0 でないことを確認する（0 手の期限は空の命題になる）"], "引数": {"spec": "検査する命題"}, "戻り値": {}, "副作用": "なし", "エラー": {"std::invalid_argument": "空の識別子、または 0 の期限がある場合"}} */
void validate(const PropositionSpec& spec);

/* {"責務": "is_horizon_limited: 命題が手数の期限を持つかを判定する", "処理": ["1: horizon_plies に値があるかを返す"], "引数": {"spec": "判定する命題"}, "戻り値": {"limited": "期限があれば true"}, "副作用": "なし", "エラー": "なし"} */
bool is_horizon_limited(const PropositionSpec& spec);

} // namespace kadoka::proof_number
