#include "kadoka/fuzzy/engine.hpp"

#include "kadoka/fuzzy/firing_log.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::fuzzy {

// {
//   責務: [FuzzyEvaluator: 知識を検査して保持する],
//   引数: [knowledge: 知識] [method: 方式],
//   エラー: [不正な知識は invalid_argument]
// }
FuzzyEvaluator::FuzzyEvaluator(KnowledgeSet knowledge, InferenceMethod method)
    : knowledge_(std::move(knowledge)), method_(method) {
    if (!validate_knowledge(knowledge_)) {
        throw std::invalid_argument("invalid fuzzy knowledge");
    }
}

// {
//   責務: [evaluate: 局面評価の出力を整数にする],
//   引数: [position: 局面],
//   戻り値: [評価値]
// }
int FuzzyEvaluator::evaluate(const shogi::Position& position) const {
    const auto result = infer_knowledge(knowledge_, extract_shogi_features(position), method_);
    const double value = result.outputs[static_cast<std::size_t>(OutputKind::Evaluation)].value;
    return static_cast<int>(std::lround((value - 0.5) * 2.0 * kEvaluationScale));
}

// {
//   責務: [evaluate: 同じ特徴の線形和を返す],
//   引数: [position: 局面],
//   戻り値: [評価値]
// }
int LinearFeatureEvaluator::evaluate(const shogi::Position& position) const {
    // ShogiFeature の順の重みと中立点（暫定値、#440）。
    constexpr double weights[kShogiFeatureCount] = {-900.0, 900.0, 200.0, 6000.0, 800.0, 400.0, 300.0, 200.0, 0.0};
    constexpr double centers[kShogiFeatureCount] = {0.3, 0.3, 0.3, 0.5, 0.5, 0.5, 0.0, 0.5, 0.0};
    const auto features = extract_shogi_features(position);
    double score = 0.0;
    for (std::size_t i = 0; i < kShogiFeatureCount; ++i) {
        if (features[i]) {
            score += weights[i] * (*features[i] - centers[i]);
        }
    }
    return static_cast<int>(std::lround(score));
}

// {
//   責務: [make_named_evaluator: 名前から評価器を作る],
//   引数: [name: 評価器の名前],
//   戻り値: [評価器、知らない名前は nullptr]
// }
std::unique_ptr<alpha_beta::Evaluator> make_named_evaluator(std::string_view name) {
    if (name == "fuzzy") {
        return std::make_unique<FuzzyEvaluator>(initial_knowledge());
    }
    if (name == "fuzzy_sugeno") {
        return std::make_unique<FuzzyEvaluator>(initial_knowledge(), InferenceMethod::Sugeno);
    }
    if (name == "fuzzy_linear") {
        return std::make_unique<LinearFeatureEvaluator>();
    }
    return nullptr;
}

// {
//   責務: [FuzzySearchEngine: 設定から評価器を作る],
//   引数: [config: 設定],
//   エラー: [不正な設定は invalid_argument]
// }
FuzzySearchEngine::FuzzySearchEngine(FuzzyEngineConfig config) : config_(std::move(config)) {
    if (config_.max_depth < 1 || config_.node_limit < 1 || config_.quiescence_depth < 0) {
        throw std::invalid_argument("fuzzy engine depth and node limit must be at least 1, quiescence not negative");
    }
    if (config_.linear_baseline) {
        evaluator_ = std::make_unique<LinearFeatureEvaluator>();
    } else {
        evaluator_ = std::make_unique<FuzzyEvaluator>(config_.knowledge, config_.method);
    }
}

// {
//   責務: [name: Engine 名を返す],
//   戻り値: [fuzzy_piyoru]
// }
std::string FuzzySearchEngine::name() const {
    return "fuzzy_piyoru";
}

// {
//   責務: [search: 最善手を選ぶ],
//   引数: [position: 局面] [limits: 制限],
//   戻り値: [探索結果],
//   処理: [1: 設定を作る] [2: 探索する] [3: ログを付ける]
// }
shogi::SearchResult FuzzySearchEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    alpha_beta::SearchOptions options;
    options.max_depth = config_.max_depth;
    if (limits.depth_limit) {
        options.max_depth = static_cast<int>(
            std::min<unsigned long long>(*limits.depth_limit, static_cast<unsigned long long>(config_.max_depth)));
    }
    options.node_limit = limits.node_limit ? static_cast<std::int64_t>(*limits.node_limit) : config_.node_limit;
    options.quiescence_depth = config_.quiescence_depth;
    if (limits.time_limit) {
        options.time_limit_ms = limits.time_limit->count();
    }
    const auto outcome = alpha_beta::AlphaBetaSearch(*evaluator_).search(position, options);

    shogi::SearchResult result;
    result.score_cp = outcome.score;
    result.nodes = outcome.nodes;
    result.depth = static_cast<unsigned>(outcome.depth_reached);
    result.info = "fuzzy_piyoru evaluator=" + std::string(config_.linear_baseline ? "linear" : "fuzzy") +
                  " depth=" + std::to_string(outcome.depth_reached);
    if (!outcome.best_move) {
        result.action = shogi::EngineAction::Resign;
        return result;
    }
    result.best_move = *outcome.best_move;
    if (!config_.linear_baseline) {
        const auto inferred = infer_knowledge(
            config_.knowledge, extract_shogi_features(position.after_move(result.best_move)), config_.method);
        result.info += " knowledge=" + config_.knowledge.version + " after_move_opponent_view=" +
                       format_firing_log(inferred.outputs[static_cast<std::size_t>(OutputKind::Evaluation)]);
    }
    return result;
}

// {
//   責務: [make_fuzzy_participant: 競技個体を作る],
//   引数: [config: 設定],
//   戻り値: [個体],
//   エラー: [不正な設定は invalid_argument]
// }
best::Participant make_fuzzy_participant(const FuzzyEngineConfig& config) {
    if (config.max_depth < 1 || config.node_limit < 1 || config.quiescence_depth < 0) {
        throw std::invalid_argument("fuzzy engine depth and node limit must be at least 1, quiescence not negative");
    }
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = "fuzzy_piyoru";
    participant.layer = best::LayerType::raw;
    participant.model_id = "kadoka.shogi.fuzzy_piyoru";
    participant.model_version = config.linear_baseline ? "linear-baseline-v1" : config.knowledge.version;
    participant.search_config_hash = best::compute_config_hash(std::map<std::string, std::string>{
        {"knowledge", config.linear_baseline ? "linear" : serialize_knowledge(config.knowledge)},
        {"method", config.method == InferenceMethod::Mamdani ? "mamdani" : "sugeno"},
        {"max_depth", std::to_string(config.max_depth)},
        {"node_limit", std::to_string(config.node_limit)},
        {"quiescence_depth", std::to_string(config.quiescence_depth)},
    });
    participant.orchestrator_config_hash =
        best::compute_config_hash(std::map<std::string, std::string>{{"orchestrator", "none"}});
    participant.time_control_config_hash =
        best::compute_config_hash(std::map<std::string, std::string>{{"time_control", "search_limits"}});
    participant.id = best::participant_id(participant);
    const auto errors = best::validate_participant(participant);
    if (!errors.empty()) {
        throw std::invalid_argument("fuzzy participant is invalid: " + errors.front());
    }
    return participant;
}

} // namespace kadoka::fuzzy
