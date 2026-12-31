#include "kadoka/tatsumaki/detail_report.hpp"

#include "kadoka/tatsumaki/branch_policy.hpp"

#include <set>
#include <span>
#include <stdexcept>

namespace kadoka::shogi::tatsumaki {

namespace {

// {
//   責務: [count_game: 層の対局数と勝敗を足す],
//   引数: [tally: 足し先] [won: 勝ちか] [lost: 負けか]
// }
void count_game(Tally& tally, bool won, bool lost) {
    ++tally.games;
    tally.wins += won ? 1U : 0U;
    tally.losses += lost ? 1U : 0U;
}

// {
//   責務: [tally_json: 層の集計を JSON の object にする],
//   引数: [tally: 集計],
//   戻り値: [json: object の文字列]
// }
std::string tally_json(const Tally& tally) {
    return "{\"games\":" + std::to_string(tally.games) + ",\"wins\":" + std::to_string(tally.wins) +
           ",\"losses\":" + std::to_string(tally.losses) + "}";
}

} // namespace

DetailReport summarize_games(const std::vector<LeagueGameLog>& games, const std::string& participant_id,
                             const AffinityModel& model, const TerritoryThresholds& thresholds) {
    DetailReport report;
    std::map<std::string, std::set<std::string>> positions;
    for (const LeagueGameLog& game : games) {
        const bool black = game.black_id == participant_id;
        if (!black && game.white_id != participant_id) {
            continue;
        }
        if (game.history.empty()) {
            throw std::invalid_argument("tatsumaki detail report needs the game history");
        }
        const Color side = black ? Color::Black : Color::White;
        const bool won = game.result == (black ? "black_win" : "white_win");
        const bool lost = game.result == (black ? "white_win" : "black_win");

        std::vector<std::string> timeline;
        TerritoryTrace last;
        bool recovered = false;
        bool descendant = false;
        for (std::size_t index = 0; index < game.history.size(); ++index) {
            const std::span<const Position> prefix(game.history.data(), index + 1);
            last = classify_territory(prefix, side, model, thresholds);
            const std::string state(to_string(last.state));
            timeline.push_back(state);
            positions[state].insert(position_key(game.history[index]));
            const bool inside = last.state == TerritoryState::Core || last.state == TerritoryState::Branch;
            recovered = recovered || (inside && last.deviation_ply.has_value());
            descendant = descendant || last.state == TerritoryState::Descendant;
        }

        count_game(report.total, won, lost);
        if (!last.ever_in_territory) {
            count_game(report.never_entered, won, lost);
        } else if (!last.deviation_ply) {
            count_game(report.retained, won, lost);
        } else {
            count_game(report.exited, won, lost);
            ++report.recovery_attempts;
            report.recovery_successes += recovered ? 1U : 0U;
            ++report.deviation_plies[*last.deviation_ply];
        }
        if (descendant) {
            count_game(report.descendant, won, lost);
        }
        report.timelines.push_back(std::move(timeline));
    }
    for (const auto& [state, keys] : positions) {
        report.unique_positions[state] = keys.size();
    }
    return report;
}

std::string to_json(const DetailReport& report) {
    const double adoption = report.total.games == 0 ? 0.0
                                                    : static_cast<double>(report.retained.games + report.exited.games) /
                                                          static_cast<double>(report.total.games);
    std::string json = "{\"adoption_rate\":" + std::to_string(adoption) + ",\"total\":" + tally_json(report.total) +
                       ",\"retained\":" + tally_json(report.retained) + ",\"exited\":" + tally_json(report.exited) +
                       ",\"never_entered\":" + tally_json(report.never_entered) +
                       ",\"descendant\":" + tally_json(report.descendant) +
                       ",\"recovery_attempts\":" + std::to_string(report.recovery_attempts) +
                       ",\"recovery_successes\":" + std::to_string(report.recovery_successes);
    json += ",\"deviation_plies\":{";
    std::string separator;
    for (const auto& [ply, count] : report.deviation_plies) {
        json += separator + "\"" + std::to_string(ply) + "\":" + std::to_string(count);
        separator = ",";
    }
    json += "},\"unique_positions\":{";
    separator.clear();
    for (const auto& [state, count] : report.unique_positions) {
        json += separator + "\"" + state + "\":" + std::to_string(count);
        separator = ",";
    }
    json += "},\"timelines\":[";
    separator.clear();
    for (const std::vector<std::string>& timeline : report.timelines) {
        json += separator + "[";
        std::string inner;
        for (const std::string& state : timeline) {
            json += inner + "\"" + state + "\"";
            inner = ",";
        }
        json += "]";
        separator = ",";
    }
    json += "]}";
    return json;
}

} // namespace kadoka::shogi::tatsumaki
