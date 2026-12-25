#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/skill_check/skill_check_engine.hpp"
#include "kadoka/skill_check/skill_check_league.hpp"

#include <cassert>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::skill_check;

namespace {

// {
//   責務: [expect_throws: 関数が例外を投げることを確かめる],
//   引数: [action: 試す処理]
// }
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    assert(rejected);
}

// {
//   責務: [short_limits: 試験用の短い対局上限を作る],
//   戻り値: [limits: 両者 node 上限 6、最大 12 手]
// }
runtime::MatchLimits short_limits() {
    runtime::MatchLimits limits;
    limits.black_search.node_limit = 6;
    limits.white_search.node_limit = 6;
    limits.max_plies = 12;
    return limits;
}

// {
//   責務: [test_registry_registration: Registry への登録、ID の安定、設定変更での ID 変化、重複と未知の名前の拒否を確かめる],
//   処理: [1: v1 を登録して ID を検索 2: 同じ設定の ID が一致する 3: seed を変えると ID が変わる 4: 重複登録と未知の名前が例外]
// }
void test_registry_registration() {
    kadoka::best::ParticipantRegistry registry;
    const SkillCheckReasonerConfig config = make_reasoner_config(kReferenceSkillCheckReasonerV1, 1);
    const kadoka::best::Participant registered =
        register_skill_check_participant(registry, kReferenceSkillCheckReasonerV1, config);
    assert(registered.family == "pure_skill_check_reasoner_v1");
    assert(registered.model_id == "pure_skill_check_reasoner_v1");
    assert(registered.id.value.rfind("sha256:", 0) == 0);
    assert(registry.find(registered.id) != nullptr);
    assert(make_skill_check_participant(kReferenceSkillCheckReasonerV1, config).id == registered.id);
    assert(kadoka::best::validate_participant(registered).empty());

    const SkillCheckReasonerConfig other = make_reasoner_config(kReferenceSkillCheckReasonerV1, 7);
    const kadoka::best::Participant different = make_skill_check_participant(kReferenceSkillCheckReasonerV1, other);
    assert(different.search_config_hash != registered.search_config_hash);
    assert(!(different.id == registered.id));

    expect_throws([&] { (void)register_skill_check_participant(registry, kReferenceSkillCheckReasonerV1, config); });
    expect_throws([&] { (void)make_skill_check_participant("unknown_reasoner", config); });
}

// {
//   責務: [same_move: 2 つの手が同じ指し手かを from・to・駒打ち・成りで比べる],
//   引数: [left: 比べる手の片方] [right: 比べる手のもう片方],
//   戻り値: [same: 同じ指し手なら true]
// }
bool same_move(const Move& left, const Move& right) {
    return left.from == right.from && left.to == right.to && left.drop_piece == right.drop_piece &&
           left.promote == right.promote;
}

// {
//   責務: [test_single_move_thought_path: 1 手の探索で合法手が選ばれ、思考経路と停止理由が記録されることを確かめる],
//   処理: [1: 開始局面で 1 手探索 2: 選んだ手が合法手の一つであることを確かめる 3: 思考経路と停止理由が空でないことを確かめる]
// }
void test_single_move_thought_path() {
    SkillCheckReasoner reasoner(make_reasoner_config(kReferenceSkillCheckReasonerV1, 1));
    const Position start = Position::startpos();
    const SearchResult found = reasoner.search(start, SearchLimits{});
    bool legal = false;
    for (const Move& candidate : generate_legal_moves(start)) {
        legal = legal || same_move(candidate, found.best_move);
    }
    assert(legal);
    assert(!reasoner.last_report().thought_path.empty());
    assert(!reasoner.last_report().stop_reason.empty());
}

// {
//   責務: [test_league_harness: ai_league の計画どおりに 2 個体が対局し、不正手が 0 であることを確かめる],
//   処理: [1: seed の違う 2 個体を登録 2: 往復 2 局を短い上限で対局 3: ログと不正手 0 を確かめる 4: 個体が 1 件なら拒否する]
// }
void test_league_harness() {
    SkillCheckReasoner first(make_reasoner_config(kReferenceSkillCheckReasonerV1, 1));
    SkillCheckReasoner second(make_reasoner_config(kReferenceSkillCheckReasonerV1, 7));
    const std::vector<SkillCheckLeagueEntrant> entrants{
        {make_skill_check_participant(kReferenceSkillCheckReasonerV1,
                                      make_reasoner_config(kReferenceSkillCheckReasonerV1, 1)),
         &first},
        {make_skill_check_participant(kReferenceSkillCheckReasonerV1,
                                      make_reasoner_config(kReferenceSkillCheckReasonerV1, 7)),
         &second}};
    const SkillCheckLeagueRun run =
        run_skill_check_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    assert(run.games.size() == 2);
    assert(run.registry_text.find("pure_skill_check_reasoner_v1") != std::string::npos);
    for (const SkillCheckLeagueGameLog& game : run.games) {
        assert(game.black_illegal == 0 && game.white_illegal == 0);
        assert(game.plies > 0);
    }
    expect_throws([&] {
        (void)run_skill_check_league({entrants.front()}, kadoka::league::SchedulerOptions{}, short_limits(),
                                     Position::startpos());
    });
}

// {
//   責務: [test_fixed_seed_league_reproducible: 固定 seed の対局は同じ結果と手数になることを確かめる],
//   処理: [1: 同じ設定で同じ計画を 2 回対局する 2: 結果・手数・不正手が一致することを確かめる]
// }
void test_fixed_seed_league_reproducible() {
    SkillCheckReasoner first(make_reasoner_config(kReferenceSkillCheckReasonerV1, 1));
    SkillCheckReasoner second(make_reasoner_config(kReferenceSkillCheckReasonerV1, 7));
    const std::vector<SkillCheckLeagueEntrant> entrants{
        {make_skill_check_participant(kReferenceSkillCheckReasonerV1,
                                      make_reasoner_config(kReferenceSkillCheckReasonerV1, 1)),
         &first},
        {make_skill_check_participant(kReferenceSkillCheckReasonerV1,
                                      make_reasoner_config(kReferenceSkillCheckReasonerV1, 7)),
         &second}};
    const SkillCheckLeagueRun a =
        run_skill_check_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    const SkillCheckLeagueRun b =
        run_skill_check_league(entrants, kadoka::league::SchedulerOptions{}, short_limits(), Position::startpos());
    assert(a.games.size() == b.games.size());
    for (std::size_t index = 0; index < a.games.size(); ++index) {
        assert(a.games[index].result == b.games[index].result);
        assert(a.games[index].plies == b.games[index].plies);
        assert(a.games[index].black_illegal == b.games[index].black_illegal);
        assert(a.games[index].white_illegal == b.games[index].white_illegal);
    }
}

} // namespace

int main() {
    test_registry_registration();
    test_single_move_thought_path();
    test_league_harness();
    test_fixed_seed_league_reproducible();
    return 0;
}
