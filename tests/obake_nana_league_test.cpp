#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/obake_nana/obake_nana_league.hpp"

#include <cassert>
#include <stdexcept>
#include <string>

using namespace kadoka::shogi;
using namespace kadoka::shogi::obake_nana;

namespace {

/*
{
  "責務": { "LastLegalEngine": "合法手の末尾を指す、試験用の相手" }
}
*/
class LastLegalEngine final : public Engine {
  public:
    using Engine::search;

    /*
    {
      "責務": { "name": "試験用の名前を返す" },
      "戻り値": { "name": "last_legal" }
    }
    */
    [[nodiscard]] std::string name() const override {
        return "last_legal";
    }

    /*
    {
      "責務": { "search": "合法手の末尾を返す" },
      "引数": { "position": "局面", "limits": "使わない" },
      "戻り値": { "result": "合法手。無ければ既定値" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits&) override {
        SearchResult result;
        const auto legal = generate_legal_moves(position);
        if (!legal.empty()) {
            result.best_move = legal.back();
        }
        return result;
    }
};

/*
{
  "責務": { "opponent_participant": "相手の個体を作る" },
  "戻り値": { "participant": "ID を設定した個体" }
}
*/
kadoka::best::Participant opponent_participant() {
    kadoka::best::Participant participant = make_obake_nana_participant();
    participant.family = "last-legal";
    participant.model_id = "last_legal";
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "test_history_engine": "局面だけを渡しても、手数・再要求・リセット・結べない局面が正しく扱われることを確かめる" },
  "処理": [
    "period 1 で 1 手指し、相手の手の後は昼・1 手目になることを確かめる",
    "同じ局面の再要求で手数が増えないことを確かめる",
    "reset 後と、結べない局面では 0 手目になることを確かめる",
    "後手番は開始局面からの 1 手でつながることを確かめる"
  ]
}
*/
void test_history_engine() {
    ObakeNanaConfig config;
    config.period = 1;
    ObakeNanaHistoryEngine engine(config);
    const Position start = Position::startpos();
    engine.reset(start);
    const Position mine = start.after_move(engine.search(start, SearchLimits{}).best_move);
    const Position next = mine.after_move(generate_legal_moves(mine).back());
    (void)engine.search(next, SearchLimits{});
    assert(engine.last_decision().record.own_turn == 1);
    assert(engine.last_decision().record.phase == Phase::Day);
    (void)engine.search(next, SearchLimits{});
    assert(engine.last_decision().record.own_turn == 1);
    engine.reset(start);
    (void)engine.search(start, SearchLimits{});
    assert(engine.last_decision().record.own_turn == 0);
    (void)engine.search(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1"), SearchLimits{});
    assert(engine.last_decision().record.own_turn == 0);

    engine.reset(start);
    const Position white_turn = start.after_move(generate_legal_moves(start).front());
    const Position white_done = white_turn.after_move(engine.search(white_turn, SearchLimits{}).best_move);
    (void)engine.search(white_done.after_move(generate_legal_moves(white_done).back()), SearchLimits{});
    assert(engine.last_decision().record.own_turn == 1);
}

/*
{
  "責務": { "test_league": "先後 2 局の対局で、metadata・特殊行動データ・合計が作られることを確かめる" },
  "処理": [
    "短い手数上限で 2 局行い、非合法出力が無く、目的外の手が無い（対局中の追跡が解析と一致する）ことを確かめる",
    "相手が無い場合と Engine が空の場合の拒否を確かめる"
  ]
}
*/
void test_league() {
    ObakeNanaConfig config;
    config.period = 2;
    LastLegalEngine opponent;
    runtime::MatchLimits limits;
    limits.max_plies = 24;
    const ObakeNanaLeagueRun run =
        run_obake_nana_league(config, {{opponent_participant(), &opponent}}, kadoka::league::SchedulerOptions{}, limits,
                              Position::startpos());
    assert(run.games.size() == 2);
    assert(run.games[0].record.color != run.games[1].record.color);
    assert(run.registry_text.find(make_obake_nana_participant(config).id.value) != std::string::npos);
    assert(run.totals.games == 2);
    assert(run.totals.illegal_outputs == 0);
    assert(run.totals.day_turns > 0);
    for (const ObakeNanaLeagueGame& game : run.games) {
        assert(game.metadata.at("period") == "2");
        assert(game.metadata.at("initial_phase") == "night");
        assert(game.special_data.find("period=2\ninitial_phase=night\n") == 0);
        assert(!game.record.moves.empty());
        for (const ExcursionRecord& record : game.behavior.records) {
            assert(record.reason != MoveReason::OffPurpose);
        }
    }

    for (const auto& opponents :
         {std::vector<ObakeNanaOpponent>{}, std::vector<ObakeNanaOpponent>{{opponent_participant(), nullptr}}}) {
        bool threw = false;
        try {
            (void)run_obake_nana_league(config, opponents, {}, limits, Position::startpos());
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        assert(threw);
    }
}

} // namespace

/*
{
  "責務": { "main": "試験を順に実行する" },
  "戻り値": { "code": "成功なら 0" }
}
*/
int main() {
    test_history_engine();
    test_league();
    return 0;
}
