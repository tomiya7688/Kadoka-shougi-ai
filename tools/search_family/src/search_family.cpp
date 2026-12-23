/* {
  "責務": {"search_family.cpp": "探索ファミリの共通設定・停止条件の判定と反復実行を実装する"},
  "依存": ["標準ライブラリのみ"]
}
*/

#include "kadoka/search_family/search_family.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::search_family {

namespace {

/* {
  "責務": {"require_unit_interval": "値が0以上1以下の有限値か確かめ、違えば例外にする"},
  "処理": ["1: 有限かつ0以上1以下か確かめる", "2: 違えば invalid_argument を投げる"],
  "引数": {"value": "検査する値", "name": "エラー文に出す項目名"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"invalid_argument": "有限でないか、0未満か1を超える"}
}
*/
void require_unit_interval(const double value, const char* name) {
    /* 有限性を先に確かめる。NaN は比較が偽になるため、範囲判定だけでは通ってしまう */
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " must be a finite value in [0, 1]");
}

} // namespace

std::string family_name(const SearchFamily family) {
    switch (family) {
    case SearchFamily::AlphaBeta:
        return "alpha_beta";
    case SearchFamily::Mcts:
        return "mcts";
    case SearchFamily::Expectimax:
        return "expectimax";
    case SearchFamily::Beam:
        return "beam";
    }
    throw std::invalid_argument("unknown search family");
}

std::string stop_reason_name(const StopReason reason) {
    switch (reason) {
    case StopReason::Continue:
        return "continue";
    case StopReason::NodeBudgetExhausted:
        return "node_budget_exhausted";
    case StopReason::DepthLimitReached:
        return "depth_limit_reached";
    case StopReason::ConfidenceReached:
        return "confidence_reached";
    }
    throw std::invalid_argument("unknown stop reason");
}

void validate_config(const FamilyConfig& config) {
    /* 既知の探索ファミリだけを受け付ける（名前の取得で未知の値は例外になる） */
    (void)family_name(config.family);
    if (config.max_nodes == 0)
        throw std::invalid_argument("max_nodes must be at least 1");
    if (config.max_depth.has_value() && *config.max_depth == 0)
        throw std::invalid_argument("max_depth must be at least 1 when set");
    if (config.min_confidence.has_value())
        require_unit_interval(*config.min_confidence, "min_confidence");
}

void validate_progress(const Progress& progress) {
    require_unit_interval(progress.confidence, "confidence");
}

StopReason decide_stop(const FamilyConfig& config, const Progress& progress) {
    validate_config(config);
    validate_progress(progress);
    /* 計算予算を最優先にする。予算を超えた探索は他の条件を見ずに止める */
    if (progress.nodes_used >= config.max_nodes)
        return StopReason::NodeBudgetExhausted;
    if (config.max_depth.has_value() && progress.depth_reached >= *config.max_depth)
        return StopReason::DepthLimitReached;
    if (config.min_confidence.has_value() && progress.confidence >= *config.min_confidence)
        return StopReason::ConfidenceReached;
    return StopReason::Continue;
}

double visit_share_confidence(const std::uint64_t best_visits, const std::uint64_t total_visits) {
    if (total_visits == 0)
        throw std::invalid_argument("total_visits must be at least 1");
    if (best_visits > total_visits)
        throw std::invalid_argument("best_visits must not exceed total_visits");
    return static_cast<double>(best_visits) / static_cast<double>(total_visits);
}

StopResult run_until_stop(const FamilyConfig& config, const StepFunction& step) {
    validate_config(config);
    if (!step)
        throw std::invalid_argument("step must be callable");
    Progress progress;
    std::uint64_t iteration = 0;
    while (true) {
        /* 先に停止条件を判定し、止めるなら現在の経過を結果にする */
        const StopReason reason = decide_stop(config, progress);
        if (reason != StopReason::Continue)
            return StopResult{reason, iteration, progress};

        const Progress next = step(iteration);
        validate_progress(next);
        /* ノード数が増えない反復は予算に近づかないため、無限ループを防ぐため拒否する */
        if (next.nodes_used <= progress.nodes_used)
            throw std::invalid_argument("step must increase nodes_used");
        if (next.depth_reached < progress.depth_reached)
            throw std::invalid_argument("depth_reached must not decrease");
        progress = next;
        ++iteration;
    }
}

} // namespace kadoka::search_family
