#include "kadoka/merry_slime/merry_slime_engine.hpp"

#include "kadoka/move_selector/move_selector.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>

namespace kadoka::merry_slime {

/*
{
  "責務": { "validate_decision_confidence_config": "確信度の設定が範囲内かを検査する" },
  "引数": { "config": "検査する設定" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "min_depthが1未満、saturation_gapが正の有限値でない、stop_thresholdが[0,1]外の場合" }
}
*/
void validate_decision_confidence_config(const DecisionConfidenceConfig& config) {
    // 最低深さは1以上、飽和差は正の有限値、停止下限は[0,1]に限る。
    if (config.min_depth < 1)
        throw std::invalid_argument("confidence min_depth must be at least 1");
    if (!std::isfinite(config.saturation_gap) || config.saturation_gap <= 0.0)
        throw std::invalid_argument("confidence saturation_gap must be finite and positive");
    if (!std::isfinite(config.stop_threshold) || config.stop_threshold < 0.0 || config.stop_threshold > 1.0)
        throw std::invalid_argument("confidence stop_threshold must be within [0, 1]");
}

/*
{
  "責務": { "estimate_decision_confidence": "1位・2位の統合スコアと完了深さから確信度と停止可否を求める" },
  "処理": [
    "設定を検査する",
    "2位が無ければ確信度0・停止不可とする",
    "(1位-2位)/saturation_gap を0以上1以下に収める",
    "完了深さが最低深さ以上かつ確信度が停止下限以上なら停止可とする"
  ],
  "引数": {
    "best": "1位の統合スコア",
    "second": "2位の統合スコア（無ければempty）",
    "completed_depth": "1位と2位の両方が完了した探索深さ",
    "config": "算出設定"
  },
  "戻り値": { "confidence": "確信度と停止可否" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "設定が範囲外の場合" }
}
*/
DecisionConfidence estimate_decision_confidence(const double best, const std::optional<double> second,
                                                const int completed_depth, const DecisionConfidenceConfig& config) {
    validate_decision_confidence_config(config);
    DecisionConfidence result;
    // 2位が無い（合法手が1つ）場合は比較できないため、保守的に確信度0・停止不可とする。
    if (!second.has_value())
        return result;
    const double gap = best - *second;
    result.value = std::clamp(gap / config.saturation_gap, 0.0, 1.0);
    result.stop_allowed = completed_depth >= config.min_depth && result.value >= config.stop_threshold;
    return result;
}

namespace {

/*
{
  "責務": { "same_move": "2つの指し手が同じかを判定する" },
  "引数": { "a": "比較する手", "b": "比較する手" },
  "戻り値": { "same": "移動元・移動先・打つ駒・成りが全て同じならtrue" },
  "副作用": { "なし": "" }
}
*/
bool same_move(const shogi::Move& a, const shogi::Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

/*
{
  "責務": { "fnv1a": "文字列のFNV-1a 64bit hashを求める" },
  "引数": { "text": "対象文字列" },
  "戻り値": { "hash": "64bit hash（処理系によらず同じ値）" },
  "副作用": { "なし": "" }
}
*/
std::uint64_t fnv1a(const std::string& text) {
    std::uint64_t hash = 1469598103934665603ULL;
    for (const unsigned char c : text) {
        hash ^= c;
        hash *= 1099511628211ULL;
    }
    return hash;
}

/*
{
  "責務": { "to_score_cp": "統合値（cp/100相当）を整数cpへ丸めて範囲内に収める" },
  "引数": { "fused": "統合値" },
  "戻り値": { "cp": "int32範囲に丸めた整数" },
  "副作用": { "なし": "" }
}
*/
std::int32_t to_score_cp(const double fused) {
    const double scaled = std::clamp(fused * 100.0, -2.0e9, 2.0e9);
    return static_cast<std::int32_t>(std::llround(scaled));
}

} // namespace

/*
{
  "責務": { "AlphaBetaScorer": "評価関数・scale・重みを指定して作る" },
  "処理": ["scaleが正の有限値か検査する", "weightが0以上の有限値か検査する", "各値を保持する"],
  "引数": {
    "evaluator": "評価関数（寿命は呼び出し側が保証する）",
    "scale": "正の有限値",
    "weight": "0以上の有限値"
  },
  "戻り値": { "scorer": "作った部品" },
  "エラー": { "std::invalid_argument": "scale・weightが範囲外の場合" }
}
*/
AlphaBetaScorer::AlphaBetaScorer(const alpha_beta::Evaluator& evaluator, const double scale, const double weight)
    : evaluator_(evaluator), scale_(scale), weight_(weight) {
    if (!std::isfinite(scale) || scale <= 0.0)
        throw std::invalid_argument("scale must be finite and positive");
    if (!std::isfinite(weight) || weight < 0.0)
        throw std::invalid_argument("weight must be finite and non-negative");
}

/*
{
  "責務": { "name": "部品名を返す" },
  "処理": ["部品名 alpha_beta_scorer を返す"],
  "引数": {},
  "戻り値": { "name": "\"alpha_beta_scorer\"" },
  "副作用": { "なし": "" }
}
*/
std::string AlphaBetaScorer::name() const {
    return "alpha_beta_scorer";
}

/*
{
  "責務": { "score": "着手後の局面を探索し、根視点の値を統合入力にする" },
  "処理": [
    "相手に合法手が無ければ詰みとする",
    "子局面を指定深さ・ノード上限で探索する",
    "深さに届かなければ value を空にする"
  ],
  "引数": {
    "position": "根の局面",
    "move": "候補手",
    "depth": "子局面の探索深さの上限",
    "node_limit": "ノード上限"
  },
  "戻り値": { "input": "根視点の値とscale・weightを持つ入力" },
  "副作用": { "なし": "" }
}
*/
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

/*
{
  "責務": { "MerrySlimeEngine": "設定と部品を受けて作る" },
  "処理": ["設定と部品を検査する", "設定hashを記録へ入れる"],
  "引数": {
    "config": "設定",
    "scorers": "評価部品（1つ以上）",
    "priors": "prior部品（空でもよい）"
  },
  "戻り値": { "engine": "作ったEngine" },
  "エラー": { "std::invalid_argument": "設定が範囲外・scorersが空・部品がnullの場合" }
}
*/
MerrySlimeEngine::MerrySlimeEngine(MerrySlimeConfig config, std::vector<std::shared_ptr<const RootScorer>> scorers,
                                   std::vector<std::shared_ptr<const PriorProvider>> priors)
    : config_(std::move(config)), scorers_(std::move(scorers)), priors_(std::move(priors)) {
    if (config_.depth < 1 || config_.node_limit_per_candidate < 1)
        throw std::invalid_argument("depth and node limit must be at least 1");
    if (!std::isfinite(config_.randomizer) || config_.randomizer < 0.0 || config_.randomizer > 1.0)
        throw std::invalid_argument("randomizer must be within [0, 1]");
    if (!std::isfinite(config_.near_best_threshold) || config_.near_best_threshold < 0.0)
        throw std::invalid_argument("near_best_threshold must be finite and non-negative");
    validate_decision_confidence_config(config_.confidence);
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

/*
{
  "責務": { "name": "Engine名を返す" },
  "処理": ["Engine名 merry_slime を返す"],
  "引数": {},
  "戻り値": { "name": "\"merry_slime\"" },
  "副作用": { "なし": "" }
}
*/
std::string MerrySlimeEngine::name() const {
    return "merry_slime";
}

/*
{
  "責務": { "config_hash": "設定と部品名・版から決まる16進hashを返す" },
  "処理": [
    "深さ・ノード上限・randomizer・閾値・seed・決定論レベルを連結する",
    "部品版と確信度設定と部品名を連結する",
    "連結文字列のFNV-1a hashを16進で返す"
  ],
  "戻り値": { "hash": "同じ設定・部品なら同じ文字列" },
  "副作用": { "なし": "" }
}
*/
std::string MerrySlimeEngine::config_hash() const {
    char number[256];
    std::string text =
        "depth=" + std::to_string(config_.depth) + ";nodes=" + std::to_string(config_.node_limit_per_candidate);
    std::snprintf(number, sizeof(number), ";rand=%.17g;thr=%.17g", config_.randomizer, config_.near_best_threshold);
    text += number;
    text += ";seed=" + std::to_string(config_.seed);
    text += config_.determinism == DeterminismLevel::Strict ? ";det=strict" : ";det=logical";
    text += ";calib=" + config_.calibration_version + ";fusion=" + fusion_.name();
    // 部品ごとの版は独立に含め、どれか1つを変えても設定hashが変わるようにする。
    text += ";policy=" + config_.policy_version + ";value=" + config_.value_version;
    text += ";opening=" + config_.opening_version + ";search=" + config_.search_version;
    std::snprintf(number, sizeof(number), ";confgap=%.17g;confthr=%.17g", config_.confidence.saturation_gap,
                  config_.confidence.stop_threshold);
    text += number;
    text += ";conf=" + config_.confidence.version + ";confmin=" + std::to_string(config_.confidence.min_depth);
    for (const auto& s : scorers_)
        text += ";scorer=" + s->name();
    for (const auto& p : priors_)
        text += ";prior=" + p->name();
    std::snprintf(number, sizeof(number), "%016llx", static_cast<unsigned long long>(fnv1a(text)));
    return number;
}

/*
{
  "責務": { "telemetry": "直近のsearchの記録を返す" },
  "戻り値": { "telemetry": "記録の写し" },
  "副作用": { "なし": "" }
}
*/
MerrySlimeTelemetry MerrySlimeEngine::telemetry() const {
    return telemetry_;
}

/*
{
  "責務": { "request_cancel": "外部から探索の中断を要求する（infでも必ず受け付ける経路）" },
  "副作用": { "cancel_": "中断旗を立てる" }
}
*/
void MerrySlimeEngine::request_cancel() noexcept {
    cancel_.store(true);
}

/*
{
  "責務": { "clear_cancel": "中断旗を下ろす" },
  "副作用": { "cancel_": "中断旗を下ろす" }
}
*/
void MerrySlimeEngine::clear_cancel() noexcept {
    cancel_.store(false);
}

/*
{
  "責務": { "search": "SearchLimitsを受けて根候補から1手を選ぶ" },
  "処理": [
    "合法手が無ければ Resign を返す",
    "depth_limit・node_limit を設定の予算に上書きする（小さい方）",
    "候補ごとに中断旗と時間上限を確かめる（Strict では時間上限を無視する）",
    "各候補を統合し、1つも評価できなければ合法手の決定的先頭を返す",
    "確信度を求め、randomizer>0 なら同等集合内で確率選択する"
  ],
  "引数": {
    "position": "探索対象",
    "limits": "時間・ノード・深さの上限"
  },
  "戻り値": { "result": "選んだ手と統合スコア（cp相当×100の整数）" },
  "副作用": {
    "telemetry_": "直近の記録を更新する",
    "乱数": "randomizer>0 のときだけ使い、呼び出しごとに seed から作り直す"
  }
}
*/
shogi::SearchResult MerrySlimeEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    telemetry_ = MerrySlimeTelemetry{};
    telemetry_.config_hash = config_hash();
    telemetry_.confidence_version = config_.confidence.version;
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
    // 1位と2位の差から確信度を求める。評価値が得られた候補は全て深さ depth に届いている。
    std::vector<double> ranked;
    for (const auto& c : scored)
        ranked.push_back(c.score);
    std::sort(ranked.begin(), ranked.end(), [](const double a, const double b) { return a > b; });
    std::optional<double> second;
    if (ranked.size() >= 2)
        second = ranked[1];
    const DecisionConfidence confidence = estimate_decision_confidence(best_score, second, depth, config_.confidence);
    telemetry_.decision_confidence = confidence.value;
    telemetry_.confidence_stop_allowed = confidence.stop_allowed;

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
