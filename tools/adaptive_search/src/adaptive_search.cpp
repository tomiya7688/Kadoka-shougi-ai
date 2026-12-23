#include "kadoka/adaptive_search/adaptive_search.hpp"

#include <array>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace {

/*
{
  "責務": "実数の値が有限かを検査する",
  "処理": ["1: 値が有限でなければ例外を送出する"],
  "引数": {"value": "検査する値", "name": "エラーへ含める項目名"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "値が有限でなければstd::invalid_argument"
}
*/
void require_finite(const double value, const char* name) {
    if (!std::isfinite(value))
        throw std::invalid_argument(std::string(name) + " must be finite");
}

/*
{
  "責務": "値が有限で0以上1以下かを検査する",
  "処理": ["1: 有限性と範囲を検査する"],
  "引数": {"value": "検査する値", "name": "エラーへ含める項目名"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "範囲外ならstd::invalid_argument"
}
*/
void require_unit_interval(const double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " must be within [0, 1]");
}

}

namespace kadoka::adaptive_search {

/*
{
  "責務": "停止モードを安定した英字へ変換する",
  "処理": ["1: モードに対応する名前を返す", "2: 未知の値はunknownを返す"],
  "引数": {"mode": "変換する停止モード"},
  "戻り値": "time・con・inf・unknownのいずれか",
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::string_view to_string(const SearchStopMode mode) noexcept {
    switch (mode) {
    case SearchStopMode::Time:
        return "time";
    case SearchStopMode::Convergence:
        return "con";
    case SearchStopMode::Full:
        return "inf";
    }
    return "unknown";
}

/*
{
  "責務": "停止理由を安定した英字へ変換する",
  "処理": ["1: 理由に対応する名前を返す", "2: 未知の値はunknownを返す"],
  "引数": {"reason": "変換する停止理由"},
  "戻り値": "英字の名前",
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::string_view to_string(const StopReason reason) noexcept {
    switch (reason) {
    case StopReason::None:
        return "none";
    case StopReason::TimeLimit:
        return "time_limit";
    case StopReason::EarlyConvergence:
        return "early_convergence";
    case StopReason::Converged:
        return "converged";
    case StopReason::NodeLimit:
        return "node_limit";
    case StopReason::DepthLimit:
        return "depth_limit";
    case StopReason::Exhausted:
        return "exhausted";
    }
    return "unknown";
}

/*
{
  "責務": "収束判定の設定の値が範囲内かを検査する",
  "処理": [
    "1: 確信度の下限が有限で0以上1以下かを検査する",
    "2: 評価値変動の上限が0以上かを検査する",
    "3: 連続反復数が1以上かを検査する"
  ],
  "引数": {"config": "検査する設定"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "範囲外ならstd::invalid_argument"
}
*/
void validate_convergence_config(const ConvergenceConfig& config) {
    require_unit_interval(config.min_confidence, "min_confidence");
    if (config.max_score_delta_cp < 0)
        throw std::invalid_argument("max_score_delta_cp must be nonnegative");
    if (config.stable_iterations == 0)
        throw std::invalid_argument("stable_iterations must be positive");
}

/*
{
  "責務": "停止方針がモードごとの組み合わせ規則を満たすかを検査する",
  "処理": [
    "1: 収束設定と上限の値を検査する",
    "2: timeは正の時間上限と、上限未満の余裕を必要とする",
    "3: conは時間上限を持たない",
    "4: infは時間・深さ・ノード数の上限を持たない"
  ],
  "引数": {"policy": "検査する停止方針"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "規則に反すればstd::invalid_argument"
}
*/
void validate_policy(const AdaptiveSearchPolicy& policy) {
    validate_convergence_config(policy.convergence);
    if (policy.depth_limit && *policy.depth_limit == 0)
        throw std::invalid_argument("depth_limit must be positive");
    if (policy.node_limit && *policy.node_limit == 0)
        throw std::invalid_argument("node_limit must be positive");

    switch (policy.mode) {
    case SearchStopMode::Time:
        if (!policy.time_limit_ms || *policy.time_limit_ms <= 0)
            throw std::invalid_argument("time mode requires a positive time_limit_ms");
        if (policy.time_margin_ms < 0 || policy.time_margin_ms >= *policy.time_limit_ms)
            throw std::invalid_argument("time_margin_ms must be nonnegative and less than time_limit_ms");
        return;
    case SearchStopMode::Convergence:
        if (policy.time_limit_ms)
            throw std::invalid_argument("convergence mode must not have time_limit_ms");
        return;
    case SearchStopMode::Full:
        if (policy.time_limit_ms || policy.depth_limit || policy.node_limit)
            throw std::invalid_argument("full mode must not have time, depth or node limits");
        return;
    }
    throw std::invalid_argument("unknown search stop mode");
}

/*
{
  "責務": "統合方式と設定を受け取り、不一致度の尺度を検査する",
  "処理": ["1: 不一致度の尺度が有限かつ正かを検査する", "2: 参照と設定を保持する"],
  "引数": {"fusion": "統合方式", "config": "統合設定"},
  "副作用": "なし",
  "エラー": "尺度が有限でない、または0以下ならstd::invalid_argument"
}
*/
HybridEvaluator::HybridEvaluator(const score_fusion::ScoreFusion& fusion, HybridConfig config)
    : fusion_(fusion), config_(config) {
    if (!std::isfinite(config_.disagreement_scale_cp) || config_.disagreement_scale_cp <= 0.0)
        throw std::invalid_argument("disagreement_scale_cp must be finite and positive");
}

/*
{
  "責務": "手書き評価と学習評価を統合し、不一致度を求める",
  "処理": [
    "1: 入力を検査する",
    "2: 学習評価が欠損・信頼度0・重み0なら手書き評価を返す",
    "3: それ以外は既存ScoreFusionで統合する",
    "4: 統合できなければ手書き評価へ戻す",
    "5: 学習評価があれば不一致度を求める"
  ],
  "引数": {
    "handcrafted_cp": "手書き評価（cp、有限値）",
    "learned_cp": "学習評価（cp、有限値。欠損は空）",
    "learned_confidence": "学習評価の信頼度（0以上1以下）"
  },
  "戻り値": "統合結果と不一致度",
  "副作用": "なし",
  "エラー": "値が有限でない、または信頼度が範囲外ならstd::invalid_argument"
}
*/
HybridScore HybridEvaluator::evaluate(const double handcrafted_cp, const std::optional<double> learned_cp,
                                      const double learned_confidence) const {
    require_finite(handcrafted_cp, "handcrafted_cp");
    if (learned_cp)
        require_finite(*learned_cp, "learned_cp");
    require_unit_interval(learned_confidence, "learned_confidence");

    HybridScore result;
    result.handcrafted_cp = handcrafted_cp;
    result.learned_cp = learned_cp;
    result.fused_cp = handcrafted_cp;

    /* 学習評価が欠損、信頼度0、重み0のいずれかなら、静的評価だけで決める */
    const bool learned_effective = learned_cp.has_value() && learned_confidence > 0.0 && config_.learned_weight > 0.0;
    if (learned_effective) {
        /* 尺度は1cpとし、統合結果もcp単位のままにする */
        const std::array<score_fusion::FusionInput, 2> inputs{
            score_fusion::FusionInput{handcrafted_cp, 1.0, config_.handcrafted_weight, 1.0},
            score_fusion::FusionInput{learned_cp, 1.0, config_.learned_weight, learned_confidence},
        };
        const auto fused = fusion_.fuse(inputs);
        if (fused) {
            result.fused_cp = *fused;
            result.learned_used = true;
        }
    }

    if (learned_cp) {
        /* 差を尺度で飽和させ、0以上1未満の不一致度にする */
        const double gap = std::abs(handcrafted_cp - *learned_cp);
        result.disagreement = gap / (gap + config_.disagreement_scale_cp);
    }
    return result;
}

/*
{
  "責務": "収束判定の設定を検査して初期化する",
  "処理": ["1: 設定を検査する", "2: 設定を保持する"],
  "引数": {"config": "収束判定の設定"},
  "副作用": "なし",
  "エラー": "設定が範囲外ならstd::invalid_argument"
}
*/
ConvergenceDetector::ConvergenceDetector(ConvergenceConfig config) : config_(config) {
    validate_convergence_config(config_);
}

/*
{
  "責務": "完了した反復を観測し、収束が成立したかを返す",
  "処理": [
    "1: 観測値を検査する",
    "2: 直前の反復が無ければ安定数を0にする",
    "3: 最善手が同じ・変動が上限以下・確信度が下限以上なら安定数を増やす",
    "4: いずれかを満たさなければ安定数を0にする",
    "5: 今回の値を直前の値として保存し、安定数が必要数に達したかを返す"
  ],
  "引数": {
    "observation": "完了した反復の観測",
    "confidence": "その反復の確信度（0以上1以下）"
  },
  "戻り値": "安定数が必要数に達していればtrue",
  "副作用": "安定数と直前の反復の値を更新する",
  "エラー": "最善手が空、評価値が有限でない、確信度が範囲外ならstd::invalid_argument"
}
*/
bool ConvergenceDetector::observe(const IterationObservation& observation, const double confidence) {
    if (observation.best_move.empty())
        throw std::invalid_argument("best_move must not be empty");
    require_finite(observation.score_cp, "score_cp");
    require_unit_interval(confidence, "confidence");

    if (last_best_move_ && last_score_cp_) {
        const double delta = std::abs(observation.score_cp - *last_score_cp_);
        const bool same_move = observation.best_move == *last_best_move_;
        const bool small_delta = delta <= static_cast<double>(config_.max_score_delta_cp);
        const bool confident = confidence >= config_.min_confidence;
        if (same_move && small_delta && confident)
            ++stable_count_;
        else
            stable_count_ = 0;
    } else {
        /* 比べる相手が無い最初の反復は安定とは数えない */
        stable_count_ = 0;
    }

    last_best_move_ = observation.best_move;
    last_score_cp_ = observation.score_cp;
    return stable_count_ >= config_.stable_iterations;
}

/*
{
  "責務": "現在の安定反復数を返す",
  "処理": ["1: 保持している安定数を返す"],
  "引数": {},
  "戻り値": "安定条件を連続で満たした反復数",
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::uint32_t ConvergenceDetector::stable_count() const noexcept {
    return stable_count_;
}

/*
{
  "責務": "停止方針を検査して受け取り、収束判定を初期化する",
  "処理": ["1: 停止方針を検査する", "2: 収束判定を設定から初期化する"],
  "引数": {"policy": "停止方針"},
  "副作用": "なし",
  "エラー": "停止方針が規則に反すればstd::invalid_argument"
}
*/
AdaptiveStopController::AdaptiveStopController(AdaptiveSearchPolicy policy)
    : policy_(std::move(policy)), detector_(policy_.convergence) {
    validate_policy(policy_);
}

/*
{
  "責務": "完了した1反復を受けて、続行か停止かを決める",
  "処理": [
    "1: 収束判定を更新する",
    "2: 読み切りなら停止する",
    "3: infは続行する",
    "4: timeは時間上限、次に収束を判定する",
    "5: conは収束を判定する",
    "6: time・conは深さとノード数の上限を判定する"
  ],
  "引数": {
    "observation": "完了した反復の観測",
    "confidence": "その反復の確信度（0以上1以下）",
    "search_exhausted": "探索対象を読み切ったならtrue"
  },
  "戻り値": "停止するかと停止理由",
  "副作用": "収束判定の状態を更新する",
  "エラー": "観測値が無効ならstd::invalid_argument"
}
*/
StopDecision AdaptiveStopController::decide(const IterationObservation& observation, const double confidence,
                                            const bool search_exhausted) {
    const bool converged = detector_.observe(observation, confidence);

    if (search_exhausted)
        return {true, StopReason::Exhausted};

    switch (policy_.mode) {
    case SearchStopMode::Full:
        /* infは収束・確信度・時間で止めない。上限も持てない */
        return {false, StopReason::None};
    case SearchStopMode::Time:
        if (should_request_stop(observation.elapsed_ms))
            return {true, StopReason::TimeLimit};
        if (converged)
            return {true, StopReason::EarlyConvergence};
        break;
    case SearchStopMode::Convergence:
        if (converged)
            return {true, StopReason::Converged};
        break;
    }

    /* 時間・収束モードの上限は、反復が完了した後にだけ判定する */
    if (policy_.depth_limit && observation.depth >= *policy_.depth_limit)
        return {true, StopReason::DepthLimit};
    if (policy_.node_limit && observation.nodes >= *policy_.node_limit)
        return {true, StopReason::NodeLimit};
    return {false, StopReason::None};
}

/*
{
  "責務": "時間モードで探索の停止要求を出すべきかを返す",
  "処理": [
    "1: 時間モード以外はfalseを返す",
    "2: 経過時間と余裕の和が時間上限以上ならtrueを返す"
  ],
  "引数": {"elapsed_ms": "探索開始からの経過時間（ミリ秒）"},
  "戻り値": "停止要求を出すならtrue",
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool AdaptiveStopController::should_request_stop(const std::uint64_t elapsed_ms) const noexcept {
    if (policy_.mode != SearchStopMode::Time || !policy_.time_limit_ms)
        return false;
    return static_cast<std::int64_t>(elapsed_ms) + policy_.time_margin_ms >= *policy_.time_limit_ms;
}

/*
{
  "責務": "現在の安定反復数を返す",
  "処理": ["1: 収束判定の安定数を返す"],
  "引数": {},
  "戻り値": "安定反復数",
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::uint32_t AdaptiveStopController::stable_count() const noexcept {
    return detector_.stable_count();
}

/*
{
  "責務": "反復の観測と統合結果から確信度の根拠を組み立てる",
  "処理": [
    "1: 深さ・ノード数・時間・候補差・entropyを写す",
    "2: 不一致度は統合結果から写す",
    "3: 出典ratingと結果整合度は空のままにする"
  ],
  "引数": {"observation": "完了した反復の観測", "hybrid": "統合結果"},
  "戻り値": "確信度の根拠",
  "副作用": "なし",
  "エラー": "なし"
}
*/
confidence::ConfidenceInputs make_confidence_inputs(const IterationObservation& observation,
                                                    const HybridScore& hybrid) {
    confidence::ConfidenceInputs inputs;
    inputs.search_depth = observation.depth;
    inputs.search_nodes = observation.nodes;
    inputs.search_time_ms = observation.elapsed_ms;
    inputs.candidate_gap_cp = observation.candidate_gap_cp;
    inputs.policy_entropy = observation.policy_entropy;
    inputs.engine_disagreement = hybrid.disagreement;
    return inputs;
}

/*
{
  "責務": "反復の根拠を既存のConfidenceScorerへ渡し、確信度を求める",
  "処理": [
    "1: make_confidence_inputsで根拠を組み立てる",
    "2: 渡されたscorerで確信度を計算する"
  ],
  "引数": {
    "scorer": "確信度の計算方式（既存ConfidenceScorerの境界）",
    "observation": "完了した反復の観測",
    "hybrid": "統合結果"
  },
  "戻り値": "確信度の計算結果",
  "副作用": "なし",
  "エラー": "根拠が無効ならscorerからstd::invalid_argument"
}
*/
confidence::ConfidenceResult score_iteration(const confidence::ConfidenceScorer& scorer,
                                             const IterationObservation& observation, const HybridScore& hybrid) {
    return scorer.score(make_confidence_inputs(observation, hybrid));
}

/*
{
  "責務": "停止判定と計測値から診断情報を1件にまとめる",
  "処理": [
    "1: 停止モードと理由を写す",
    "2: 反復の計測値を写す",
    "3: 統合結果と確信度を写す"
  ],
  "引数": {
    "mode": "停止モード",
    "reason": "停止理由",
    "observation": "完了した反復の観測",
    "hybrid": "統合結果",
    "confidence": "確信度の計算結果",
    "stable_count": "安定反復数"
  },
  "戻り値": "診断情報",
  "副作用": "なし",
  "エラー": "なし"
}
*/
AdaptiveSearchDiagnostics make_diagnostics(const SearchStopMode mode, const StopReason reason,
                                           const IterationObservation& observation, const HybridScore& hybrid,
                                           const confidence::ConfidenceResult& confidence,
                                           const std::uint32_t stable_count) {
    AdaptiveSearchDiagnostics diagnostics;
    diagnostics.stop_mode = mode;
    diagnostics.stop_reason = reason;
    diagnostics.completed_depth = observation.depth;
    diagnostics.nodes = observation.nodes;
    diagnostics.elapsed_ms = observation.elapsed_ms;
    diagnostics.final_confidence = confidence.confidence;
    diagnostics.convergence_stable_count = stable_count;
    diagnostics.handcrafted_cp = hybrid.handcrafted_cp;
    diagnostics.learned_cp = hybrid.learned_cp;
    diagnostics.fused_cp = hybrid.fused_cp;
    diagnostics.disagreement = hybrid.disagreement;
    return diagnostics;
}

} /* namespace kadoka::adaptive_search */
