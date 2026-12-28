#include "kadoka/mine_fox/fox_league.hpp"

#include <map>
#include <stdexcept>
#include <vector>

namespace kadoka::shogi::mine_fox {

namespace {

/*
{
  "責務": { "kind_name": "探索戦略を設定 hash 用の名前にする" },
  "引数": { "kind": "探索戦略" },
  "戻り値": { "name": "固定名" }
}
*/
const char* kind_name(ExplorationKind kind) {
    switch (kind) {
    case ExplorationKind::Greedy:
        return "greedy";
    case ExplorationKind::EpsilonGreedy:
        return "epsilon_greedy";
    case ExplorationKind::Ucb:
        return "ucb";
    case ExplorationKind::UncertaintyBonus:
        return "uncertainty_bonus";
    case ExplorationKind::Softmax:
        return "softmax";
    case ExplorationKind::Mixed:
        return "mixed";
    }
    return "unknown";
}

} // namespace

namespace {

/*
{
  "責務": { "fox_config_map": "コンの設定を、個体と manifest で共通の設定 map にする" },
  "処理": [
    "探索戦略・出自の重み・確信度・score 換算・入力種別を文字列にして map に入れる",
    "個体の search_config_hash と manifest の config_hash の両方がこの map から計算される（#504）"
  ],
  "引数": { "config": "プレイ設定" },
  "戻り値": { "config": "設定 map" },
  "補足": ["入力は position_key_only に固定し、経路や手数を含めない（#504）"]
}
*/
std::map<std::string, std::string> fox_config_map(const FoxEngineConfig& config) {
    return {
        {"seed", std::to_string(config.seed)},
        {"exploration", kind_name(config.exploration.kind)},
        {"epsilon", std::to_string(config.exploration.epsilon)},
        {"ucb_c", std::to_string(config.exploration.ucb_c)},
        {"bonus_c", std::to_string(config.exploration.bonus_c)},
        {"temperature", std::to_string(config.exploration.temperature)},
        {"weight_self_play", std::to_string(config.weights.self_play)},
        {"weight_external", std::to_string(config.weights.external)},
        {"confidence_k", std::to_string(config.confidence_k)},
        {"score_scale_cp", std::to_string(config.score_scale_cp)},
        {"input", "position_key_only"},
    };
}

} // namespace

/*
{
  "責務": { "make_fox_participant": "設定とモデル版から競技個体を作る" },
  "引数": { "config": "プレイ設定", "model_version": "モデル版名" },
  "戻り値": { "participant": "個体" }
}
*/
best::Participant make_fox_participant(const FoxEngineConfig& config, const std::string& model_version) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::experimental;
    participant.family = std::string(kFoxRegistryId);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(kFoxRegistryId);
    participant.model_version = model_version;
    participant.search_config_hash = best::compute_config_hash(fox_config_map(config));
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "none"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_fox_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先", "config": "プレイ設定", "model_version": "モデル版名" },
  "戻り値": { "participant": "登録した個体" }
}
*/
best::Participant register_fox_participant(best::ParticipantRegistry& registry, const FoxEngineConfig& config,
                                           const std::string& model_version) {
    best::Participant participant = make_fox_participant(config, model_version);
    registry.register_participant(participant);
    return participant;
}

/*
{
  "責務": { "make_fox_manifest": "コンの AI Package を kadoka.best_manifest.v1 の raw 層 manifest として作る" },
  "処理": [
    "形式を kadoka.best_manifest.v1、層を raw、package_version を v1 にする",
    "model に lonely_fox_kon と model_version を入れる",
    "config に fox_config_map を入れ、config_hash を計算する（個体の search_config_hash と同じ値になる）",
    "validate_manifest で検査し、問題があれば拒否する"
  ],
  "引数": { "config": "プレイ設定", "model_version": "checkpoint のモデル版名（空なら拒否）" },
  "戻り値": { "manifest": "検証済み manifest" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "manifest の検査に失敗（model_version が空など）" },
  "補足": ["外部プロセスの実行入口は kadoka_mine_fox の play。#504"]
}
*/
best::KadokaBestManifest make_fox_manifest(const FoxEngineConfig& config, const std::string& model_version) {
    best::KadokaBestManifest manifest;
    manifest.format = "kadoka.best_manifest.v1";
    manifest.layer = best::LayerType::raw;
    manifest.package_version = "v1";
    manifest.model = best::ArtifactReference{std::string(kFoxRegistryId), model_version};
    manifest.config = fox_config_map(config);
    best::refresh_config_hash(manifest);
    const std::vector<std::string> errors = best::validate_manifest(manifest);
    if (!errors.empty()) {
        throw std::invalid_argument("fox manifest is invalid: " + errors.front());
    }
    return manifest;
}

/*
{
  "責務": { "register_fox_official": "Technique Preset と公式AIを登録する" },
  "引数": { "presets": "Preset カタログ", "officials": "公式AIカタログ" },
  "戻り値": "なし",
  "エラー": { "std::invalid_argument": "公式AI ID の重複" }
}
*/
void register_fox_official(preset_catalog::PresetCatalog& presets, preset_catalog::OfficialAiCatalog& officials) {
    const std::string technique(kFoxTechniqueId);
    if (presets.find(technique) == nullptr) {
        preset_catalog::PresetEntry entry;
        entry.manifest.id = technique;
        entry.manifest.version = "v1";
        entry.manifest.kind = ai_package::PresetKind::technique;
        entry.manifest.compatible_games = {"shogi"};
        entry.manifest.required_capabilities = {"legal_moves"};
        entry.manifest.learning = ai_package::LearningMode::trainable;
        entry.manifest.config = "{\"input\":\"position_key_only\"}";
        presets.register_preset(std::move(entry));
    }
    officials.register_official({std::string(kFoxOfficialId), "一人ぼっちのキツネ コン", "v1", {technique}, {}},
                                presets);
}

/*
{
  "責務": { "run_comparison": "コンと相手 Engine を先後交互に対局させて集計する" },
  "引数": { "fox": "コン", "opponent": "相手", "games": "対局数", "opening": "開始局面", "limits": "対局上限" },
  "戻り値": { "report": "集計" },
  "エラー": { "std::invalid_argument": "games が 0" }
}
*/
ComparisonReport run_comparison(Engine& fox, Engine& opponent, std::uint32_t games, const Position& opening,
                                const runtime::MatchLimits& limits) {
    if (games == 0) {
        throw std::invalid_argument("games must be positive");
    }
    ComparisonReport report;
    for (std::uint32_t game = 0; game < games; ++game) {
        const bool fox_black = game % 2 == 0;
        const runtime::MatchResult played = fox_black ? runtime::run_headless_match(fox, opponent, opening, limits)
                                                      : runtime::run_headless_match(opponent, fox, opening, limits);
        ++report.games;
        report.total_plies += played.accepted_moves.size();
        report.fox_illegal += fox_black ? played.black_illegal_outputs : played.white_illegal_outputs;
        report.opponent_illegal += fox_black ? played.white_illegal_outputs : played.black_illegal_outputs;
        const runtime::GameResult result = played.outcome.result;
        const bool black_won = result == runtime::GameResult::BlackWin;
        const bool white_won = result == runtime::GameResult::WhiteWin;
        if (black_won || white_won) {
            if (black_won == fox_black) {
                ++report.fox_wins;
            } else {
                ++report.opponent_wins;
            }
        } else {
            ++report.draws;
        }
    }
    return report;
}

} // namespace kadoka::shogi::mine_fox
