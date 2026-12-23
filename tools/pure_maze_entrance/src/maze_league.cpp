#include "kadoka/maze/maze_league.hpp"

#include <array>
#include <chrono>
#include <map>
#include <stdexcept>
#include <utility>

namespace kadoka::maze {

namespace {

// 4変種の並び。登録と対局の順を固定する
constexpr std::array<MazeVariant, 4> kAllVariants = {
    MazeVariant::Official,
    MazeVariant::PureComplexityMaximizer,
    MazeVariant::PureSafeComplexitySelector,
    MazeVariant::PureAsymmetricSearchComplexity,
};

/*
{
  "責務": { "result_name": "対局結果を保存用の名前にする" },
  "引数": { "result": "対局結果" },
  "戻り値": { "name": "固定名" }
}
*/
const char* result_name(shogi::runtime::GameResult result) {
    switch (result) {
    case shogi::runtime::GameResult::BlackWin:
        return "black_win";
    case shogi::runtime::GameResult::WhiteWin:
        return "white_win";
    case shogi::runtime::GameResult::Draw:
        return "draw";
    case shogi::runtime::GameResult::ReplayRequired:
        return "replay_required";
    case shogi::runtime::GameResult::Unresolved:
        return "unresolved";
    }
    return "unknown";
}

} // namespace

/*
{
  "責務": { "time_control_name": "時間設定の名前を返す" },
  "引数": { "profile": "時間設定" },
  "戻り値": { "name": "固定の英語名" }
}
*/
std::string_view time_control_name(TimeControlProfile profile) {
    switch (profile) {
    case TimeControlProfile::UltraFast:
        return "ultra_fast";
    case TimeControlProfile::Fast:
        return "fast";
    case TimeControlProfile::Normal:
        return "normal";
    case TimeControlProfile::Long:
        return "long";
    }
    return "unknown";
}

/*
{
  "責務": { "search_limits_for": "時間設定の1手の制限を作る（既定値 #326）" },
  "引数": { "profile": "時間設定" },
  "戻り値": { "limits": "時間上限だけを持つ探索の制限" }
}
*/
shogi::SearchLimits search_limits_for(TimeControlProfile profile) {
    shogi::SearchLimits limits;
    switch (profile) {
    case TimeControlProfile::UltraFast:
        limits.time_limit = std::chrono::milliseconds(50); // 既定値 #326
        break;
    case TimeControlProfile::Fast:
        limits.time_limit = std::chrono::milliseconds(200); // 既定値 #326
        break;
    case TimeControlProfile::Normal:
        limits.time_limit = std::chrono::milliseconds(1000); // 既定値 #326
        break;
    case TimeControlProfile::Long:
        limits.time_limit = std::chrono::milliseconds(5000); // 既定値 #326
        break;
    }
    return limits;
}

/*
{
  "責務": { "match_limits_for": "時間設定の対局上限を作る。先後とも同じ制限にする" },
  "引数": { "profile": "時間設定" },
  "戻り値": { "limits": "headless 対局の上限" }
}
*/
shogi::runtime::MatchLimits match_limits_for(TimeControlProfile profile) {
    shogi::runtime::MatchLimits limits;
    limits.black_search = search_limits_for(profile);
    limits.white_search = search_limits_for(profile);
    return limits;
}

/*
{
  "責務": { "make_maze_participant": "変種と設定から ParticipantRegistry に登録する競技個体を作る" },
  "引数": { "variant": "変種", "options": "探索の設定" },
  "戻り値": { "participant": "設定 hash と ID を設定した個体" }
}
*/
best::Participant make_maze_participant(MazeVariant variant, const MazeOptions& options) {
    MazeOptions tuned = options;
    tuned.variant = variant;
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(variant_registry_id(variant));
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(variant_registry_id(variant));
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"minimax_depth", std::to_string(tuned.minimax_depth)},
        {"default_node_limit", std::to_string(tuned.default_node_limit)},
        {"memory_capacity", std::to_string(tuned.memory_capacity)},
        {"reply_tolerance_cp", std::to_string(tuned.reply_tolerance_cp)},
        {"safety_cap_cp", std::to_string(tuned.safety.safety_cap_cp)},
        {"winning_cp", std::to_string(tuned.safety.winning_cp)},
        {"proven_win_cp", std::to_string(tuned.safety.proven_win_cp)},
        {"forced_loss_score_cp", std::to_string(tuned.safety.forced_loss_score_cp)},
        {"opponent_plausible", std::to_string(tuned.weights.opponent_plausible)},
        {"opponent_replies", std::to_string(tuned.weights.opponent_replies)},
        {"tactical", std::to_string(tuned.weights.tactical)},
        {"reply_instability", std::to_string(tuned.weights.reply_instability)},
        {"method_disagreement", std::to_string(tuned.weights.method_disagreement)},
        {"self_per_reply", std::to_string(tuned.weights.self_per_reply)},
        {"overpay_per_100cp", std::to_string(tuned.weights.overpay_per_100cp)},
        {"evaluator", "material"},
        {"repetition", "core_adjudicate_repetition_at_root"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_maze_participants": "4変種を共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry", "options": "探索の設定" },
  "戻り値": { "participants": "登録した個体の一覧" }
}
*/
std::vector<best::Participant> register_maze_participants(best::ParticipantRegistry& registry,
                                                          const MazeOptions& options) {
    std::vector<best::Participant> registered;
    for (const MazeVariant variant : kAllVariants) {
        best::Participant participant = make_maze_participant(variant, options);
        registry.register_participant(participant);
        registered.push_back(std::move(participant));
    }
    return registered;
}

/*
{
  "責務": { "run_maze_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
  "引数": {
    "entrants": "個体と Engine",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": { "run": "Registry の保存形式と対局ログ" }
}
*/
MazeLeagueRun run_maze_league(const std::vector<MazeLeagueEntrant>& entrants, const league::SchedulerOptions& options,
                              const shogi::runtime::MatchLimits& limits, const shogi::Position& opening) {
    if (entrants.size() < 2) {
        throw std::invalid_argument("maze league needs at least two entrants");
    }
    best::ParticipantRegistry registry;
    std::map<std::string, shogi::Engine*> engines;
    for (const MazeLeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("maze league entrant must have an engine");
        }
        registry.register_participant(entrant.participant);
        engines[entrant.participant.id.value] = entrant.engine;
    }
    const std::vector<league::MatchConfig> schedule = league::create_schedule(registry, options);

    MazeLeagueRun run;
    run.registry_text = best::serialize_registry(registry);
    for (const league::MatchConfig& match : schedule) {
        const shogi::runtime::MatchResult played = shogi::runtime::run_headless_match(
            *engines.at(match.black.value), *engines.at(match.white.value), opening, limits);
        MazeLeagueGame entry;
        entry.match_id = match.match_id;
        entry.black_id = match.black.value;
        entry.white_id = match.white.value;
        entry.seed = match.seed;
        entry.result = result_name(played.outcome.result);
        entry.plies = played.accepted_moves.size();
        entry.black_illegal = played.black_illegal_outputs;
        entry.white_illegal = played.white_illegal_outputs;
        run.games.push_back(std::move(entry));
    }
    return run;
}

} // namespace kadoka::maze
