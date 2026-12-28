#include "kadoka/obake_nana/obake_nana_league.hpp"

#include "kadoka/movegen.hpp"

#include <span>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::obake_nana {

namespace {

/*
{
  "責務": { "score_of": "対局結果を なな の側の結果にする" },
  "引数": { "outcome": "対局結果", "color": "なな の色" },
  "戻り値": { "score": "勝ち・負け・引き分け（指し直しを含む）・未決着" }
}
*/
GameScore score_of(const runtime::GameOutcome& outcome, Color color) {
    if (outcome.winner.has_value()) {
        return *outcome.winner == color ? GameScore::Win : GameScore::Loss;
    }
    if (outcome.result == runtime::GameResult::Draw || outcome.result == runtime::GameResult::ReplayRequired) {
        return GameScore::Draw;
    }
    return GameScore::Unresolved;
}

/*
{
  "責務": { "append_reply": "履歴末尾から合法手 1 つで target になる場合に、target を履歴へ足す" },
  "引数": { "history": "空でない履歴", "target": "到達先の局面" },
  "戻り値": { "linked": "足せた場合は true" },
  "副作用": { "history": "成功した場合だけ 1 局面を足す" }
}
*/
bool append_reply(std::vector<Position>& history, const Position& target) {
    for (const Move& move : generate_legal_moves(history.back())) {
        if (detail::same_position(history.back().after_move(move), target)) {
            history.push_back(target);
            return true;
        }
    }
    return false;
}

} // namespace

/*
{
  "責務": { "ObakeNanaHistoryEngine": "設定を受けて作る" },
  "引数": { "config": "昼夜と乱数の設定" }
}
*/
ObakeNanaHistoryEngine::ObakeNanaHistoryEngine(const ObakeNanaConfig& config) : engine_(config) {}

/*
{
  "責務": { "name": "個体名を返す" },
  "戻り値": { "name": "obake_nana" }
}
*/
std::string ObakeNanaHistoryEngine::name() const {
    return engine_.name();
}

/*
{
  "責務": { "search": "局面を履歴へつなぎ、履歴つきで 1 手選ぶ" },
  "引数": { "position": "自分の手番の局面", "limits": "探索の上限" },
  "戻り値": { "result": "探索結果" }
}
*/
SearchResult ObakeNanaHistoryEngine::search(const Position& position, const SearchLimits& limits) {
    extend_history(position);
    const SearchRequest request{position, limits, SearchHistoryView{std::span<const Position>(history_)}};
    SearchResult result = engine_.search(request);
    last_move_.reset();
    if (engine_.last_decision().reason != MoveReason::NoLegalMoves) {
        last_move_ = engine_.last_decision().move;
    }
    return result;
}

/*
{
  "責務": { "reset": "開始局面を起点にして、次の対局を始める" },
  "引数": { "opening": "開始局面" },
  "副作用": { "履歴": "前の対局の内容を捨てる" }
}
*/
void ObakeNanaHistoryEngine::reset(const Position& opening) {
    history_.assign(1, opening);
    last_move_.reset();
}

/*
{
  "責務": { "last_decision": "直前の選択結果を返す" },
  "戻り値": { "decision": "直前の選択結果" }
}
*/
const ObakeNanaDecision& ObakeNanaHistoryEngine::last_decision() const noexcept {
    return engine_.last_decision();
}

/*
{
  "責務": { "extend_history": "受け取った局面までの着手を履歴へ足す" },
  "引数": { "position": "今回の局面" },
  "副作用": { "history_": "結べれば追記し、結べなければ position だけにする" }
}
*/
void ObakeNanaHistoryEngine::extend_history(const Position& position) {
    if (!history_.empty()) {
        if (detail::same_position(history_.back(), position)) {
            return;
        }
        if (last_move_.has_value()) {
            history_.push_back(history_.back().after_move(*last_move_));
            if (append_reply(history_, position)) {
                return;
            }
        } else if (append_reply(history_, position)) {
            return;
        }
    }
    history_.assign(1, position);
}

/*
{
  "責務": { "run_obake_nana_league": "なな が参加する ai_league の対局を行い、記録を返す" },
  "引数": {
    "config": "なな の設定",
    "opponents": "相手",
    "options": "対局計画",
    "limits": "対局上限",
    "opening": "開始局面"
  },
  "戻り値": { "run": "リーグの結果" }
}
*/
ObakeNanaLeagueRun run_obake_nana_league(const ObakeNanaConfig& config, const std::vector<ObakeNanaOpponent>& opponents,
                                         const league::SchedulerOptions& options, const runtime::MatchLimits& limits,
                                         const Position& opening) {
    if (opponents.empty()) {
        throw std::invalid_argument("obake nana league needs at least one opponent");
    }
    best::ParticipantRegistry registry;
    const best::Participant self = register_obake_nana_participant(registry, config);
    std::map<std::string, Engine*> engines;
    for (const ObakeNanaOpponent& opponent : opponents) {
        if (opponent.engine == nullptr) {
            throw std::invalid_argument("obake nana league opponent must have an engine");
        }
        registry.register_participant(opponent.participant);
        engines[opponent.participant.id.value] = opponent.engine;
    }
    ObakeNanaHistoryEngine nana(config);
    engines[self.id.value] = &nana;

    ObakeNanaLeagueRun run;
    run.registry_text = best::serialize_registry(registry);
    for (const league::MatchConfig& match : league::create_schedule(registry, options)) {
        const bool is_black = match.black.value == self.id.value;
        if (!is_black && match.white.value != self.id.value) {
            continue;
        }
        nana.reset(opening);
        runtime::MatchResult played = runtime::run_headless_match(*engines.at(match.black.value),
                                                                  *engines.at(match.white.value), opening, limits);
        ObakeNanaLeagueGame game;
        game.match_id = match.match_id;
        game.black_id = match.black.value;
        game.white_id = match.white.value;
        game.seed = match.seed;
        game.metadata = obake_nana_league_metadata(config);
        game.record.initial = opening;
        game.record.moves = std::move(played.accepted_moves);
        game.record.color = is_black ? Color::Black : Color::White;
        game.record.score = score_of(played.outcome, game.record.color);
        game.record.illegal_outputs = is_black ? played.black_illegal_outputs : played.white_illegal_outputs;
        game.behavior = analyze_game(game.record, config);
        game.special_data = format_game_report(game.behavior, config);
        run.totals.add(game.behavior.metrics);
        run.games.push_back(std::move(game));
    }
    return run;
}

} // namespace kadoka::shogi::obake_nana
