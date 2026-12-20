#undef NDEBUG
#include "kadoka/beam/beam_league.hpp"
#include "kadoka/beam/pure_beam_engine.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/movegen.hpp"

#include <cassert>
#include <cstdint>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::beam;

namespace {

/*
{
  "責務": { "expect_throws": "関数が例外を投げることを確かめる" },
  "引数": { "action": "試す処理" }
}
*/
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

/*
{
  "責務": { "make_second_participant": "同じ設定の既定個体から、別 ID の 2 個体目を作る（テスト用の版番号 #474）" },
  "引数": { "base": "基準となる個体" },
  "戻り値": { "participant": "model_version だけを変え、ID を再計算した個体" },
  "副作用": { "なし": "" }
}
*/
kadoka::best::Participant make_second_participant(const kadoka::best::Participant& base) {
    kadoka::best::Participant other = base;
    other.model_version = "v2-test"; // テスト用の仮の版番号 #474
    other.id = kadoka::best::participant_id(other);
    return other;
}

/*
{
  "責務": { "test_league_round_robin": "ai_league の計画どおりに 2 個体が総当たりし、対局数・不正手 0・Registry 登録を確かめる" },
  "処理": [
    "既定の pure_beam_search と 2 個体目を作る",
    "短い上限で run_pure_beam_league を呼ぶ",
    "対局数、先後の入れ替え、不正手 0、Registry の登録を確かめる"
  ]
}
*/
void test_league_round_robin() {
    PureBeamSearchEngine first;
    PureBeamSearchEngine second;
    const kadoka::best::Participant first_participant = make_pure_beam_participant();
    const kadoka::best::Participant second_participant = make_second_participant(first_participant);
    assert(first_participant.id != second_participant.id);

    const std::vector<BeamLeagueEntrant> entrants{{first_participant, &first}, {second_participant, &second}};
    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = 6;
    limits.white_search.node_limit = 6;
    limits.max_plies = 12;
    const BeamLeagueRun run =
        run_pure_beam_league(entrants, kadoka::league::SchedulerOptions{}, limits, Position::startpos());

    // Registry に pure_beam_search の個体が登録されている
    assert(run.registry_text.find("pure_beam_search") != std::string::npos);
    assert(run.registry_text.find(first_participant.id.value) != std::string::npos);
    assert(run.registry_text.find(second_participant.id.value) != std::string::npos);

    // 2 個体の総当たりは先後を入れ替えた 2 局になり、両個体が先手を持つ
    assert(run.games.size() == 2);
    std::set<std::string> black_ids;
    for (const BeamLeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
        assert(game.black_id != game.white_id);
        black_ids.insert(game.black_id);
    }
    assert(black_ids.size() == 2);
}

/*
{
  "責務": { "test_league_rejects_single_entrant": "個体が 1 件だけの総当たりを拒否することを確かめる" },
  "処理": [ "1 件だけで run_pure_beam_league を呼び、invalid_argument になることを確かめる" ]
}
*/
void test_league_rejects_single_entrant() {
    PureBeamSearchEngine engine;
    const std::vector<BeamLeagueEntrant> entrants{{make_pure_beam_participant(), &engine}};
    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = 6;
    limits.white_search.node_limit = 6;
    limits.max_plies = 12;
    expect_throws([&] {
        (void)run_pure_beam_league(entrants, kadoka::league::SchedulerOptions{}, limits, Position::startpos());
    });
}

} // namespace

/*
{
  "責務": { "main": "pure_beam_search のリーグ試験を順に実行する" },
  "戻り値": { "code": "全検証成功時 0" }
}
*/
int main() {
    test_league_round_robin();
    test_league_rejects_single_entrant();
    return 0;
}
