#include "kadoka/fuzzy/rule_audit.hpp"

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::fuzzy {

// {
//   責務: [audit_rules: 推論結果の列を集計し、未被覆・fallback・規則ごとの件数と低支持を求める],
//   引数: [results: 監査対象の推論結果の列] [min_support: 低支持とみなす発火局面数の下限],
//   戻り値: [集計結果],
//   処理: [1: 規則IDから rules の添字への対応表を作る] [2: 各結果の trace で規則ごとの件数を数える] [3: Fired が無ければ未被覆、fallback が None 以外なら fallback と数える] [4: fired が min_support 未満なら low_support を立てる],
//   副作用: [なし],
//   エラー: [なし]
// }
RuleAudit audit_rules(const std::vector<InferenceResult>& results, std::size_t min_support) {
    RuleAudit audit;
    audit.total_cases = results.size();
    std::map<std::string, std::size_t> index_by_id;

    for (const auto& result : results) {
        bool any_fired = false;
        for (const auto& entry : result.trace) {
            auto found = index_by_id.find(entry.id);
            if (found == index_by_id.end()) {
                // 初めて現れた規則IDは、現れた順序で末尾に追加する
                RuleAuditCount count;
                count.id = entry.id;
                audit.rules.push_back(count);
                found = index_by_id.emplace(entry.id, audit.rules.size() - 1).first;
            }
            RuleAuditCount& count = audit.rules[found->second];
            switch (entry.status) {
            case RuleStatus::Fired:
                ++count.fired;
                any_fired = true;
                break;
            case RuleStatus::MissingInput:
                ++count.missing_input;
                break;
            case RuleStatus::NotFired:
                ++count.not_fired;
                break;
            }
        }
        if (!any_fired) {
            ++audit.uncovered_cases;
        }
        if (result.reason != FallbackReason::None) {
            ++audit.fallback_cases;
        }
    }

    for (auto& count : audit.rules) {
        count.low_support = count.fired < min_support;
    }
    return audit;
}

// {
//   責務: [uncovered_ratio: 未被覆局面の割合を求める],
//   引数: [audit: 監査結果],
//   戻り値: [uncovered_cases / total_cases。total_cases が 0 なら nullopt],
//   処理: [1: total_cases が 0 なら nullopt を返す] [2: 割合を返す],
//   副作用: [なし],
//   エラー: [なし]
// }
std::optional<double> uncovered_ratio(const RuleAudit& audit) {
    if (audit.total_cases == 0) {
        return std::nullopt;
    }
    return static_cast<double>(audit.uncovered_cases) / static_cast<double>(audit.total_cases);
}

// {
//   責務: [fallback_ratio: fallback した局面の割合を求める],
//   引数: [audit: 監査結果],
//   戻り値: [fallback_cases / total_cases。total_cases が 0 なら nullopt],
//   処理: [1: total_cases が 0 なら nullopt を返す] [2: 割合を返す],
//   副作用: [なし],
//   エラー: [なし]
// }
std::optional<double> fallback_ratio(const RuleAudit& audit) {
    if (audit.total_cases == 0) {
        return std::nullopt;
    }
    return static_cast<double>(audit.fallback_cases) / static_cast<double>(audit.total_cases);
}

} // namespace kadoka::fuzzy
