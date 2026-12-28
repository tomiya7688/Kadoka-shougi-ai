#include "kadoka/obake_nana/obake_nana_league.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/obake_nana/obake_nana_registration.hpp"

#include <span>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::obake_nana {

namespace {

/*
{
  "責務": { "follows": "previous で own_move を指した後、相手の 1 手で current になるかを判定する" },
  "処理": ["手数が 2 進んでいることを確かめる", "自分の手を適用し、相手の合法手を順に試す"],
  "引数": { "previous": "直前に探索した局面", "own_move": "そこで選んだ手", "current": "今回の局面" },
  "戻り値": { "reply": "繋がる場合は自分の手の適用後の局面、繋がらない場合は空" }
}
*/
std::optional<Position> follows(const Position& previous, const Move& own_move, const Position& current) {
    if (current.ply() != previous.ply() + 2) {
        return std::nullopt;
    }
    const Position after_own = previous.after_move(own_move);
    for (const Move& reply : generate_legal_moves(after_own)) {
        if (detail::same_position(after_own.after_move(reply), current)) {
            return after_own;
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "side_log": "なな の Engine なら、その対局の特殊行動データを取り出す" },
  "引数": { "engine": "対局を終えた Engine" },
  "戻り値": { "log": "なな 以外は空" }
}
*/
std::optional<ObakeSideLog> side_log(const Engine* engine) {
    const auto* obake = dynamic_cast<const ObakeNanaMatchEngine*>(engine);
    if (obake == nullptr) {
        return std::nullopt;
    }
    return ObakeSideLog{obake_nana_league_metadata(obake->config()), obake->records()};
}

/*
{
  "責務": { "reset_if_obake": "なな の Engine だけを次の対局用に初期化する" },
  "引数": { "engine": "対局に使う Engine" }
}
*/
void reset_if_obake(Engine* engine) {
    if (auto* obake = dynamic_cast<ObakeNanaMatchEngine*>(engine)) {
        obake->reset();
    }
}

} // namespace

/*
{
  "責務": { "ObakeNanaMatchEngine": "設定を保持し、本体の Engine を作る" },
  "引数": { "config": "昼夜と乱数の設定" }
}
*/
ObakeNanaMatchEngine::ObakeNanaMatchEngine(ObakeNanaConfig config) : config_(config), engine_(config) {}

/*
{
  "責務": { "name": "本体の個体名を返す" },
  "戻り値": { "name": "obake_nana" }
}
*/
std::string ObakeNanaMatchEngine::name() const {
    return engine_.name();
}

/*
{
  "責務": { "search": "局面を対局履歴へ繋いで 1 手選び、行動ログへ残す" },
  "引数": { "position": "探索対象の局面", "limits": "探索の上限（使わない）" },
  "戻り値": { "result": "選んだ手と trace を含む探索結果" }
}
*/
SearchResult ObakeNanaMatchEngine::search(const Position& position, const SearchLimits& limits) {
    if (!history_.empty()) {
        const Position& last = history_.back();
        if (last.ply() == position.ply() && detail::same_position(last, position)) {
            // 同じ手番の再要求は、直前のログを選び直す
            history_.pop_back();
            records_.pop_back();
        } else if (auto after_own = follows(last, engine_.last_decision().move, position)) {
            history_.push_back(std::move(*after_own));
        } else {
            reset();
        }
    }
    history_.push_back(position);
    const SearchRequest request{position, limits, SearchHistoryView{std::span<const Position>(history_)}};
    SearchResult result = engine_.search(request);
    records_.push_back(engine_.last_decision().record);
    return result;
}

/*
{
  "責務": { "reset": "履歴と行動ログを空にする" }
}
*/
void ObakeNanaMatchEngine::reset() noexcept {
    history_.clear();
    records_.clear();
}

/*
{
  "責務": { "records": "行動ログを返す" },
  "戻り値": { "records": "手順どおりの行動ログ" }
}
*/
const std::vector<ExcursionRecord>& ObakeNanaMatchEngine::records() const noexcept {
    return records_;
}

/*
{
  "責務": { "config": "設定を返す" },
  "戻り値": { "config": "昼夜と乱数の設定" }
}
*/
const ObakeNanaConfig& ObakeNanaMatchEngine::config() const noexcept {
    return config_;
}

/*
{
  "責務": { "run_obake_nana_league": "Registry 登録と対局計画に従って headless 対局し、棋譜と特殊行動データを返す" },
  "引数": { "entrants": "個体と Engine", "options": "対局計画", "limits": "対局上限", "opening": "開始局面" },
  "戻り値": { "run": "Registry の保存形式と対局ログ" },
  "エラー": { "std::invalid_argument": "個体が 2 件未満・Engine が空・個体が不正" }
}
*/
LeagueRun run_obake_nana_league(const std::vector<LeagueEntrant>& entrants, const league::SchedulerOptions& options,
                                const runtime::MatchLimits& limits, const Position& opening) {
    if (entrants.size() < 2) {
        throw std::invalid_argument("obake_nana league needs at least two entrants");
    }
    best::ParticipantRegistry registry;
    std::map<std::string, Engine*> engines;
    for (const LeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("obake_nana league entrant must have an engine");
        }
        registry.register_participant(entrant.participant);
        engines[entrant.participant.id.value] = entrant.engine;
    }

    LeagueRun run;
    run.registry_text = best::serialize_registry(registry);
    for (const league::MatchConfig& match : league::create_schedule(registry, options)) {
        Engine* black = engines.at(match.black.value);
        Engine* white = engines.at(match.white.value);
        reset_if_obake(black);
        reset_if_obake(white);
        const runtime::MatchResult played = runtime::run_headless_match(*black, *white, opening, limits);
        LeagueGameLog entry;
        entry.match_id = match.match_id;
        entry.black_id = match.black.value;
        entry.white_id = match.white.value;
        entry.seed = match.seed;
        entry.result = played.outcome.result;
        entry.moves = played.accepted_moves;
        entry.black_illegal = played.black_illegal_outputs;
        entry.white_illegal = played.white_illegal_outputs;
        entry.black_obake = side_log(black);
        entry.white_obake = side_log(white);
        run.games.push_back(std::move(entry));
    }
    return run;
}

} // namespace kadoka::shogi::obake_nana
