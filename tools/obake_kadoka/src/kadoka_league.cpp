#include "kadoka/obake_kadoka/kadoka_league.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/obake_kadoka/kadoka_engine.hpp"

#include <sstream>
#include <string>
#include <vector>

namespace kadoka::obake_kadoka {

namespace {

// 平手の初期局面（先手番）。測定の開始局面として全局で共通に使う
constexpr const char* kOpeningSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";

// {
//   責務: [number_text: 数値を設定 hash 用の文字列へ変える（表示の精度を固定する）]
//   引数: [
//     value: 変換する数値
//   ]
//   戻り値: [ 固定精度の文字列 ]
//   副作用: なし
//   エラー: なし
// }
std::string number_text(double value) {
    std::ostringstream out;
    out.precision(17);
    out << value;
    return out.str();
}

} // namespace

RandomLegalEngine::RandomLegalEngine(std::uint64_t seed) : rng_(seed) {}

std::string RandomLegalEngine::name() const {
    return "random_legal";
}

shogi::SearchResult RandomLegalEngine::search(const shogi::Position& position, const shogi::SearchLimits&) {
    const std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
    shogi::SearchResult result;
    result.info = "random_legal";
    if (legal.empty()) {
        result.action = shogi::EngineAction::Resign;
        return result;
    }
    result.best_move = legal[static_cast<std::size_t>(rng_() % legal.size())];
    return result;
}

best::Participant make_kadoka_participant(const KadokaConfig& config) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(kKadokaRegistryId);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(kKadokaRegistryId);
    participant.model_version = "stage2";
    participant.search_config_hash = best::compute_config_hash({
        {"material_weight", number_text(config.material_weight)},
        {"king_guard_weight", number_text(config.king_guard_weight)},
        {"mobility_weight", number_text(config.mobility_weight)},
        {"noise_weight", number_text(config.noise_weight)},
        {"many_places_threshold", std::to_string(config.many_places_threshold)},
        {"max_attempts_per_turn", std::to_string(config.max_attempts_per_turn)},
        {"memory_weight", number_text(config.memory_weight)},
        {"hypothesis_weight", number_text(config.hypothesis_weight)},
        {"distraction_rate", number_text(config.distraction_rate)},
        {"distraction_budget_drop", number_text(config.distraction_budget_drop)},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

LeagueSummary measure_against(const KadokaConfig& config, shogi::Engine& opponent, std::uint32_t games,
                              std::uint64_t seed, const runtime::MatchLimits& limits) {
    LeagueSummary summary;
    const shogi::Position opening = shogi::Position::from_sfen(kOpeningSfen);
    // Runtime の試行上限は、かどかの拒否上限より 1 回多くする（最後の 1 回で合法手一覧から提案させるため）
    runtime::MatchLimits effective = limits;
    effective.max_engine_attempts_per_turn = config.max_attempts_per_turn + 1;
    for (std::uint32_t index = 0; index < games; ++index) {
        // 先後を交互にし、局ごとに別の seed で新しいかどかを作る
        const bool kadoka_black = index % 2 == 0;
        const std::uint64_t game_seed = seed + 2ULL * static_cast<std::uint64_t>(index);
        KadokaEngine kadoka(config, game_seed);

        const runtime::MatchResult match = kadoka_black
                                               ? runtime::run_headless_match(kadoka, opponent, opening, effective)
                                               : runtime::run_headless_match(opponent, kadoka, opening, effective);

        ++summary.games;
        const shogi::Color kadoka_color = kadoka_black ? shogi::Color::Black : shogi::Color::White;
        const std::optional<shogi::Color> winner = match.outcome.winner;
        if (match.stopped_side.has_value() && *match.stopped_side == kadoka_color) {
            ++summary.losses;
        } else if (!winner.has_value()) {
            ++summary.draws;
        } else if (*winner == kadoka_color) {
            ++summary.wins;
        } else {
            ++summary.losses;
        }
    }
    return summary;
}

} // namespace kadoka::obake_kadoka
