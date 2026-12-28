#include "kadoka/obake_nana/obake_nana_league.hpp"

#include "kadoka/movegen.hpp"

#include <optional>
#include <span>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::obake_nana {

namespace {

/*
{
  "責務": { "result_name": "対局結果を保存用の名前にする" },
  "引数": { "result": "対局結果" },
  "戻り値": { "name": "固定名" }
}
*/
const char* result_name(runtime::GameResult result) {
    switch (result) {
    case runtime::GameResult::BlackWin:
        return "black_win";
    case runtime::GameResult::WhiteWin:
        return "white_win";
    case runtime::GameResult::Draw:
        return "draw";
    case runtime::GameResult::ReplayRequired:
        return "replay_required";
    case runtime::GameResult::Unresolved:
        return "unresolved";
    }
    return "unknown";
}

/*
{
  "責務": { "reaches": "相手の合法手 1 つで from から to へ進めるかを判定する" },
  "引数": { "from": "相手の手番の局面", "to": "次の局面" },
  "戻り値": { "reachable": "進めるなら true" }
}
*/
bool reaches(const Position& from, const Position& to) {
    for (const Move& move : generate_legal_moves(from)) {
        if (detail::same_position(from.after_move(move), to)) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "actions_of": "Engine が夜のおばけ なな なら行動ログを返す" },
  "引数": { "engine": "対局を終えた Engine" },
  "戻り値": { "actions": "行動ログ。他の Engine は空" }
}
*/
std::vector<ExcursionRecord> actions_of(const Engine* engine) {
    const auto* obake = dynamic_cast<const ObakeNanaGameEngine*>(engine);
    return obake == nullptr ? std::vector<ExcursionRecord>{} : obake->records();
}

} // namespace

/*
{
  "責務": { "ObakeNanaGameEngine": "内側の Engine を設定で作る" },
  "引数": { "config": "昼夜と乱数の設定" }
}
*/
ObakeNanaGameEngine::ObakeNanaGameEngine(ObakeNanaConfig config) : engine_(config) {}

/*
{
  "責務": { "name": "個体名を返す" },
  "戻り値": { "name": "内側の Engine と同じ名前" }
}
*/
std::string ObakeNanaGameEngine::name() const {
    return engine_.name();
}

/*
{
  "責務": { "observe": "受けた局面を履歴へ反映する" },
  "引数": { "position": "今回の自分の手番の局面" },
  "副作用": { "history_ と records_": "更新する" }
}
*/
void ObakeNanaGameEngine::observe(const Position& position) {
    if (!history_.empty()) {
        const Position& last = history_.back();
        if (position.ply() == last.ply() && detail::same_position(last, position)) {
            if (!records_.empty()) {
                records_.pop_back();
            }
            return;
        }
        if (!records_.empty() && records_.back().reason != MoveReason::NoLegalMoves &&
            position.ply() == last.ply() + 2) {
            const Position moved = last.after_move(last_move_);
            if (reaches(moved, position)) {
                history_.push_back(moved);
                history_.push_back(position);
                return;
            }
        }
    }
    reset();
    history_.push_back(position);
}

/*
{
  "責務": { "search": "局面を履歴へ足し、昼夜の行動で 1 手選ぶ" },
  "引数": { "position": "自分の手番の局面", "limits": "探索の上限" },
  "戻り値": { "result": "選んだ手と trace" },
  "副作用": { "history_ と records_": "更新する" }
}
*/
SearchResult ObakeNanaGameEngine::search(const Position& position, const SearchLimits& limits) {
    observe(position);
    const SearchRequest request{position, limits,
                                SearchHistoryView{std::span<const Position>(history_.data(), history_.size())}};
    SearchResult result = engine_.search(request);
    records_.push_back(engine_.last_decision().record);
    last_move_ = result.best_move;
    return result;
}

/*
{
  "責務": { "search": "渡された履歴を正本にして 1 手選ぶ" },
  "引数": { "request": "局面と履歴" },
  "戻り値": { "result": "選んだ手と trace" },
  "副作用": { "history_ と records_": "置き換えと追記をする" }
}
*/
SearchResult ObakeNanaGameEngine::search(const SearchRequest& request) {
    SearchResult result = engine_.search(request);
    history_.assign(request.history.positions.begin(), request.history.positions.end());
    records_.push_back(engine_.last_decision().record);
    last_move_ = result.best_move;
    return result;
}

/*
{
  "責務": { "history_aware": "履歴を使うため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool ObakeNanaGameEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "reset": "履歴と行動ログを空にする" },
  "副作用": { "history_ と records_": "空にする" }
}
*/
void ObakeNanaGameEngine::reset() noexcept {
    history_.clear();
    records_.clear();
}

/*
{
  "責務": { "records": "この対局の行動ログを返す" },
  "戻り値": { "records": "自分の手番順の行動ログ" }
}
*/
const std::vector<ExcursionRecord>& ObakeNanaGameEngine::records() const noexcept {
    return records_;
}

/*
{
  "責務": { "run_obake_nana_league": "個体を登録し、ai_league の計画どおりに対局して棋譜と特殊行動データを残す" },
  "引数": {
    "entrants": "個体と Engine",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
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
    std::map<std::string, const LeagueEntrant*> by_id;
    for (const LeagueEntrant& entrant : entrants) {
        if (entrant.engine == nullptr) {
            throw std::invalid_argument("obake_nana league entrant must have an engine");
        }
        registry.register_participant(entrant.participant);
        by_id[entrant.participant.id.value] = &entrant;
    }
    const std::vector<league::MatchConfig> schedule = league::create_schedule(registry, options);

    LeagueRun run;
    run.registry_text = best::serialize_registry(registry);
    for (const league::MatchConfig& match : schedule) {
        const LeagueEntrant& black = *by_id.at(match.black.value);
        const LeagueEntrant& white = *by_id.at(match.white.value);
        for (Engine* engine : {black.engine, white.engine}) {
            if (auto* obake = dynamic_cast<ObakeNanaGameEngine*>(engine)) {
                obake->reset();
            }
        }
        const runtime::MatchResult played = runtime::run_headless_match(*black.engine, *white.engine, opening, limits);
        LeagueGameLog entry;
        entry.match_id = match.match_id;
        entry.black_id = match.black.value;
        entry.white_id = match.white.value;
        entry.seed = match.seed;
        entry.result = result_name(played.outcome.result);
        entry.moves = played.accepted_moves;
        entry.black_illegal = played.black_illegal_outputs;
        entry.white_illegal = played.white_illegal_outputs;
        entry.black_metadata = black.metadata;
        entry.white_metadata = white.metadata;
        entry.black_actions = actions_of(black.engine);
        entry.white_actions = actions_of(white.engine);
        run.games.push_back(std::move(entry));
    }
    return run;
}

} // namespace kadoka::shogi::obake_nana
