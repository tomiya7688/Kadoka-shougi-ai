#include "kadoka/adaptive_hybrid/adaptive_hybrid_engine.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::adaptive_hybrid {
namespace {

using shogi::ai_package::AdaptiveSearchPolicy;
using shogi::ai_package::SearchStopMode;

/*
{
  "責務": {"move_key": "収束判定で指し手の同一性を比べる文字列を作る"},
  "引数": {"move": "指し手"},
  "戻り値": {"key": "移動元・移動先・打つ駒・成りを並べた文字列"}
}
*/
std::string move_key(const shogi::Move& move) {
    std::ostringstream out;
    if (move.from) {
        out << int{move.from->file} << ',' << int{move.from->rank};
    }
    out << '>' << int{move.to.file} << ',' << int{move.to.rank} << ':' << static_cast<int>(move.drop_piece) << ':'
        << move.promote;
    return out.str();
}

/*
{
  "責務": {"smaller": "2つの任意の上限のうち小さい方を返す"},
  "引数": {"a": "上限（空は無制限）", "b": "上限（空は無制限）"},
  "戻り値": {"limit": "両方空なら空"}
}
*/
template <typename T> std::optional<T> smaller(const std::optional<T>& a, const std::optional<T>& b) {
    if (a && b) {
        return std::min(*a, *b);
    }
    return a ? a : b;
}

/*
{
  "責務": {"optional_text": "任意の値を文字列にする"},
  "引数": {"value": "値"},
  "戻り値": {"text": "空なら none"}
}
*/
template <typename T> std::string optional_text(const std::optional<T>& value) {
    if (!value) {
        return "none";
    }
    std::ostringstream out;
    out << *value;
    return out.str();
}

/* clang-format off */
}
/* clang-format on */

EvaluatorSource::EvaluatorSource(std::shared_ptr<const alpha_beta::Evaluator> evaluator)
    : evaluator_(std::move(evaluator)) {
    if (!evaluator_) {
        throw std::invalid_argument("evaluator must not be null");
    }
}

std::optional<EvaluationSample> EvaluatorSource::evaluate(const shogi::Position& position) const {
    return EvaluationSample{evaluator_->evaluate(position), 1.0, std::nullopt};
}

HybridEvaluator::HybridEvaluator(std::shared_ptr<const EvaluationSource> handcrafted,
                                 std::shared_ptr<const EvaluationSource> learned,
                                 std::shared_ptr<const score_fusion::ScoreFusion> fusion, HybridConfig config)
    : handcrafted_(std::move(handcrafted)), learned_(std::move(learned)), fusion_(std::move(fusion)), config_(config) {
    if (!handcrafted_ && !learned_) {
        throw std::invalid_argument("at least one evaluation source is required");
    }
    const auto valid_weight = [](double weight) { return std::isfinite(weight) && weight >= 0.0; };
    if (!valid_weight(config_.handcrafted_weight) || !valid_weight(config_.learned_weight) ||
        !std::isfinite(config_.disagreement_scale_cp) || config_.disagreement_scale_cp <= 0.0) {
        throw std::invalid_argument("invalid hybrid config");
    }
    if (!fusion_) {
        fusion_ = std::make_shared<score_fusion::WeightedFusion>();
    }
}

ScoreBreakdown HybridEvaluator::breakdown(const shogi::Position& position) const {
    const auto handcrafted = handcrafted_ ? handcrafted_->evaluate(position) : std::nullopt;
    const auto learned = learned_ ? learned_->evaluate(position) : std::nullopt;
    if (!handcrafted && !learned) {
        throw std::runtime_error("both handcrafted and learned evaluations are missing");
    }

    ScoreBreakdown result;
    score_fusion::FusionInput inputs[2];
    inputs[0].weight = config_.handcrafted_weight;
    inputs[1].weight = config_.learned_weight;
    if (handcrafted) {
        result.handcrafted_cp = handcrafted->score_cp;
        inputs[0].value = handcrafted->score_cp;
        inputs[0].confidence = handcrafted->confidence;
    }
    if (learned) {
        result.learned_cp = learned->score_cp;
        result.policy_entropy = learned->policy_entropy;
        inputs[1].value = learned->score_cp;
        inputs[1].confidence = learned->confidence;
    }
    if (handcrafted && learned) {
        const double gap = std::abs(static_cast<double>(handcrafted->score_cp) - learned->score_cp);
        result.disagreement = gap / (gap + config_.disagreement_scale_cp);
    }

    const auto fused = fusion_->fuse(inputs);
    const double value = fused ? *fused : static_cast<double>(handcrafted ? handcrafted->score_cp : learned->score_cp);
    constexpr double kBound = alpha_beta::kMateScore / 2;
    result.fused_cp = static_cast<int>(std::lround(std::clamp(value, -kBound, kBound)));
    return result;
}

int HybridEvaluator::evaluate(const shogi::Position& position) const {
    return breakdown(position).fused_cp;
}

confidence::ConfidenceInputs make_confidence_inputs(const IterationSample& sample) {
    confidence::ConfidenceInputs inputs;
    inputs.search_depth = static_cast<std::uint32_t>(std::max(sample.depth, 0));
    inputs.search_nodes = sample.nodes;
    inputs.search_time_ms = sample.elapsed_ms;
    inputs.engine_disagreement = sample.disagreement;
    inputs.policy_entropy = sample.policy_entropy;
    if (sample.second_score_cp) {
        inputs.candidate_gap_cp = std::abs(static_cast<double>(sample.score_cp) - *sample.second_score_cp);
    }
    if (sample.same_move && sample.previous_score_cp) {
        const double swing = std::abs(static_cast<double>(sample.score_cp) - *sample.previous_score_cp);
        inputs.result_consistency = *sample.same_move ? 1.0 / (1.0 + swing / kScoreSwingScaleCp) : 0.0;
    }
    return inputs;
}

std::string_view to_string(StopCause cause) noexcept {
    switch (cause) {
    case StopCause::TimeLimit:
        return "time_limit";
    case StopCause::Converged:
        return "converged";
    case StopCause::NodeLimit:
        return "node_limit";
    case StopCause::DepthLimit:
        return "depth_limit";
    case StopCause::TreeExhausted:
        return "tree_exhausted";
    case StopCause::ProvenMate:
        return "proven_mate";
    case StopCause::Cancelled:
        return "cancelled";
    case StopCause::NoLegalMoves:
        return "no_legal_moves";
    }
    return "unknown";
}

std::string format_diagnostics(const SearchDiagnostics& d) {
    std::ostringstream out;
    out << "mode=" << shogi::ai_package::to_string(d.mode) << " reason=" << (d.reason ? to_string(*d.reason) : "none")
        << " depth=" << d.completed_depth << " nodes=" << d.nodes << " elapsed_ms=" << d.elapsed.count()
        << " confidence=" << optional_text(d.confidence) << " stable=" << d.stable_count
        << " gap_cp=" << optional_text(d.candidate_gap_cp) << " handcrafted_cp=" << optional_text(d.root.handcrafted_cp)
        << " learned_cp=" << optional_text(d.root.learned_cp) << " fused_cp=" << d.root.fused_cp
        << " disagreement=" << optional_text(d.root.disagreement)
        << " model=" << (d.model_version.empty() ? "none" : d.model_version);
    return out.str();
}

AdaptiveHybridEngine::AdaptiveHybridEngine(std::shared_ptr<const EvaluationSource> handcrafted, EngineConfig config,
                                           shogi::ai_package::MillisecondClock clock)
    : handcrafted_(std::move(handcrafted)), config_(std::move(config)), clock_(std::move(clock)) {
    shogi::ai_package::validate_adaptive_search_policy(config_.policy);
    if (config_.time_margin.count() < 0) {
        throw std::invalid_argument("time_margin must not be negative");
    }
    /* 評価元と融合設定の不正は、生成時に検出する */
    const HybridEvaluator check(handcrafted_, nullptr, {}, config_.hybrid);
    if (!clock_) {
        clock_ = shogi::ai_package::steady_millisecond_clock();
    }
}

void AdaptiveHybridEngine::set_learned(std::shared_ptr<const EvaluationSource> learned, std::string model_version) {
    learned_ = std::move(learned);
    model_version_ = std::move(model_version);
}

void AdaptiveHybridEngine::set_cancel(std::function<bool()> cancel) {
    cancel_ = std::move(cancel);
}

void AdaptiveHybridEngine::set_iteration_listener(std::function<void(const SearchDiagnostics&)> listener) {
    listener_ = std::move(listener);
}

std::string AdaptiveHybridEngine::name() const {
    return "adaptive_hybrid";
}

shogi::SearchResult AdaptiveHybridEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    const auto start = clock_();
    AdaptiveSearchPolicy policy = config_.policy;
    if (policy.mode == SearchStopMode::Full && (limits.node_limit || limits.depth_limit)) {
        throw shogi::ai_package::AdaptiveSearchPolicyError(
            shogi::ai_package::AdaptiveSearchPolicyErrorCode::NodeOrDepthLimitInFull, "limits",
            "inf モードはノード上限と深さ上限を指定できません");
    }

    /* 対局時計の時間は打ち切りの上限。余裕を引き、最低1msにする */
    std::optional<std::chrono::milliseconds> hard_time = smaller(policy.time_limit, limits.time_limit);
    if (hard_time) {
        hard_time = std::max(std::chrono::milliseconds{1}, *hard_time - config_.time_margin);
    }
    if (policy.mode == SearchStopMode::Time) {
        policy.time_limit = hard_time;
    }
    const auto node_limit = smaller(policy.node_limit, limits.node_limit);
    const auto depth_limit = smaller(policy.depth_limit, limits.depth_limit);

    /* 探索中にモデルが差し替わらないよう、この時点の評価元で固定する */
    const HybridEvaluator evaluator(handcrafted_, learned_, {}, config_.hybrid);
    diagnostics_ = {};
    diagnostics_.mode = policy.mode;
    diagnostics_.model_version = model_version_;

    shogi::SearchResult output;
    const auto finish = [&](StopCause cause) {
        diagnostics_.reason = cause;
        diagnostics_.elapsed = clock_() - start;
        output.depth = static_cast<unsigned>(diagnostics_.completed_depth);
        output.nodes = diagnostics_.nodes;
        output.info = format_diagnostics(diagnostics_);
    };

    if (shogi::generate_legal_moves(position).empty()) {
        output.action = shogi::EngineAction::Resign;
        output.score_cp = -alpha_beta::kMateScore;
        finish(StopCause::NoLegalMoves);
        return output;
    }
    diagnostics_.root = evaluator.breakdown(position);

    shogi::ai_package::AdaptiveStopController controller(policy, clock_);
    std::optional<StopCause> cause;
    std::optional<std::string> previous_move;
    std::optional<int> previous_score;
    bool cancelled = false;

    alpha_beta::SearchOptions options;
    constexpr auto kMaxNodes = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    constexpr int kMaxDepth = std::numeric_limits<int>::max() - 1;
    options.node_limit = static_cast<std::int64_t>(std::min(node_limit.value_or(kMaxNodes), kMaxNodes));
    options.max_depth =
        static_cast<int>(std::min<std::uint64_t>(depth_limit.value_or(static_cast<unsigned>(kMaxDepth)), kMaxDepth));
    if (hard_time) {
        options.time_limit_ms = hard_time->count();
    }
    if (cancel_) {
        options.should_abort = [&] {
            cancelled = cancelled || cancel_();
            return cancelled;
        };
    }
    options.on_iteration = [&](const alpha_beta::IterationReport& report) {
        const std::string key = move_key(report.best_move);
        IterationSample sample;
        sample.depth = report.depth;
        sample.nodes = report.nodes;
        if (policy.mode == SearchStopMode::Time) {
            sample.elapsed_ms = static_cast<std::uint64_t>(std::max<std::int64_t>((clock_() - start).count(), 0));
        }
        sample.score_cp = report.score;
        sample.second_score_cp = report.second_score;
        sample.previous_score_cp = previous_score;
        if (previous_move) {
            sample.same_move = *previous_move == key;
        }
        sample.disagreement = diagnostics_.root.disagreement;
        sample.policy_entropy = diagnostics_.root.policy_entropy;
        const double confidence = scorer_.score(make_confidence_inputs(sample)).confidence;
        previous_move = key;
        previous_score = report.score;

        const auto reason = controller.observe({key, report.score, confidence});
        diagnostics_.completed_depth = report.depth;
        diagnostics_.nodes = report.nodes;
        diagnostics_.elapsed = clock_() - start;
        diagnostics_.confidence = confidence;
        diagnostics_.stable_count = controller.stable_count();
        diagnostics_.candidate_gap_cp =
            report.second_score ? std::optional<int>(report.score - *report.second_score) : std::nullopt;

        /* 読み切りと詰みの確定は、探索結果が変わらないのでどのモードでも終える */
        if (report.exhausted) {
            cause = StopCause::TreeExhausted;
        } else if (std::abs(report.score) >= alpha_beta::kMateScore - report.depth) {
            cause = StopCause::ProvenMate;
        } else if (reason == shogi::ai_package::AdaptiveStopReason::TimeLimit) {
            cause = StopCause::TimeLimit;
        } else if (reason == shogi::ai_package::AdaptiveStopReason::Converged) {
            cause = StopCause::Converged;
        }
        if (listener_) {
            listener_(diagnostics_);
        }
        return cause.has_value();
    };

    const auto found = alpha_beta::AlphaBetaSearch(evaluator).search(position, options);
    diagnostics_.nodes = found.nodes;
    diagnostics_.completed_depth = found.depth_reached;
    output.best_move = *found.best_move;
    output.score_cp = found.score;

    if (!cause) {
        if (cancelled) {
            cause = StopCause::Cancelled;
        } else if (depth_limit && static_cast<unsigned>(found.depth_reached) >= *depth_limit) {
            cause = StopCause::DepthLimit;
        } else if (node_limit && found.nodes >= *node_limit) {
            cause = StopCause::NodeLimit;
        } else {
            cause = StopCause::TimeLimit;
        }
    }
    finish(*cause);
    return output;
}

} // namespace kadoka::adaptive_hybrid
