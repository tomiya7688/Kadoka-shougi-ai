#include "kadoka/katai/katai_engine.hpp"

#include "kadoka/move_selector/move_selector.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/risk_search/risk_search_strategy.hpp"
#include "kadoka/score_fusion/score_fusion.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::katai {

namespace {

// {
//   責務: [kMaterialScale: 素材の悪化量を [0,1] に正規化する除数（暫定値。bad_move_evaluator.cpp と同じ。#200）],
//   補足: [#200 で実測後に定義する]
// }
constexpr double kMaterialScale = 20.0; // #200 の仮値

// {
//   責務: [kScoreScale: 融合危険度を score_cp（センチ相当）へ写す倍率],
//   補足: [安全度 (1 - 危険度) を 1000 倍して整数化する]
// }
constexpr double kScoreScale = 1000.0;

// {
//   責務: [validate_config: 設定の値が範囲内かを確かめ、外れていれば例外にする],
//   処理: [1: 閾値が [0,1] の有限値かを確かめる] [2: cvar_alpha が (0,1] の有限値かを確かめる]
//         [3: 重みが0以上の有限値で、合計が正かを確かめる],
//   引数: [config: 検証する設定],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 範囲外の値がある場合]
// }
void validate_config(const KataiConfig& config) {
    if (!std::isfinite(config.unsafe_threshold) || config.unsafe_threshold < 0.0 || config.unsafe_threshold > 1.0)
        throw std::invalid_argument("KataiConfig.unsafe_threshold must be finite in [0, 1]");
    if (!std::isfinite(config.cvar_alpha) || config.cvar_alpha <= 0.0 || config.cvar_alpha > 1.0)
        throw std::invalid_argument("KataiConfig.cvar_alpha must be finite in (0, 1]");
    const double weights[] = {config.weight_badness, config.weight_risk, config.weight_collapse, config.weight_search};
    double total = 0.0;
    for (const double weight : weights) {
        if (!std::isfinite(weight) || weight < 0.0)
            throw std::invalid_argument("KataiConfig weights must be finite and >= 0");
        total += weight;
    }
    if (total <= 0.0)
        throw std::invalid_argument("KataiConfig weights must sum to a positive value");
}

// {
//   責務: [make_strategy: 設定の方式に応じた危険探索の戦略を作る],
//   処理: [1: WorstCase なら最悪応手の戦略を作る] [2: Cvar なら alpha の戦略を作る],
//   引数: [config: 検証済みの設定],
//   戻り値: [strategy: 危険探索の戦略],
//   副作用: [なし],
//   エラー: [なし（設定は呼び出し前に検証済み）]
// }
std::unique_ptr<risk_search::RiskSearchStrategy> make_strategy(const KataiConfig& config) {
    if (config.risk_mode == RiskMode::Cvar)
        return std::make_unique<risk_search::CvarStrategy>(config.cvar_alpha);
    return std::make_unique<risk_search::WorstCaseStrategy>();
}

// {
//   責務: [same_move: 2つの指し手が同じ手かを判定する（Move に等値比較が無いため）],
//   処理: [1: 移動元（打ちは無し）を比べる] [2: 移動先・打つ駒・成りを比べる],
//   引数: [lhs: 一方の指し手] [rhs: もう一方の指し手],
//   戻り値: [same: 同じ手なら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [clamp_unit: 値を [0,1] の範囲へ収める],
//   引数: [value: 有限の値],
//   戻り値: [clamped: [0,1] の値],
//   副作用: [なし],
//   エラー: [なし]
// }
double clamp_unit(const double value) {
    return std::clamp(value, 0.0, 1.0);
}

} // namespace

std::string risk_mode_name(const RiskMode mode) {
    return mode == RiskMode::Cvar ? "cvar" : "worst_case";
}

KataiEngine::KataiEngine(KataiConfig config, std::unique_ptr<BadMoveEvaluator> evaluator, std::string name)
    : config_(config), evaluator_(std::move(evaluator)), name_(std::move(name)) {
    validate_config(config_);
    if (!evaluator_)
        throw std::invalid_argument("KataiEngine requires a BadMoveEvaluator");
}

std::string KataiEngine::name() const {
    return name_;
}

const KataiConfig& KataiEngine::config() const noexcept {
    return config_;
}

void KataiEngine::request_cancel() noexcept {
    cancel_requested_.store(true);
}

void KataiEngine::clear_cancel() noexcept {
    cancel_requested_.store(false);
}

std::vector<MoveAssessment> KataiEngine::analyze(const Position& position) const {
    return analyze_limited(position, std::nullopt);
}

std::vector<MoveAssessment>
KataiEngine::analyze_limited(const Position& position,
                             const std::optional<std::chrono::steady_clock::time_point> deadline) const {
    const std::vector<Move> moves = shogi::generate_legal_moves(position);
    if (moves.empty())
        return {};

    const std::vector<BadMoveScore> scores = evaluator_->evaluate(position, moves);
    if (scores.size() != moves.size())
        throw std::runtime_error("BadMoveEvaluator must return one score per legal move");
    for (const BadMoveScore& score : scores) {
        if (!is_valid_score(score))
            throw std::runtime_error("BadMoveEvaluator returned a score outside [0, 1]");
    }

    const shogi::Color mover = position.side_to_move();
    const double baseline = material_balance(position, mover);
    const auto strategy = make_strategy(config_);
    const score_fusion::WeightedFusion fusion;

    std::vector<MoveAssessment> assessments;
    assessments.reserve(moves.size());
    for (std::size_t index = 0; index < moves.size(); ++index) {
        // 先頭の1手は必ず評価する（合法手があれば必ず指し手を返すため）。
        // 2手目以降は、中断要求か期限切れで評価を打ち切る。
        if (index > 0) {
            if (cancel_requested_.load())
                break;
            if (deadline && std::chrono::steady_clock::now() >= *deadline)
                break;
        }
        const Position after = position.after_move(moves[index]);
        const std::vector<Move> replies = shogi::generate_legal_moves(after);

        // 応手ごとの素材差（手番側から見て高いほど良い）を危険探索で集約する。
        // 応手が無い手は詰みに近い完勝なので、悪化量は0とする。
        double search_danger = 0.0;
        if (!replies.empty()) {
            std::vector<double> values;
            values.reserve(replies.size());
            for (const Move& reply : replies)
                values.push_back(material_balance(after.after_move(reply), mover) - baseline);
            const std::optional<double> aggregated = strategy->aggregate(values);
            if (aggregated)
                search_danger = clamp_unit(-*aggregated / kMaterialScale);
        }

        const BadMoveScore& score = scores[index];
        const std::vector<score_fusion::FusionInput> inputs = {
            {score.badness, 1.0, config_.weight_badness, score.confidence},
            {score.risk, 1.0, config_.weight_risk, score.confidence},
            {score.collapse, 1.0, config_.weight_collapse, score.confidence},
            {search_danger, 1.0, config_.weight_search, 1.0},
        };
        const std::optional<double> fused = fusion.fuse(inputs);
        if (!fused)
            throw std::runtime_error("Score Fusion could not combine the components");

        MoveAssessment assessment;
        assessment.move = moves[index];
        assessment.fused_danger = clamp_unit(*fused);
        assessment.search_danger = search_danger;
        assessment.score = score;
        assessments.push_back(assessment);
    }
    return assessments;
}

SearchResult KataiEngine::search(const Position& position, const SearchLimits& limits) {
    // 期限は search の開始時刻から time_limit 後にする。time_limit が無ければ打ち切らない。
    std::optional<std::chrono::steady_clock::time_point> deadline;
    if (limits.time_limit)
        deadline = std::chrono::steady_clock::now() + *limits.time_limit;
    const std::vector<MoveAssessment> assessments = analyze_limited(position, deadline);
    const std::size_t total_moves = shogi::generate_legal_moves(position).size();

    SearchResult result;
    if (assessments.empty()) {
        // 合法手が無い局面は投了にする（詰みの判定は終局判定側が行う）。
        result.action = shogi::EngineAction::Resign;
        result.info = "katai: no legal moves";
        return result;
    }

    std::vector<move_selector::DangerCandidate> candidates;
    candidates.reserve(assessments.size());
    for (const MoveAssessment& assessment : assessments)
        candidates.push_back({assessment.move, assessment.fused_danger});

    // 安全候補の最善、全候補が危険なら least-bad を選ぶ。投了はしない。
    const std::optional<Move> chosen = move_selector::select_safest_or_least_bad(candidates, config_.unsafe_threshold);
    if (!chosen)
        throw std::runtime_error("select_safest_or_least_bad returned no move for legal moves");

    const auto found = std::find_if(assessments.begin(), assessments.end(),
                                    [&](const MoveAssessment& item) { return same_move(item.move, *chosen); });
    result.best_move = *chosen;
    result.depth = 2;
    result.nodes = assessments.size();
    result.score_cp = found == assessments.end()
                          ? 0
                          : static_cast<std::int32_t>(std::llround((1.0 - found->fused_danger) * kScoreScale));
    result.info =
        "katai risk=" + risk_mode_name(config_.risk_mode) + " threshold=" + std::to_string(config_.unsafe_threshold);
    if (assessments.size() < total_moves)
        result.info += " partial=" + std::to_string(assessments.size()) + "/" + std::to_string(total_moves);
    return result;
}

} // namespace kadoka::katai
