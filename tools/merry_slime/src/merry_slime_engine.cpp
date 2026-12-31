#include "kadoka/merry_slime/merry_slime_engine.hpp"

#include "kadoka/dataset/dataset_transformer.hpp"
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

// {
//   責務: [to_stop_policy_config: SearchLimitsの時間上限をInferenceStopPolicyの時間停止設定へ写す],
//   処理: [1: 時間上限が無ければ nullopt を返す（外部cancelだけで止まる inf 相当）] [2: 負の上限は0として扱う] [3: 時間停止だけを有効にした設定を返す],
//   引数: [limits: 探索の上限],
//   戻り値: [config: 時間停止だけを有効にした設定。時間上限が無ければ nullopt],
//   副作用: [なし]
// }
std::optional<shogi::ai_package::StopPolicyConfig> to_stop_policy_config(const shogi::SearchLimits& limits) {
    if (!limits.time_limit.has_value())
        return std::nullopt;
    shogi::ai_package::TimeStopConfig time;
    time.budget = std::max(std::chrono::milliseconds{0}, *limits.time_limit);
    shogi::ai_package::StopPolicyConfig config;
    config.time = time;
    return config;
}

MerrySlimeEngine::MerrySlimeEngine(MerrySlimeConfig config, std::vector<std::shared_ptr<const RootScorer>> scorers,
                                   std::vector<std::shared_ptr<const PriorProvider>> priors)
    : config_(std::move(config)), confidence_(config_.confidence), scorers_(std::move(scorers)),
      priors_(std::move(priors)) {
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
    // 各版は独立に入れ、重み・定跡・探索パラメータの変更を区別できるようにする。
    text += ";policy=" + config_.policy_version + ";value=" + config_.value_version +
            ";opening=" + config_.opening_version + ";search=" + config_.search_params_version;
    const ConfidenceConfig& conf = confidence_.config();
    std::snprintf(number, sizeof(number), "/%d/%.17g/%d", conf.min_depth, conf.full_gap, conf.required_stable_depths);
    text += ";conf=" + std::string(confidence_.version()) + number;
    for (const auto& s : scorers_)
        text += ";scorer=" + s->name();
    for (const auto& p : priors_)
        text += ";prior=" + p->name();
    // 設定hashは Dataset Registry と同じ SHA-256（小文字64桁）で作る。
    return dataset::sha256_hex(text);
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
    // 時間上限は既存の InferenceStopPolicy（時間停止）へ委ねる。Strict は時間に依存しないため無視する。
    // 時間上限が無い（inf相当）場合は cancel だけで止まる。
    std::optional<shogi::ai_package::InferenceStopPolicy> stop_policy;
    if (config_.determinism == DeterminismLevel::Logical)
        if (const auto stop_config = to_stop_policy_config(limits))
            stop_policy.emplace(*stop_config, shogi::ai_package::steady_millisecond_clock());

    std::vector<move_selector::ScoredMove> scored;
    telemetry_.stop_reason = "complete";
    for (const shogi::Move& move : moves) {
        if (cancel_.load()) {
            telemetry_.stop_reason = "cancel";
            break;
        }
        if (stop_policy) {
            shogi::ai_package::StopObservation observation;
            observation.inference_count = static_cast<std::uint64_t>(scored.size());
            if (stop_policy->evaluate(observation).stop) {
                telemetry_.stop_reason = "time_limit";
                break;
            }
        }
        std::vector<score_fusion::FusionInput> inputs;
        for (const auto& scorer : scorers_)
            inputs.push_back(scorer->score(position, move, depth, node_limit));
        for (const auto& prior : priors_)
            inputs.push_back(prior->prior(position, move));
        const std::optional<double> fused = fusion_.fuse(inputs);
        if (fused.has_value())
            scored.push_back({move, *fused});
    }
    telemetry_.candidates = scored.size();

    // 1つも評価できなければ、合法手の決定的先頭へ戻す。
    if (scored.empty()) {
        result.best_move = moves.front();
        result.info = "stop=" + telemetry_.stop_reason + ";fallback=first_legal;hash=" + telemetry_.config_hash;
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
    return result;
}

// {
//   責務: [make_dataset_provenance: 探索由来データの出自（生成元・設定hash）をDatasetMetadataの項目へ写す],
//   処理: [1: 生成元のモデル名に merry_slime を入れる] [2: 生成元の版と search_config_hash に engine の config_hash を入れる] [3: 対戦相手の項目を引数から入れる],
//   引数: [engine: 生成元のEngine] [dataset_id: データの識別子] [opponent_model_id: 対戦相手（無ければ空）] [opponent_model_version: 対戦相手の版],
//   戻り値: [metadata: 出自の項目だけ埋めた写し。role・created_at・licenseは呼び出し側が決める],
//   副作用: [なし]
// }
dataset::DatasetMetadata make_dataset_provenance(const MerrySlimeEngine& engine, const std::string& dataset_id,
                                                 const std::string& opponent_model_id,
                                                 const std::string& opponent_model_version) {
    dataset::DatasetMetadata metadata;
    metadata.dataset_id = dataset_id;
    metadata.generator_model_id = engine.name();
    metadata.generator_model_version = engine.config_hash();
    metadata.opponent_model_id = opponent_model_id;
    metadata.opponent_model_version = opponent_model_version;
    metadata.search_config_hash = engine.config_hash();
    // 対戦相手がいなければ自己対局、いれば外部のAIとの対局由来として記録する。
    metadata.source_type = opponent_model_id.empty() ? "self_play" : "external";
    return metadata;
}

} // namespace kadoka::merry_slime
