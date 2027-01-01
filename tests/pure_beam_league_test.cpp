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
  "責務": { "make_limits": "リーグ試験の対局上限（各手のノード上限 6、最大 12 手）を作る" },
  "戻り値": { "limits": "試験用の対局上限" },
  "副作用": { "なし": "" }
}
*/
kadoka::shogi::runtime::MatchLimits make_limits() {
    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = 6;
    limits.white_search.node_limit = 6;
    limits.max_plies = 12;
    return limits;
}

/*
{
  "責務": { "expect_round_robin_pairs": "総当たりの各組が先後を入れ替えて 2 局ずつ対局したことを確かめる" },
  "引数": { "ids": "参加個体の ID", "games": "対局ログ" },
  "副作用": { "なし": "" },
  "エラー": { "assert": "組の対局数が 2 局でなければ失敗" }
}
*/
void expect_round_robin_pairs(const std::vector<kadoka::best::ParticipantId>& ids,
                              const std::vector<BeamLeagueGameLog>& games) {
    assert(games.size() == ids.size() * (ids.size() - 1));
    for (std::size_t first = 0; first < ids.size(); ++first) {
        for (std::size_t second = first + 1; second < ids.size(); ++second) {
            std::size_t first_black = 0;
            std::size_t second_black = 0;
            for (const BeamLeagueGameLog& game : games) {
                const bool pair_match = (game.black_id == ids[first].value && game.white_id == ids[second].value) ||
                                        (game.black_id == ids[second].value && game.white_id == ids[first].value);
                if (!pair_match) {
                    continue;
                }
                if (game.black_id == ids[first].value) {
                    ++first_black;
                } else {
                    ++second_black;
                }
            }
            // 同じ組は先後を入れ替えて 1 局ずつ（計 2 局）になる
            assert(first_black == 1 && second_black == 1);
        }
    }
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
    const BeamLeagueRun run =
        run_pure_beam_league(entrants, kadoka::league::SchedulerOptions{}, make_limits(), Position::startpos());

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
    expect_throws([&] {
        (void)run_pure_beam_league(entrants, kadoka::league::SchedulerOptions{}, make_limits(), Position::startpos());
    });
}

/*
{
  "責務": { "test_league_different_settings": "探索設定の違う 2 個体のリーグで、ID と hash が別になり、総当たり・不正手 0 になることを確かめる" },
  "処理": [
    "既定設定と width・max_depth を変えた設定の 2 個体を作る",
    "2 個体の ID と search_config_hash が別であることを確かめる",
    "run_pure_beam_league で総当たりし、Registry に両方が登録され、先後を入れ替えて 2 局になることを確かめる"
  ],
  "副作用": { "Engine": "search が呼ばれる" },
  "エラー": { "assert": "検証が外れると失敗する" }
}
*/
void test_league_different_settings() {
    kadoka::beam::PureBeamOptions narrow;
    narrow.width = 2;
    narrow.max_depth = 2;
    PureBeamSearchEngine default_engine;
    PureBeamSearchEngine narrow_engine(narrow);
    const kadoka::best::Participant default_participant = make_pure_beam_participant();
    const kadoka::best::Participant narrow_participant = make_pure_beam_participant(narrow);
    assert(default_participant.id != narrow_participant.id);
    assert(default_participant.search_config_hash != narrow_participant.search_config_hash);

    const std::vector<BeamLeagueEntrant> entrants{{default_participant, &default_engine},
                                                  {narrow_participant, &narrow_engine}};
    const BeamLeagueRun run =
        run_pure_beam_league(entrants, kadoka::league::SchedulerOptions{}, make_limits(), Position::startpos());

    assert(run.registry_text.find(default_participant.id.value) != std::string::npos);
    assert(run.registry_text.find(narrow_participant.id.value) != std::string::npos);
    expect_round_robin_pairs({default_participant.id, narrow_participant.id}, run.games);
    for (const BeamLeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
    }
}

/*
{
  "責務": { "test_league_three_entrants": "3 個体（設定・版番号が違う）の総当たりで、6 局・各組 2 局・不正手 0 になることを確かめる" },
  "処理": [
    "既定設定、設定の違う個体、版番号だけ違う個体の 3 件を作る",
    "run_pure_beam_league で総当たりし、Registry に 3 件が登録されることを確かめる",
    "各組が先後を入れ替えて 2 局ずつ対局し、不正手が 0 であることを確かめる"
  ],
  "副作用": { "Engine": "search が呼ばれる" },
  "エラー": { "assert": "検証が外れると失敗する" }
}
*/
void test_league_three_entrants() {
    kadoka::beam::PureBeamOptions narrow;
    narrow.width = 2;
    narrow.max_depth = 2;
    kadoka::beam::PureBeamOptions shallow;
    shallow.width = 4;
    shallow.max_depth = 1;
    PureBeamSearchEngine first_engine;
    PureBeamSearchEngine second_engine(narrow);
    PureBeamSearchEngine third_engine(shallow);
    const kadoka::best::Participant first_participant = make_pure_beam_participant();
    const kadoka::best::Participant second_participant = make_pure_beam_participant(narrow);
    const kadoka::best::Participant third_participant = make_second_participant(first_participant);
    const std::vector<kadoka::best::ParticipantId> ids{first_participant.id, second_participant.id,
                                                       third_participant.id};
    assert(ids[0] != ids[1] && ids[0] != ids[2] && ids[1] != ids[2]);

    const std::vector<BeamLeagueEntrant> entrants{
        {first_participant, &first_engine}, {second_participant, &second_engine}, {third_participant, &third_engine}};
    const BeamLeagueRun run =
        run_pure_beam_league(entrants, kadoka::league::SchedulerOptions{}, make_limits(), Position::startpos());

    for (const kadoka::best::ParticipantId& id : ids) {
        assert(run.registry_text.find(id.value) != std::string::npos);
    }
    assert(run.games.size() == 6);
    expect_round_robin_pairs(ids, run.games);
    for (const BeamLeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
    }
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
    test_league_different_settings();
    test_league_three_entrants();
    test_league_rejects_single_entrant();
    return 0;
}
