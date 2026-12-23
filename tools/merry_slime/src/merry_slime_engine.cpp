#include "kadoka/merry_slime/merry_slime_engine.hpp"

#include "kadoka/move_selector/move_selector.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <utility>

namespace kadoka::merry_slime {
namespace {

// {
//   責務: [same_move: 2つの指し手が同じかを判定する],
//   引数: [a: 比較する手] [b: 比較する手],
//   戻り値: [same: 移動元・移動先・打つ駒・成りが全て同じならtrue]
// }
bool same_move(const shogi::Move& a, const shogi::Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

// {
//   責務: [fnv1a: 文字列のFNV-1a 64bit hashを求める],
//   引数: [text: 対象文字列],
//   戻り値: [hash: 64bit hash（処理系によらず同じ）]
// }
std::uint64_t fnv1a(const std::string& text) {
    std::uint64_t hash = 1469598103934665603ULL;
    for (const unsigned char c : text) {
        hash ^= c;
        hash *= 1099511628211ULL;
    }
    return hash;
}

// {
//   責務: [to_score_cp: 統合値（cp/100相当）を整数cpへ丸めて範囲内に収める],
//   引数: [fused: 統合値],
//   戻り値: [cp: int32範囲に丸めた整数]
// }
std::int32_t to_score_cp(const double fused) {
    const double scaled = std::clamp(fused * 100.0, -2.0e9, 2.0e9);
    return static_cast<std::int32_t>(std::llround(scaled));
}

} // namespace

AlphaBetaScorer::AlphaBetaScorer(const alpha_beta::Evaluator& evaluator, const double scale, const double weight)
    : evaluator_(evaluator), scale_(scale), weight_(weight) {
    if (!std::isfinite(scale) || scale <= 0.0)
        throw std::invalid_argument("scale must be finite and positive");
    if (!std::isfinite(weight) || weight < 0.0)
        throw std::invalid_argument("weight must be finite and non-negative");
}

std::string AlphaBetaScorer::name() const {
    return "alpha_beta_scorer";
}

score_fusion::FusionInput AlphaBetaScorer::score(const shogi::Position& position, const shogi::Move& move,
                                                 const int depth, const std::int64_t node_limit) const {
    score_fusion::FusionInput input;
    input.scale = scale_;
    input.weight = weight_;
    const shogi::Position child = position.after_move(move);
    // 相手に合法手が無い着手は詰みとして確定する。
    if (shogi::generate_legal_moves(child).empty()) {
        input.value = static_cast<double>(alpha_beta::kMateScore);
        return input;
    }
    const alpha_beta::AlphaBetaSearch searcher(evaluator_);
    alpha_beta::SearchOptions options;
    options.max_depth = depth;
    options.node_limit = node_limit;
    const alpha_beta::SearchResult found = searcher.search(child, options);
    // 深さに届かなかった値は確定値にしない（値なしとして統合から外す）。
    if (found.depth_reached == depth)
        input.value = static_cast<double>(-found.score);
    return input;
}

MerrySlimeEngine::MerrySlimeEngine(MerrySlimeConfig config, std::vector<std::shared_ptr<const RootScorer>> scorers,
                                   std::vector<std::shared_ptr<const PriorProvider>> priors)
    : config_(std::move(config)), scorers_(std::move(scorers)), priors_(std::move(priors)) {
    if (config_.depth < 1 || config_.node_limit_per_candidate < 1)
        throw std::invalid_argument("depth and node limit must be at least 1");
    if (!std::isfinite(config_.randomizer) || config_.randomizer < 0.0 || config_.randomizer > 1.0)
        throw std::invalid_argument("randomizer must be within [0, 1]");
    if (!std::isfinite(config_.near_best_threshold) || config_.near_best_threshold < 0.0)
        throw std::invalid_argument("near_best_threshold must be finite and non-negative");
    if (scorers_.empty())
        throw std::invalid_argument("at least one scorer is required");
    for (const auto& s : scorers_)
        if (!s)
            throw std::invalid_argument("scorer must not be null");
    for (const auto& p : priors_)
        if (!p)
            throw std::invalid_argument("prior provider must not be null");
    telemetry_.config_hash = config_hash();
}

std::string MerrySlimeEngine::name() const {
    return "merry_slime";
}

std::string MerrySlimeEngine::config_hash() const {
    char number[64];
    std::string text =
        "depth=" + std::to_string(config_.depth) + ";nodes=" + std::to_string(config_.node_limit_per_candidate);
    std::snprintf(number, sizeof(number), ";rand=%.17g;thr=%.17g", config_.randomizer, config_.near_best_threshold);
    text += number;
    text += ";seed=" + std::to_string(config_.seed);
    text += config_.determinism == DeterminismLevel::Strict ? ";det=strict" : ";det=logical";
    text += ";calib=" + config_.calibration_version + ";fusion=" + fusion_.name();
    for (const auto& s : scorers_)
        text += ";scorer=" + s->name();
    for (const auto& p : priors_)
        text += ";prior=" + p->name();
    std::snprintf(number, sizeof(number), "%016llx", static_cast<unsigned long long>(fnv1a(text)));
    return number;
}

MerrySlimeTelemetry MerrySlimeEngine::telemetry() const {
    return telemetry_;
}

void MerrySlimeEngine::request_cancel() noexcept {
    cancel_.store(true);
}

void MerrySlimeEngine::clear_cancel() noexcept {
    cancel_.store(false);
}

shogi::SearchResult MerrySlimeEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    telemetry_ = MerrySlimeTelemetry{};
    telemetry_.config_hash = config_hash();
    shogi::SearchResult result;
    const std::vector<shogi::Move> moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        result.action = shogi::EngineAction::Resign;
        telemetry_.stop_reason = "no_legal_moves";
        result.info = "stop=no_legal_moves";
        return result;
    }

    int depth = config_.depth;
    if (limits.depth_limit && *limits.depth_limit >= 1)
        depth = std::min(depth, static_cast<int>(*limits.depth_limit));
    std::int64_t node_limit = config_.node_limit_per_candidate;
    if (limits.node_limit && *limits.node_limit >= 1)
        node_limit = std::min<std::int64_t>(node_limit, static_cast<std::int64_t>(*limits.node_limit));
    // Strict は時間に依存しないため、時間上限を無視する。
    const bool use_time = limits.time_limit.has_value() && config_.determinism == DeterminismLevel::Logical;
    const auto deadline = std::chrono::steady_clock::now() + limits.time_limit.value_or(std::chrono::milliseconds{0});

    std::vector<move_selector::ScoredMove> scored;
    std::vector<double> fused_values;
    telemetry_.stop_reason = "complete";
    for (const shogi::Move& move : moves) {
        if (cancel_.load()) {
            telemetry_.stop_reason = "cancel";
            break;
        }
        if (use_time && std::chrono::steady_clock::now() >= deadline) {
            telemetry_.stop_reason = "time_limit";
            break;
        }
        std::vector<score_fusion::FusionInput> inputs;
        /* 部品の例外は隔離する。失敗した部品の入力だけを欠損にし、残りの部品で統合を続ける。 */
        for (const auto& scorer : scorers_) {
            try {
                inputs.push_back(scorer->score(position, move, depth, node_limit));
            } catch (...) {
                telemetry_.component_failures.push_back(scorer->name());
            }
        }
        for (const auto& prior : priors_) {
            try {
                inputs.push_back(prior->prior(position, move));
            } catch (...) {
                telemetry_.component_failures.push_back(prior->name());
            }
        }
        const std::optional<double> fused = fusion_.fuse(inputs);
        if (fused.has_value())
            scored.push_back({move, *fused});
    }
    telemetry_.candidates = scored.size();

    // 1つも評価できなければ、合法手の決定的先頭へ戻す。
    if (scored.empty()) {
        result.best_move = moves.front();
        result.info = "stop=" + telemetry_.stop_reason + ";fallback=first_legal;hash=" + telemetry_.config_hash;
        if (!telemetry_.component_failures.empty())
            result.info += ";component_failures=" + std::to_string(telemetry_.component_failures.size());
        return result;
    }

    shogi::Move best = scored.front().move;
    double best_score = scored.front().score;
    for (const auto& c : scored)
        if (c.score > best_score) {
            best = c.move;
            best_score = c.score;
        }
    shogi::Move chosen = best;
    if (config_.randomizer > 0.0) {
        // randomizer は探索後の最終選択層だけに置き、呼び出しごとに seed から作り直す。
        move_selector::NearBestRandomizer randomizer(config_.near_best_threshold, config_.randomizer, config_.seed);
        for (const auto& c : scored)
            if (c.score >= best_score - config_.near_best_threshold)
                ++telemetry_.selected_probability_pool;
        if (const auto picked = randomizer.select(scored))
            chosen = *picked;
        telemetry_.randomized = !same_move(chosen, best);
    }
    result.best_move = chosen;
    for (const auto& c : scored)
        if (same_move(c.move, chosen))
            result.score_cp = to_score_cp(c.score);
    result.depth = static_cast<unsigned>(depth);
    result.info = "stop=" + telemetry_.stop_reason + ";randomized=" + (telemetry_.randomized ? "1" : "0") +
                  ";hash=" + telemetry_.config_hash;
    if (!telemetry_.component_failures.empty())
        result.info += ";component_failures=" + std::to_string(telemetry_.component_failures.size());
    return result;
}

} // namespace kadoka::merry_slime
