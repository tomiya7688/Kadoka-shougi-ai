#include "kadoka/merry_slime/root_searcher.hpp"

#include "kadoka/merry_slime/stop_gate.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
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

AlphaBetaRootSearcher::AlphaBetaRootSearcher(const alpha_beta::Evaluator& evaluator, alpha_beta::SearchOptions options,
                                             const double scale, const double weight)
    : evaluator_(evaluator), options_(std::move(options)), scale_(scale), weight_(weight) {
    if (!std::isfinite(scale) || scale <= 0.0)
        throw std::invalid_argument("scale must be finite and positive");
    if (!std::isfinite(weight) || weight < 0.0)
        throw std::invalid_argument("weight must be finite and non-negative");
}

std::string AlphaBetaRootSearcher::name() const {
    return std::string("alpha_beta_root_v2(pvs=") + (options_.pvs ? "1" : "0") +
           ",qs=" + std::to_string(options_.quiescence ? options_.quiescence_depth : 0) + ")";
}

RootSearchResult AlphaBetaRootSearcher::search(const RootSearchRequest& request) {
    RootSearchResult result;
    if (request.moves.empty())
        return result;

    alpha_beta::SearchOptions options = options_;
    options.cancel = request.cancel;
    // 全候補の正確な値が必要なので、候補数は合法手の数（Coreの生成数）にする。
    options.multi_pv = static_cast<int>(shogi::generate_legal_moves(request.position).size());
    if (options.multi_pv == 0)
        return result;

    const alpha_beta::AlphaBetaSearch searcher(evaluator_);
    alpha_beta::SearchResult found;
    // 要求の上限は、履歴の有無によらず v2 の入口で設定と小さい方にする。
    const std::vector<shogi::Position> own{request.position};
    const std::span<const shogi::Position> history =
        request.history.empty() ? std::span<const shogi::Position>(own) : request.history;
    found = searcher.search(shogi::SearchRequest{request.position, request.limits, shogi::SearchHistoryView{history}},
                            options);

    result.nodes = found.nodes;
    if (found.stop != alpha_beta::SearchStop::Completed)
        result.status = RootSearchStatus::Aborted;
    for (const auto& line : found.lines) {
        const bool requested =
            std::any_of(request.moves.begin(), request.moves.end(), [&line](const shogi::Move& move) {
                return move.from == line.move.from && move.to == line.move.to &&
                       move.drop_piece == line.move.drop_piece && move.promote == line.move.promote;
            });
        if (!requested)
            continue;
        score_fusion::FusionInput input;
        input.value = static_cast<double>(line.score);
        input.scale = scale_;
        input.weight = weight_;
        result.candidates.push_back({line.move, input, RootBound::Exact, line.depth, line.nodes, line.pv});
    }
    return result;
}

} // namespace kadoka::merry_slime
