#include "kadoka/merry_slime/merry_slime_engine.hpp"

#include "kadoka/merry_slime/stop_gate.hpp"
#include "kadoka/move_selector/move_selector.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::merry_slime {
namespace {

// 規則由来の勝ち・負けを表す統合値。詰みの基準点を、統合値の単位（scale=100 の cp/100 相当）へ換算した値。
constexpr double kRuleWinScore = static_cast<double>(alpha_beta::kMateScore) / 100.0;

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
//   責務: [confidence_from_search: 評価済み候補の現状から確信度を計算し、確信度停止の観測にする],
//   処理: [1: 探索深さを根拠にする] [2: 2候補以上なら最善と次点の差（cp相当へ換算）を根拠に加える] [3: 既定scorerで等重み集約し0から1の値を返す],
//   引数: [scorer: 既定の信頼度計算器] [depth: 探索深さ] [scored: 評価済み候補と統合値],
//   戻り値: [confidence: 0から1の確信度],
//   副作用: [なし],
//   エラー: [std::invalid_argument: scorerが入力を拒否した場合]
// }
double confidence_from_search(const confidence::DefaultConfidenceScorer& scorer, const int depth,
                              const std::vector<move_selector::ScoredMove>& scored) {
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
    return scorer.score(inputs).confidence;
}

/*
{
  "責務": { "rule_value_for_candidate": "候補手の着手後が履歴上の千日手の4回目なら、規則由来の固定値を返す" },
  "処理": [
    "同一局面は4回必要なため、履歴が3局面未満なら規則を使わず nullopt を返す",
    "履歴の末尾に着手後の局面を足し、adjudicate_repetition で裁定する（判定規則は複製しない）",
    "引き分けは 0、連続王手の反則負けは根の手番側から見て勝ち（相手）または負け（手番側）の固定値にする"
  ],
  "引数": {
    "root": "根の局面（履歴の末尾と一致する）",
    "history": "探索対象を末尾とする履歴。読み取りのみ",
    "move": "根の合法手"
  },
  "戻り値": { "value": "規則で決まった統合値。該当しなければ nullopt" },
  "副作用": "一時的な vector を確保する。引数は変更しない",
  "補足": [
    "統合値は部品の値より常に優先される（学習評価より規則を優先する）",
    "探索木の内部の千日手は対象外で、根の候補だけを裁定する"
  ]
}
*/
std::optional<double> rule_value_for_candidate(const shogi::Position& root, std::span<const shogi::Position> history,
                                               const shogi::Move& move) {
    // 同一局面の4回目は履歴3局面と子局面で成立するため、それ未満では判定を省く（判定結果は変わらない）
    if (history.size() < 3) {
        return std::nullopt;
    }
    std::vector<shogi::Position> combined(history.begin(), history.end());
    combined.push_back(root.after_move(move));
    const shogi::RepetitionResult repetition = shogi::adjudicate_repetition(combined);
    const shogi::Color mover = root.side_to_move();
    switch (repetition.status) {
    case shogi::RepetitionStatus::None:
        return std::nullopt;
    case shogi::RepetitionStatus::Draw:
        return 0.0;
    case shogi::RepetitionStatus::BlackLosesPerpetualCheck:
        // 先手が連続王手をしていた場合、根の手番が先手なら反則負け、後手なら勝ち。
        return mover == shogi::Color::Black ? -kRuleWinScore : kRuleWinScore;
    case shogi::RepetitionStatus::WhiteLosesPerpetualCheck:
        // 後手が連続王手をしていた場合、根の手番が後手なら反則負け、先手なら勝ち。
        return mover == shogi::Color::White ? -kRuleWinScore : kRuleWinScore;
    }
    return std::nullopt;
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
    } else {
        text += ";conf=none";
    }
    text += ";confver=" + std::string(confidence_scorer_.version());
    // 根の千日手の規則値（引き分け0・反則負けの固定値）の版。履歴つき探索の結果に効くため hash へ含める。
    text += ";rep=v1";
    for (const auto& s : scorers_)
        text += ";scorer=" + s->name();
    for (const auto& p : priors_)
        text += ";prior=" + p->name();
    // 定跡を接続した探索は結果が変わるため、接続時だけ hash へ含める（Issue #74）。
    if (opening_book_)
        text += ";book=" + opening_book_->name();
    std::snprintf(number, sizeof(number), "%016llx", static_cast<unsigned long long>(fnv1a(text)));
    return number;
}

void MerrySlimeEngine::set_opening_book(std::shared_ptr<const opening::OpeningProvider> book) {
    opening_book_ = std::move(book);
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

bool MerrySlimeEngine::history_aware() const {
    return true;
}

shogi::SearchResult MerrySlimeEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    // 履歴なしの呼び出しは、千日手の規則値を使わずに探索する。
    return search_impl(position, limits, std::span<const shogi::Position>{});
}

shogi::SearchResult MerrySlimeEngine::search(const shogi::SearchRequest& request) {
    const std::span<const shogi::Position> history = request.history.positions;
    // 履歴が空なら末尾を比べられないため拒否する（既定の互換アダプタと同じ規則）。
    if (history.empty()) {
        throw std::invalid_argument("search request history must not be empty");
    }
    // 履歴の末尾が探索対象の局面と一致しなければ、履歴と探索対象がずれているため拒否する。
    if (!shogi::detail::same_position(history.back(), request.position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    return search_impl(request.position, request.limits, history);
}

shogi::SearchResult MerrySlimeEngine::search_impl(const shogi::Position& position, const shogi::SearchLimits& limits,
                                                  std::span<const shogi::Position> history) {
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

    // 定跡の手は探索より先に試す（Issue #74）。失敗（例外・不正な手・規則値の手）は探索へ戻す。
    if (opening_book_) {
        std::optional<shogi::Move> book_move;
        try {
            const std::optional<opening::OpeningChoice> choice =
                opening::choose_with_opening(*opening_book_, position.to_sfen(), opening_selector_, {});
            if (choice)
                book_move = choice->move;
        } catch (...) {
            // 定跡の例外は欠損として扱い、探索全体は止めない（Issue #16 の障害隔離と同じ規則）。
            ++telemetry_.provider_failures;
        }
        if (book_move) {
            const bool legal =
                std::any_of(moves.begin(), moves.end(), [&](const shogi::Move& m) { return same_move(m, *book_move); });
            if (legal && !rule_value_for_candidate(position, history, *book_move)) {
                telemetry_.opening_used = true;
                telemetry_.stop_reason = "opening";
                result.best_move = *book_move;
                result.info = "stop=opening;source=opening;hash=" + telemetry_.config_hash;
                return result;
            }
        }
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
            confidence_value = confidence_from_search(confidence_scorer_, depth, scored);
        const shogi::ai_package::StopDecision decision = stop_gate.check(attempts, confidence_value);
        if (decision.stop) {
            telemetry_.stop_reason = stop_reason_name(decision.kind);
            break;
        }
        ++attempts;
        // 履歴上の千日手は規則で決まるため、統合より優先し、部品を呼ばずに固定値で扱う。
        if (const std::optional<double> rule = rule_value_for_candidate(position, history, move)) {
            scored.push_back({move, *rule});
            ++telemetry_.rule_decided;
            continue;
        }
        // 部品の例外は候補単位の欠損として扱い、探索全体は止めない（Issue #16 の障害隔離）。
        std::vector<score_fusion::FusionInput> inputs;
        for (const auto& scorer : scorers_) {
            try {
                inputs.push_back(scorer->score(position, move, depth, node_limit));
            } catch (...) {
                ++telemetry_.provider_failures;
                inputs.emplace_back();
            }
        }
        for (const auto& prior : priors_) {
            try {
                inputs.push_back(prior->prior(position, move));
            } catch (...) {
                ++telemetry_.provider_failures;
                inputs.emplace_back();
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
