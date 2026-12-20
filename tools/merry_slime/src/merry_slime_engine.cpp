#include "kadoka/merry_slime/merry_slime_engine.hpp"

#include "kadoka/merry_slime/stop_gate.hpp"
#include "kadoka/move_selector/move_selector.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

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

// {
//   責務: [stop_reason_name: 停止種別を telemetry の停止理由の文字列へ写す],
//   処理: [1: 時間・推論回数・確信度の種別を対応する文字列へ変換する] [2: それ以外は空の理由を返す],
//   引数: [kind: 停止方針が返した種別],
//   戻り値: [reason: telemetry の停止理由],
//   副作用: [なし]
// }
std::string stop_reason_name(const shogi::ai_package::StopKind kind) {
    switch (kind) {
    case shogi::ai_package::StopKind::Time:
        return "time_limit";
    case shogi::ai_package::StopKind::InferenceCount:
        return "inference_limit";
    case shogi::ai_package::StopKind::Confidence:
        return "confidence";
    case shogi::ai_package::StopKind::None:
        break;
    }
    return "";
}

// {
//   責務: [ConfidenceEvidence: 評価済み候補から集めた確信度の根拠（ノード数・成分の不一致）を保持する],
//   フィールド: [has_nodes: ノード数を計測済みか] [nodes: 評価した候補のノード数の合計]
//              [disagreement_sum: 成分が2つ以上ある候補の不一致の合計] [disagreement_count: 不一致を計測した候補数],
//   補足: [統合の値には使わない。ノード数はnode_limitで決まるため決定論的で、Strictでも停止判定は再現する]
// }
struct ConfidenceEvidence {
    bool has_nodes = false;
    std::uint64_t nodes = 0;
    double disagreement_sum = 0.0;
    std::size_t disagreement_count = 0;
};

// {
//   責務: [kDisagreementFullCp: 成分の食い違いを1とみなす差（cp相当）を表す],
//   値: [100.0: 仮の基準値（#16 食い違い指標の基準は対局データで検証して見直す）],
//   補足: [値を変えると確信度の結果が変わるため、版と設定hashの扱いを見直すこと（#16）]
// }
inline constexpr double kDisagreementFullCp = 100.0; // #16

// {
//   責務: [spread_disagreement: 1候補の評価成分の食い違いを0から1へ正規化する],
//   処理: [1: 有限な値を統合と同じ正規化単位（value/scale）で集める] [2: 2つ未満なら計測しない] [3: 最大と最小の差をcp相当へ換算し、kDisagreementFullCpで割って1以下に丸める],
//   引数: [components: 1候補の評価成分の入力],
//   戻り値: [disagreement: 0から1の食い違い。計測できなければnullopt],
//   副作用: [なし]
// }
std::optional<double> spread_disagreement(const std::vector<score_fusion::FusionInput>& components) {
    std::optional<double> low;
    std::optional<double> high;
    std::size_t count = 0;
    for (const auto& component : components) {
        if (!component.value || !std::isfinite(*component.value) || !(component.scale > 0.0))
            continue;
        const double normalized = *component.value / component.scale;
        low = low ? std::min(*low, normalized) : normalized;
        high = high ? std::max(*high, normalized) : normalized;
        ++count;
    }
    if (count < 2)
        return std::nullopt;
    const double spread_cp = (*high - *low) * 100.0;
    return std::min(1.0, spread_cp / kDisagreementFullCp);
}

// {
//   責務: [confidence_from_search: 評価済み候補の現状から確信度を計算し、確信度停止の観測にする],
//   処理: [1: 探索深さを根拠にする] [2: 2候補以上なら最善と次点の差（cp相当へ換算）を根拠に加える] [3: ノード数を計測済みなら根拠に加える] [4: 成分の不一致を計測済みならその平均を根拠に加える] [5: 既定scorerで等重み集約し0から1の値を返す],
//   引数: [scorer: 既定の信頼度計算器] [depth: 探索深さ] [scored: 評価済み候補と統合値] [evidence: 評価済み候補から集めた根拠],
//   戻り値: [confidence: 0から1の確信度],
//   副作用: [なし],
//   エラー: [std::invalid_argument: scorerが入力を拒否した場合]
// }
double confidence_from_search(const confidence::DefaultConfidenceScorer& scorer, const int depth,
                              const std::vector<move_selector::ScoredMove>& scored, const ConfidenceEvidence& evidence) {
    confidence::ConfidenceInputs inputs;
    inputs.search_depth = static_cast<std::uint32_t>(depth);
    if (scored.size() >= 2) {
        double best = scored.front().score;
        double second = -std::numeric_limits<double>::infinity();
        for (std::size_t i = 1; i < scored.size(); ++i) {
            const double value = scored[i].score;
            if (value > best) {
                second = best;
                best = value;
            } else if (value > second) {
                second = value;
            }
        }
        // 統合値は cp/100 相当なので、差を cp へ換算し、負にはしない。
        inputs.candidate_gap_cp = std::max(0.0, (best - second) * 100.0);
    }
    if (evidence.has_nodes)
        inputs.search_nodes = evidence.nodes;
    if (evidence.disagreement_count > 0)
        inputs.engine_disagreement = evidence.disagreement_sum / static_cast<double>(evidence.disagreement_count);
    return scorer.score(inputs).confidence;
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
    // 確信度の根拠として、実際に使ったノード数を渡す（統合の値には使わない）。
    input.nodes = found.nodes;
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
    if (config_.inference_limit && *config_.inference_limit == 0)
        throw std::invalid_argument("inference limit must be at least 1");
    if (config_.confidence_stop) {
        const auto& stop = *config_.confidence_stop;
        if (!std::isfinite(stop.threshold) || stop.threshold < 0.0 || stop.threshold > 1.0)
            throw std::invalid_argument("confidence threshold must be within [0, 1]");
        if (stop.consecutive_checks == 0)
            throw std::invalid_argument("confidence consecutive checks must be at least 1");
    }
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
    text += config_.inference_limit ? ";inf=" + std::to_string(*config_.inference_limit) : ";inf=none";
    if (config_.confidence_stop) {
        std::snprintf(number, sizeof(number), ";conf=%.17g,%u", config_.confidence_stop->threshold,
                      static_cast<unsigned>(config_.confidence_stop->consecutive_checks));
        text += number;
        text += ";confev=depth,gap,nodes,disagreement;disfull=" + std::to_string(kDisagreementFullCp);
    } else {
        text += ";conf=none";
    }
    text += ";confver=" + std::string(confidence_scorer_.version());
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
    // Strict は時間に依存しないため、時間上限を外して停止方針へ渡す。
    shogi::SearchLimits stop_limits = limits;
    if (config_.determinism == DeterminismLevel::Strict)
        stop_limits.time_limit.reset();
    StopRuleConfig rules;
    rules.max_inferences = config_.inference_limit;
    rules.confidence = config_.confidence_stop;
    SearchStopGate stop_gate(stop_limits, shogi::ai_package::steady_millisecond_clock(), rules);

    std::vector<move_selector::ScoredMove> scored;
    std::vector<double> fused_values;
    ConfidenceEvidence evidence;
    telemetry_.stop_reason = "complete";
    std::uint64_t attempts = 0;
    for (const shogi::Move& move : moves) {
        if (cancel_.load()) {
            telemetry_.stop_reason = "cancel";
            break;
        }
        // 時間・推論回数・確信度は既存の停止方針（InferenceStopPolicy）で判定する。確信度は評価済み候補から計算する。
        std::optional<double> confidence_value;
        if (config_.confidence_stop)
            confidence_value = confidence_from_search(confidence_scorer_, depth, scored, evidence);
        telemetry_.last_confidence = confidence_value;
        const shogi::ai_package::StopDecision decision = stop_gate.check(attempts, confidence_value);
        if (decision.stop) {
            telemetry_.stop_reason = stop_reason_name(decision.kind);
            break;
        }
        ++attempts;
        std::vector<score_fusion::FusionInput> inputs;
        for (const auto& scorer : scorers_)
            inputs.push_back(scorer->score(position, move, depth, node_limit));
        for (const auto& prior : priors_)
            inputs.push_back(prior->prior(position, move));
        // 確信度の根拠として、この候補のノード数と成分の食い違いを集める。
        evidence.has_nodes = true;
        for (const auto& input : inputs)
            evidence.nodes += input.nodes;
        if (const std::optional<double> disagreement = spread_disagreement(inputs)) {
            evidence.disagreement_sum += *disagreement;
            ++evidence.disagreement_count;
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

} // namespace kadoka::merry_slime
