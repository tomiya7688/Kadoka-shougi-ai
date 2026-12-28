/*
{
  "責務": "つめるやつの純粋な打切り・fallback・独立性検査・登録情報の実装を提供する",
  "依存": ["tools/tsumeru_yatsu/include/kadoka/tsumeru/tsumeru_policy.hpp"]
}
*/

#include "kadoka/tsumeru/tsumeru_policy.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::tsumeru {

StopReason decide_stop(std::int64_t nodes, std::int64_t elapsed_ms, const TsumeruLimits& limits) {
    /* 上限の不正は探索の前に検出し、黙って既定値に置き換えない */
    if (limits.node_limit < 1) {
        throw std::invalid_argument("node_limit は1以上が必要です");
    }
    if (limits.time_limit_ms.has_value() && *limits.time_limit_ms < 1) {
        throw std::invalid_argument("time_limit_ms は1以上が必要です");
    }
    if (nodes < 0 || elapsed_ms < 0) {
        throw std::invalid_argument("使用量は0以上が必要です");
    }
    /* ノード上限と時間上限が同時に達した時は、再現しやすいノード上限を理由にする */
    if (nodes >= limits.node_limit) {
        return StopReason::NodeLimit;
    }
    if (limits.time_limit_ms.has_value() && elapsed_ms >= *limits.time_limit_ms) {
        return StopReason::TimeLimit;
    }
    return StopReason::Running;
}

std::optional<std::size_t> choose_legal_fallback(std::size_t candidate_count, const LegalityCheck& is_legal) {
    if (!is_legal) {
        throw std::invalid_argument("is_legal が空の関数です");
    }
    /* 候補の番号順に最初の合法手を返す。判定は呼び出し側の Core に任せる */
    for (std::size_t index = 0; index < candidate_count; ++index) {
        if (is_legal(index)) {
            return index;
        }
    }
    return std::nullopt;
}

const std::vector<std::string>& forbidden_dependency_tags() {
    /* 防御特化AI（かたいやつ）の評価器を混入させないための依存タグ（#196 の非対象） */
    static const std::vector<std::string> tags{"katai", "defense_only"};
    return tags;
}

DependencyReport check_independent_dependencies(const std::vector<std::string>& dependencies) {
    const auto& tags = forbidden_dependency_tags();
    DependencyReport report;
    /* 依存一覧の順に、守備専用のタグと一致したものを集める */
    for (const auto& dependency : dependencies) {
        if (std::find(tags.begin(), tags.end(), dependency) != tags.end()) {
            report.forbidden.push_back(dependency);
        }
    }
    report.independent = report.forbidden.empty();
    return report;
}

TsumeruRegistration make_tsumeru_registration() {
    TsumeruRegistration registration;
    registration.registry_id = kTsumeruYatsuId;
    registration.display_name = "つめるやつ";
    registration.objective = "攻撃（詰み・必至・寄せ）に限る。防御評価は含まない";
    registration.requires_learning = false;
    /* 独立プレイヤーの依存。守備専用の依存は含めない */
    registration.dependencies = {"kadoka_shogi_core", "kadoka_shogi_runtime", "kadoka_shogi_ai_package",
                                 "kadoka_shogi_best_manifest"};
    return registration;
}

} /* namespace kadoka::tsumeru */
