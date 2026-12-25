#include "kadoka/merry_slime/root_searcher.hpp"

#include "kadoka/merry_slime/stop_gate.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace kadoka::merry_slime {

ScorerRootSearcher::ScorerRootSearcher(std::vector<std::shared_ptr<const RootScorer>> scorers, const int depth,
                                       const std::int64_t node_limit_per_candidate,
                                       shogi::ai_package::MillisecondClock clock)
    : scorers_(std::move(scorers)), depth_(depth), node_limit_(node_limit_per_candidate), clock_(std::move(clock)) {
    if (depth_ < 1 || node_limit_ < 1)
        throw std::invalid_argument("depth and node limit must be at least 1");
    if (scorers_.empty())
        throw std::invalid_argument("at least one scorer is required");
    for (const auto& s : scorers_)
        if (!s)
            throw std::invalid_argument("scorer must not be null");
}

std::string ScorerRootSearcher::name() const {
    std::string text = "root_scorer_adapter_v1(";
    for (std::size_t i = 0; i < scorers_.size(); ++i) {
        if (i > 0)
            text += ',';
        text += scorers_[i]->name();
    }
    return text + ")";
}

RootSearchResult ScorerRootSearcher::search(const RootSearchRequest& request) {
    int depth = depth_;
    if (request.limits.depth_limit && *request.limits.depth_limit >= 1)
        depth = std::min(depth, static_cast<int>(*request.limits.depth_limit));
    std::int64_t node_limit = node_limit_;
    if (request.limits.node_limit && *request.limits.node_limit >= 1)
        node_limit = std::min<std::int64_t>(node_limit, static_cast<std::int64_t>(*request.limits.node_limit));
    SearchStopGate stop_gate(request.limits, clock_);
    const score_fusion::WeightedFusion fusion;

    RootSearchResult result;
    std::uint64_t evaluated = 0;
    for (const shogi::Move& move : request.moves) {
        const bool cancelled = request.cancel != nullptr && request.cancel->load();
        if (cancelled || stop_gate.check(evaluated).stop) {
            // 反復が終わっていないため、途中の値は返さない。
            result.status = RootSearchStatus::Aborted;
            result.candidates.clear();
            return result;
        }
        ++evaluated;
        std::vector<score_fusion::FusionInput> present;
        for (const auto& scorer : scorers_) {
            try {
                score_fusion::FusionInput input = scorer->score(request.position, move, depth, node_limit);
                if (input.value)
                    present.push_back(std::move(input));
            } catch (...) {
                ++result.provider_failures;
            }
        }
        if (present.empty())
            continue;
        score_fusion::FusionInput combined = present.front();
        if (present.size() > 1) {
            const std::optional<double> fused = fusion.fuse(present);
            if (!fused)
                continue;
            combined = {};
            combined.value = *fused;
            combined.weight = 0.0;
            for (const auto& input : present)
                combined.weight += input.weight * input.confidence;
        }
        result.candidates.push_back({move, combined, RootBound::Estimate, depth, std::nullopt, {move}});
    }
    return result;
}

} // namespace kadoka::merry_slime
