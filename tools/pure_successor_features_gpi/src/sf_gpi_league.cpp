#include "kadoka/successor/sf_gpi_league.hpp"

#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/successor/sf_gpi_learning.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <random>
#include <stdexcept>

namespace kadoka::shogi::successor {

namespace {

/*
{
  "責務": { "record": "1 回の探索の計測値を足し込む" },
  "引数": { "engine": "計測先", "limits": "与えた上限", "result": "探索結果", "started": "開始時刻" },
  "副作用": { "engine": "計測値が更新される" }
}
*/
void record(MeasuredEngine& engine, const SearchLimits& limits, const SearchResult& result,
            std::chrono::steady_clock::time_point started) {
    const auto elapsed = std::chrono::steady_clock::now() - started;
    const auto us = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count());
    ++engine.calls;
    engine.nodes += result.nodes;
    engine.total_us += us;
    engine.max_us = std::max(engine.max_us, us);
    if (limits.node_limit && result.nodes > *limits.node_limit) {
        ++engine.node_violations;
    }
    if (limits.time_limit && elapsed > *limits.time_limit + std::chrono::milliseconds(50)) {
        ++engine.time_violations;
    }
}

} // namespace

/*
{
  "責務": { "name": "内側の名前を返す" },
  "戻り値": { "name": "内側の名前" }
}
*/
std::string MeasuredEngine::name() const {
    return inner_.name();
}

/*
{
  "責務": { "search": "内側の探索を計測して返す" },
  "引数": { "position": "局面", "limits": "上限" },
  "戻り値": { "result": "内側の結果" }
}
*/
SearchResult MeasuredEngine::search(const Position& position, const SearchLimits& limits) {
    const auto started = std::chrono::steady_clock::now();
    SearchResult result = inner_.search(position, limits);
    record(*this, limits, result, started);
    return result;
}

/*
{
  "責務": { "history_aware": "内側の履歴対応をそのまま返す" },
  "戻り値": { "aware": "内側の値" }
}
*/
bool MeasuredEngine::history_aware() const {
    return inner_.history_aware();
}

/*
{
  "責務": { "search": "履歴つきの要求を内側へ渡して計測する" },
  "引数": { "request": "局面・上限・履歴" },
  "戻り値": { "result": "内側の結果" }
}
*/
SearchResult MeasuredEngine::search(const SearchRequest& request) {
    const auto started = std::chrono::steady_clock::now();
    SearchResult result = inner_.search(request);
    record(*this, request.limits, result, started);
    return result;
}

/*
{
  "責務": { "make_participant": "family と設定テキストから競技個体を作る" },
  "引数": { "family": "family と model_id", "config_text": "設定テキスト" },
  "戻り値": { "participant": "ID を設定した個体" }
}
*/
best::Participant make_participant(std::string_view family, std::string_view config_text) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(family);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(family);
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({{"config", std::string(config_text)}});
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_sf_gpi_participant": "成功特徴量 GPI の個体を共通 Registry へ登録する" },
  "引数": { "registry": "登録先", "config": "policy と重み" },
  "戻り値": { "participant": "登録した個体" }
}
*/
best::Participant register_sf_gpi_participant(best::ParticipantRegistry& registry,
                                              const SuccessorFeatureGpiConfig& config) {
    best::Participant participant = make_participant(kSfGpiRegistryId, serialize_config(config));
    registry.register_participant(participant);
    return participant;
}

/*
{
  "責務": { "make_openings": "seed から再現できる開始局面を作る" },
  "引数": { "count": "局面数", "plies": "指す手数", "seed": "seed" },
  "戻り値": { "openings": "終端でない局面の列" }
}
*/
std::vector<Position> make_openings(std::size_t count, std::uint32_t plies, std::uint64_t seed) {
    std::mt19937_64 rng(seed);
    std::vector<Position> openings;
    while (openings.size() < count) {
        Position position = Position::startpos();
        for (std::uint32_t ply = 0; ply < plies; ++ply) {
            const std::vector<Move> moves = generate_legal_moves(position);
            if (moves.empty()) {
                break;
            }
            position = position.after_move(moves[static_cast<std::size_t>(rng() % moves.size())]);
        }
        if (adjudicate_terminal_position(position).status == TerminalPositionStatus::Ongoing) {
            openings.push_back(position);
        }
    }
    return openings;
}

/*
{
  "責務": { "run_league": "開始局面ごとに先後を入れ替えた総当たりを行い、成績を集計する" },
  "引数": { "entrants": "個体", "openings": "開始局面", "limits": "共通の予算" },
  "戻り値": { "summary": "集計" }
}
*/
LeagueSummary run_league(const std::vector<LeagueEntrant>& entrants, const std::vector<Position>& openings,
                         const runtime::MatchLimits& limits) {
    if (entrants.size() < 2 || openings.empty()) {
        throw std::invalid_argument("successor feature league needs two entrants and an opening");
    }
    best::ParticipantRegistry registry;
    std::map<std::string, Engine*> engines;
    for (const LeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("successor feature league entrant must have an engine");
        }
        registry.register_participant(entrant.participant);
        engines[entrant.participant.id.value] = entrant.engine;
    }
    const std::vector<league::MatchConfig> schedule = league::create_schedule(registry, {});

    LeagueSummary summary;
    for (const Position& opening : openings) {
        for (const league::MatchConfig& match : schedule) {
            const runtime::MatchResult played = runtime::run_headless_match(
                *engines.at(match.black.value), *engines.at(match.white.value), opening, limits);
            Wdl& black = summary.pairs[{match.black.value, match.white.value}];
            Wdl& white = summary.pairs[{match.white.value, match.black.value}];
            switch (played.outcome.result) {
            case runtime::GameResult::BlackWin:
                ++black.win;
                ++white.loss;
                break;
            case runtime::GameResult::WhiteWin:
                ++black.loss;
                ++white.win;
                break;
            case runtime::GameResult::Draw:
                ++black.draw;
                ++white.draw;
                break;
            case runtime::GameResult::ReplayRequired:
            case runtime::GameResult::Unresolved:
                ++black.unresolved;
                ++white.unresolved;
                {
                    // 勝敗が無い局は、先手から見た駒得を補助指標として残す
                    const double material = feature_vector(played.final_position, Color::Black)[0];
                    black.unresolved_material += material;
                    white.unresolved_material -= material;
                }
                break;
            }
            ++summary.games;
            summary.illegal_outputs += played.black_illegal_outputs + played.white_illegal_outputs;
        }
    }
    return summary;
}

} // namespace kadoka::shogi::successor
