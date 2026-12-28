#include "kadoka/katai/full_engine.hpp"

#include <charconv>
#include <cmath>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace kadoka::katai {

namespace {

/* 実行プロファイルの唯一の受け付け値（v1 は randomizer を持たない） */
constexpr std::string_view kDeterministicProfile = "deterministic";

/* Full Engine の orchestrator 構成要素の識別子 */
constexpr std::string_view kOrchestratorId = "katai_full_engine";

/* 構成要素の版（docs の v1 に対応） */
constexpr std::string_view kComponentVersion = "1.0.0";

/*
{
  "責務": { "format_double": "数値を shortest round-trip の文字列へ変換する" },
  "引数": { "value": "変換する有限の数値" },
  "戻り値": { "text": "変換後の文字列" },
  "副作用": {},
  "エラー": {},
  "処理": ["std::to_chars で最短の往復可能な表記を作る"]
}
*/
std::string format_double(double value) {
    /* 最大の桁数を十分に取る（shortest 表記は 64 文字以内に収まる） */
    char buffer[64];
    const auto [end, error] = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (error != std::errc{})
        throw std::invalid_argument("failed to format a number");
    return std::string(buffer, end);
}

/*
{
  "責務": { "join_errors": "検査エラーの一覧を1つの文字列へ連結する" },
  "引数": { "errors": "連結するエラーの一覧" },
  "戻り値": { "text": "'; ' で区切った文字列" },
  "副作用": {},
  "エラー": {},
  "処理": ["先頭から順に '; ' で連結する"]
}
*/
std::string join_errors(const std::vector<std::string>& errors) {
    std::string text;
    for (const auto& error : errors) {
        if (!text.empty())
            text += "; ";
        text += error;
    }
    return text;
}

} // namespace

/*
{
  "責務": { "selection_reason_name": "着手理由をログ・manifest用の固定文字列へ変換する" },
  "引数": { "reason": "変換する着手理由" },
  "戻り値": { "name": "snake_case の固定名" },
  "副作用": {},
  "エラー": {},
  "処理": ["enum 値ごとに固定名を返す"]
}
*/
std::string_view selection_reason_name(SelectionReason reason) noexcept {
    switch (reason) {
    case SelectionReason::safe_candidate:
        return "safe_candidate";
    case SelectionReason::least_bad_fallback:
        return "least_bad_fallback";
    case SelectionReason::low_confidence_fallback:
        return "low_confidence_fallback";
    case SelectionReason::no_legal_move:
        return "no_legal_move";
    }
    return "unknown";
}

/*
{
  "責務": { "validate_full_engine_config": "Full Engine 設定の制約を検査する" },
  "引数": { "config": "検査する設定" },
  "戻り値": { "errors": "問題の一覧。問題がなければ空" },
  "副作用": {},
  "エラー": {},
  "処理": [
    "profile が deterministic か確かめる",
    "evaluator_name が空でないか確かめる",
    "unsafe_threshold と min_confidence が [0, 1] の有限値か確かめる"
  ]
}
*/
std::vector<std::string> validate_full_engine_config(const FullEngineConfig& config) {
    std::vector<std::string> errors;
    if (config.profile != kDeterministicProfile)
        errors.emplace_back("profile must be deterministic (randomizer is not implemented)");
    if (config.evaluator_name.empty())
        errors.emplace_back("evaluator_name must not be empty");
    /* 有限かつ [0, 1] の範囲外は NaN も含めて拒否する */
    const auto in_unit_range = [](double value) { return std::isfinite(value) && value >= 0.0 && value <= 1.0; };
    if (!in_unit_range(config.safety.unsafe_threshold))
        errors.emplace_back("unsafe_threshold must be a finite value in [0, 1]");
    if (!in_unit_range(config.safety.min_confidence))
        errors.emplace_back("min_confidence must be a finite value in [0, 1]");
    if (config.risk_strategy != "worst_case" && config.risk_strategy != "cvar")
        errors.emplace_back("risk_strategy must be worst_case or cvar");
    if (!std::isfinite(config.cvar_alpha) || config.cvar_alpha <= 0.0 || config.cvar_alpha > 1.0)
        errors.emplace_back("cvar_alpha must be within (0, 1]");
    if (!std::isfinite(config.badness_weight) || config.badness_weight <= 0.0)
        errors.emplace_back("badness_weight must be positive");
    if (!std::isfinite(config.risk_weight) || config.risk_weight < 0.0)
        errors.emplace_back("risk_weight must be non-negative");
    if (!std::isfinite(config.full_loss_value) || config.full_loss_value <= 0.0)
        errors.emplace_back("full_loss_value must be positive");
    return errors;
}

/*
{
  "責務": { "to_config_map": "設定を manifest の config 用の文字列 map へ変換する（hash の入力になる）" },
  "引数": { "config": "変換する設定（検査済みであること）" },
  "戻り値": { "config_map": "キーと値の文字列 map" },
  "副作用": {},
  "エラー": {},
  "処理": ["profile・evaluator・閾値・risk と fusion の設定のキーを作る", "数値は format_double で固定表記にする"]
}
*/
std::map<std::string, std::string> to_config_map(const FullEngineConfig& config) {
    std::map<std::string, std::string> config_map;
    config_map["profile"] = config.profile;
    config_map["evaluator"] = config.evaluator_name;
    config_map["unsafe_threshold"] = format_double(config.safety.unsafe_threshold);
    config_map["min_confidence"] = format_double(config.safety.min_confidence);
    config_map["risk_strategy"] = config.risk_strategy;
    config_map["cvar_alpha"] = format_double(config.cvar_alpha);
    config_map["badness_weight"] = format_double(config.badness_weight);
    config_map["risk_weight"] = format_double(config.risk_weight);
    config_map["full_loss_value"] = format_double(config.full_loss_value);
    config_map["fusion"] = "katai_fusion_v1";
    return config_map;
}

/*
{
  "責務": { "select_katai_move": "合法手を悪手評価器で評価し、危険手を除外して安全な手（全危険時は least-bad）を選ぶ統合点" },
  "処理": [
    "設定を検査し、評価器名が一致するか確かめる",
    "合法手が無ければ no_legal_move を返す",
    "評価器で合法手ごとの評価を得て、契約を検査する",
    "安全手選択で手を選ぶ",
    "有効な評価が無ければ信頼度の下限を外して least-bad を選ぶ",
    "選んだ手の評価から理由を決める"
  ],
  "引数": {
    "position": "評価の基準となる局面（変更しない）",
    "legal_moves": "合法手の列（順序は同点時の優先順になる）",
    "evaluator": "BadMoveEvaluator の実装",
    "config": "Full Engine の設定"
  },
  "戻り値": { "decision": "選択結果" },
  "副作用": {},
  "エラー": { "std::invalid_argument": "設定が不正、評価器名が不一致、または評価の契約違反" },
  "補足": ["応手探索と Score Fusion は、評価器に FullEngineEvaluator を渡すと適用される"]
}
*/
KataiDecision select_katai_move(const shogi::Position& position, std::span<const Move> legal_moves,
                                const bad_move::BadMoveEvaluator& evaluator, const FullEngineConfig& config) {
    const auto errors = validate_full_engine_config(config);
    if (!errors.empty())
        throw std::invalid_argument(join_errors(errors));
    if (evaluator.name() != config.evaluator_name)
        throw std::invalid_argument("evaluator name does not match the config");

    KataiDecision decision{};
    decision.evaluator_name = config.evaluator_name;

    /* 合法手が無い局面では着手を作らない（投了の判断は呼び出し側に任せる） */
    if (legal_moves.empty()) {
        decision.reason = SelectionReason::no_legal_move;
        return decision;
    }

    const bad_move::BadMoveEvaluation evaluation = evaluator.evaluate(position, legal_moves);
    bad_move::validate_evaluation(legal_moves, evaluation);

    SelectionReason reason = SelectionReason::safe_candidate;
    auto chosen = bad_move::select_safe_move(evaluation, config.safety);
    if (!chosen) {
        /* 信頼度の下限を満たす評価が無い時は、下限を外して least-bad を選ぶ（投了しない） */
        bad_move::SafetySelectionConfig relaxed = config.safety;
        relaxed.min_confidence = 0.0;
        chosen = bad_move::select_safe_move(evaluation, relaxed);
        reason = SelectionReason::low_confidence_fallback;
    }
    if (!chosen)
        throw std::logic_error("a legal move must have a valid evaluation after validation");

    /* 選んだ手の評価（同じ着手は1件だけ）を探す */
    for (const auto& score : evaluation.moves) {
        if (!bad_move::same_move(score.move, *chosen))
            continue;
        decision.move = *chosen;
        decision.badness = score.badness;
        decision.confidence = score.confidence;
        /* 閾値以上の悪さしか無ければ、安全候補ではなく least-bad として区別する */
        if (reason == SelectionReason::safe_candidate && score.badness >= config.safety.unsafe_threshold)
            reason = SelectionReason::least_bad_fallback;
        break;
    }
    decision.reason = reason;
    return decision;
}

/*
{
  "責務": { "build_full_engine_manifest": "Full Engine の構成を kadoka_best の Full 層 manifest として作る" },
  "引数": {
    "config": "Full Engine の設定",
    "package_version": "AI Package の版（空なら検査で拒否される）"
  },
  "戻り値": { "manifest": "orchestrator と evaluation の構成要素と、設定 hash を持つ Full 層 manifest" },
  "副作用": {},
  "エラー": { "std::invalid_argument": "設定が不正、または manifest の検査に失敗した場合（理由を文字列に含む）" },
  "処理": [
    "設定を検査する",
    "orchestrator と evaluation の構成要素を入れる",
    "設定 map を入れて config_hash を計算し、manifest を検査する"
  ]
}
*/
best::KadokaBestManifest build_full_engine_manifest(const FullEngineConfig& config, std::string package_version) {
    const auto config_errors = validate_full_engine_config(config);
    if (!config_errors.empty())
        throw std::invalid_argument(join_errors(config_errors));

    best::KadokaBestManifest manifest{};
    manifest.layer = best::LayerType::full;
    manifest.package_version = std::move(package_version);
    manifest.components.push_back(best::ComponentReference{
        best::ComponentRole::orchestrator, std::string(kOrchestratorId), std::string(kComponentVersion)});
    manifest.components.push_back(best::ComponentReference{best::ComponentRole::evaluation, config.evaluator_name,
                                                           std::string(kComponentVersion)});
    manifest.config = to_config_map(config);
    best::refresh_config_hash(manifest);

    const auto manifest_errors = best::validate_manifest(manifest);
    if (!manifest_errors.empty())
        throw std::invalid_argument(join_errors(manifest_errors));
    return manifest;
}

} // namespace kadoka::katai
