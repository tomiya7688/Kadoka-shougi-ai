#undef NDEBUG
#include "kadoka/obake_nana/obake_nana_league.hpp"
#include "kadoka/obake_nana/obake_nana_registration.hpp"

#include <cassert>
#include <cstddef>
#include <span>
#include <stdexcept>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::obake_nana;

namespace {

/*
{
  "責務": { "entrant": "設定から対局ハーネスの参加者を作る" },
  "引数": { "engine": "対局に使う Engine", "config": "個体の設定" },
  "戻り値": { "entrant": "個体・Engine・metadata の組" }
}
*/
LeagueEntrant entrant(ObakeNanaGameEngine& engine, const ObakeNanaConfig& config) {
    return {make_obake_nana_participant(config), &engine, obake_nana_league_metadata(config)};
}

/*
{
  "責務": { "check_side": "組み立てた履歴の手と行動ログが、全履歴を渡した ObakeNanaEngine と一致することを確かめる" },
  "引数": {
    "game": "対局ログ",
    "side": "調べる手番",
    "config": "その手番の個体の設定"
  }
}
*/
void check_side(const LeagueGameLog& game, Color side, const ObakeNanaConfig& config) {
    const auto& actions = side == Color::Black ? game.black_actions : game.white_actions;
    ObakeNanaEngine reference{config};
    std::vector<Position> history{Position::startpos()};
    std::size_t own = 0;
    for (const Move& move : game.moves) {
        const Position position = history.back();
        if (position.side_to_move() == side) {
            const SearchRequest request{
                position, {}, SearchHistoryView{std::span<const Position>(history.data(), history.size())}};
            const Move expected = reference.search(request).best_move;
            assert(expected.from == move.from && expected.to == move.to && expected.promote == move.promote &&
                   expected.drop_piece == move.drop_piece);
            assert(own < actions.size());
            assert(actions[own].own_turn == own);
            assert(actions[own].phase == phase_of(static_cast<std::uint32_t>(own), config));
            assert(actions[own].piece_id == reference.last_decision().record.piece_id);
            assert(actions[own].reason == reference.last_decision().reason);
            ++own;
        }
        history.push_back(position.after_move(move));
    }
    assert(own == actions.size());
}

/*
{
  "責務": { "test_league_records_history_and_metadata": "対局ハーネスで履歴が引き継がれ、周期・位相と行動ログが残り、seed で再現することを確かめる" }
}
*/
void test_league_records_history_and_metadata() {
    ObakeNanaConfig first_config;
    first_config.period = 3;
    ObakeNanaConfig second_config;
    second_config.seed = 7;
    second_config.initial_phase = Phase::Day;
    ObakeNanaGameEngine first{first_config};
    ObakeNanaGameEngine second{second_config};
    runtime::MatchLimits limits;
    limits.max_plies = 40;
    const std::vector<LeagueEntrant> entrants{entrant(first, first_config), entrant(second, second_config)};
    const LeagueRun run = run_obake_nana_league(entrants, {}, limits, Position::startpos());

    assert(!run.games.empty());
    assert(!run.registry_text.empty());
    for (const LeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        const bool first_is_black = game.black_id == entrants[0].participant.id.value;
        const ObakeNanaConfig& black = first_is_black ? first_config : second_config;
        const ObakeNanaConfig& white = first_is_black ? second_config : first_config;
        assert(game.black_metadata == obake_nana_league_metadata(black));
        assert(game.white_metadata == obake_nana_league_metadata(white));
        assert(game.black_actions.size() > 5);
        check_side(game, Color::Black, black);
        check_side(game, Color::White, white);
    }
    const LeagueRun again = run_obake_nana_league(entrants, {}, limits, Position::startpos());
    assert(again.games.size() == run.games.size());
    for (std::size_t index = 0; index < run.games.size(); ++index) {
        assert(again.games[index].moves.size() == run.games[index].moves.size());
        assert(again.games[index].black_actions.size() == run.games[index].black_actions.size());
    }
}

/*
{
  "責務": { "test_retry_and_new_game": "同じ局面の再呼び出しは行動ログを増やさず、reset なしの新しい対局は初期化されることを確かめる" }
}
*/
void test_retry_and_new_game() {
    ObakeNanaGameEngine engine;
    const Position start = Position::startpos();
    const Move first = engine.search(start, {}).best_move;
    assert(engine.history_aware());
    static_cast<void>(engine.search(start, {}));
    assert(engine.records().size() == 1);

    Position after = start.after_move(first);
    ObakeNanaGameEngine opponent;
    after = after.after_move(opponent.search(after, {}).best_move);
    static_cast<void>(engine.search(after, {}));
    assert(engine.records().size() == 2);
    assert(engine.records().back().own_turn == 1);

    static_cast<void>(engine.search(start, {}));
    assert(engine.records().size() == 1);
    assert(engine.records().back().own_turn == 0);
    engine.reset();
    assert(engine.records().empty());
}

/*
{
  "責務": { "test_rejects_bad_entrants": "参加者の不足と Engine の欠落を拒否することを確かめる" }
}
*/
void test_rejects_bad_entrants() {
    ObakeNanaGameEngine engine;
    const LeagueEntrant one = entrant(engine, {});
    ObakeNanaConfig other_config;
    other_config.seed = 2;
    LeagueEntrant missing = entrant(engine, other_config);
    missing.engine = nullptr;
    for (const std::vector<LeagueEntrant>& entrants : {std::vector<LeagueEntrant>{one}, {one, missing}}) {
        bool thrown = false;
        try {
            static_cast<void>(run_obake_nana_league(entrants, {}, {}, Position::startpos()));
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        assert(thrown);
    }
}

} // namespace

/*
{
  "責務": { "main": "対局ハーネスの試験を順に実行する" },
  "戻り値": { "code": "全て通れば 0" }
}
*/
int main() {
    test_league_records_history_and_metadata();
    test_retry_and_new_game();
    test_rejects_bad_entrants();
    return 0;
}
