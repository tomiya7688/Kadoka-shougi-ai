#include "kadoka/mine_fox/fox_league.hpp"

#include <stdexcept>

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
    participant.search_config_hash = best::compute_config_hash({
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
    });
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
