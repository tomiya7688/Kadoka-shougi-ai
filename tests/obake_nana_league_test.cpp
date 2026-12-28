#undef NDEBUG
#include "kadoka/obake_nana/obake_nana_league.hpp"
#include "kadoka/obake_nana/obake_nana_registration.hpp"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::obake_nana;

namespace {

int failures = 0;

/*
{
  "責務": { "expect": "条件が偽なら失敗を数えて検査名を出す" },
  "引数": { "condition": "満たすべき条件", "message": "検査名" },
  "副作用": { "failures": "失敗時に 1 増やす" }
}
*/
void expect(bool condition, const std::string& message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAILED: %s\n", message.c_str());
    }
}

/*
{
  "責務": { "check_side": "対局経路で選んだ手と行動ログが、全履歴を渡した場合と一致することを確かめる" },
  "処理": [
    "棋譜を開始局面から再現する",
    "指定の手番ごとに全履歴つきの ObakeNanaEngine で選び直し、手・手数・位相・理由を比べる"
  ],
  "引数": { "game": "対局ログ", "log": "検査する側の特殊行動データ", "config": "その側の設定", "side": "0 は先手、1 は後手" }
}
*/
void check_side(const LeagueGameLog& game, const ObakeSideLog& log, const ObakeNanaConfig& config, std::size_t side) {
    std::vector<Position> full{Position::startpos()};
    for (const Move& move : game.moves) {
        full.push_back(full.back().after_move(move));
    }
    ObakeNanaEngine reference(config);
    std::size_t turn = 0;
    for (std::size_t ply = side; ply < game.moves.size(); ply += 2, ++turn) {
        // なな の後手は、最初の手番の局面を履歴の起点にする
        const std::span<const Position> history(full.data() + side, ply + 1 - side);
        const SearchResult result = reference.search(SearchRequest{full[ply], SearchLimits{}, {history}});
        expect(result.best_move.to == game.moves[ply].to && result.best_move.from == game.moves[ply].from,
               "match move equals the full-history move");
        expect(turn < log.records.size(), "every own turn is logged");
        if (turn >= log.records.size()) {
            return;
        }
        const ExcursionRecord& record = log.records[turn];
        expect(record.own_turn == turn && record.phase == phase_of(record.own_turn, config),
               "logged phase follows period");
        expect(record.reason == reference.last_decision().record.reason, "logged reason equals full-history reason");
        expect(record.piece_id == reference.last_decision().record.piece_id, "tracked piece ID equals full history");
    }
    expect(log.records.size() == turn, "one record per own turn");
}

/*
{
  "責務": { "test_league": "2 個体の総当たりで、登録・棋譜・周期と位相の metadata・行動ログが残ることを確かめる" }
}
*/
void test_league() {
    ObakeNanaConfig first;
    first.period = 3;
    ObakeNanaConfig second;
    second.period = 4;
    second.initial_phase = Phase::Day;
    second.seed = 9;
    ObakeNanaMatchEngine a(first);
    ObakeNanaMatchEngine b(second);
    const std::vector<LeagueEntrant> entrants{{make_obake_nana_participant(first), &a},
                                              {make_obake_nana_participant(second), &b}};
    runtime::MatchLimits limits;
    limits.max_plies = 40;
    const LeagueRun run = run_obake_nana_league(entrants, {}, limits, Position::startpos());
    expect(run.games.size() == 2, "both colors are played");
    expect(!run.registry_text.empty(), "registry is serialized");
    for (const LeagueGameLog& game : run.games) {
        expect(game.black_illegal == 0 && game.white_illegal == 0, "no illegal output");
        expect(game.black_obake.has_value() && game.white_obake.has_value(), "both sides keep obake data");
        if (!game.black_obake || !game.white_obake) {
            continue;
        }
        const bool first_is_black = game.black_id == entrants[0].participant.id.value;
        const ObakeNanaConfig& black = first_is_black ? first : second;
        const ObakeNanaConfig& white = first_is_black ? second : first;
        expect(game.black_obake->metadata == obake_nana_league_metadata(black), "black metadata is kept");
        expect(game.white_obake->metadata == obake_nana_league_metadata(white), "white metadata is kept");
        check_side(game, *game.black_obake, black, 0);
        check_side(game, *game.white_obake, white, 1);
    }
}

/*
{
  "責務": { "test_history_boundaries": "同じ局面の再要求でログが増えず、繋がらない局面では新しい対局になることを確かめる" }
}
*/
void test_history_boundaries() {
    ObakeNanaMatchEngine engine;
    const Position start = Position::startpos();
    const SearchResult first = engine.search(start, SearchLimits{});
    const SearchResult again = engine.search(start, SearchLimits{});
    expect(first.best_move.to == again.best_move.to, "retry returns the same move");
    expect(engine.records().size() == 1, "retry does not duplicate the log");
    const Position after = start.after_move(again.best_move);
    const Position next = after.after_move(ObakeNanaEngine{}.search(after, SearchLimits{}).best_move);
    (void)engine.search(next, SearchLimits{});
    expect(engine.records().size() == 2 && engine.records().back().own_turn == 1, "opponent reply connects history");
    (void)engine.search(start, SearchLimits{});
    expect(engine.records().size() == 1 && engine.records().back().own_turn == 0, "new game clears history");
}

} // namespace

/*
{
  "責務": { "main": "対局接続の検査を実行する" },
  "戻り値": { "exit": "全検査に通れば成功" }
}
*/
int main() {
    test_league();
    test_history_boundaries();
    if (failures != 0) {
        std::fprintf(stderr, "obake_nana_league_test: %d failure(s)\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("obake_nana_league_test: all checks passed\n");
    return EXIT_SUCCESS;
}
