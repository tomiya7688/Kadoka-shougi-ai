#undef NDEBUG
#include "kadoka/tatsumaki/detail_report.hpp"
#include "kadoka/tatsumaki/learning.hpp"
#include "kadoka/tatsumaki/tatsumaki_engine.hpp"
#include "kadoka/usi.hpp"

#include <atomic>
#include <cassert>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::tatsumaki;

namespace {

// {
//   責務: [expect_throws: 処理が例外を投げることを確かめる],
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
//   責務: [play: 平手から USI の手順を指した局面列を作る],
//   引数: [moves: 指し手の列],
//   戻り値: [history: 初期局面を含む局面列]
// }
std::vector<Position> play(const std::vector<std::string>& moves) {
    std::vector<Position> history{Position::startpos()};
    for (const std::string& usi : moves) {
        const auto move = move_from_usi(history.back(), usi);
        assert(move);
        history.push_back(history.back().after_move(*move));
    }
    return history;
}

// {
//   責務: [deviated: 先手が anchor の銀を動かして領域を外れ、また先手番になる手順を返す],
//   戻り値: [moves: 銀 2 枚と角を動かし、anchor 一致が 1/4 になる手順と、その後の 1 手]
// }
std::vector<std::string> deviated() {
    return {"7g7f", "3c3d", "3i4h", "8c8d", "7i6h", "8d8e", "8h7g", "4a3b", "2g2f"};
}

// {
//   責務: [test_policy: 逸脱後の指し手だけを学習し、保存・読み込み・Engine の加点が働くことを確かめる]
// }
void test_policy() {
    const AffinityModel model = default_kamaitachi_anchors();
    const DecidedGame win{GameRecord{"b", "weak", play(deviated())}, Color::Black};
    const DecidedGame draw{GameRecord{"b", "weak", play(deviated())}, std::nullopt};
    BranchPolicy policy;
    const std::size_t added = fit_branch_policy({win, win, draw}, Color::Black, model, {}, policy);
    assert(added == 4 && policy.size() == 2);

    const std::vector<Position> history = play({"7g7f", "3c3d", "3i4h", "8c8d", "7i6h", "8d8e", "8h7g", "4a3b"});
    const std::string key = position_key(history.back());
    assert(policy.value(key, "2g2f") > 0.0 && policy.value(key, "9g9f") == 0.0);

    const BranchPolicy loaded = BranchPolicy::parse(policy.serialize());
    assert(loaded.serialize() == policy.serialize() && loaded.value(key, "2g2f") == policy.value(key, "2g2f"));
    expect_throws([] { (void)BranchPolicy::parse("a\tb\t1\n"); });
    expect_throws([] { (void)BranchPolicy::parse("a\tb\t1\tx\n"); });
    expect_throws([] { (void)BranchPolicy(0); });

    TatsumakiConfig config;
    config.search_depth = 1;
    config.branch_policy = std::make_shared<const BranchPolicy>(loaded);
    const std::atomic<bool> cancel{false};
    const TatsumakiOutcome outcome = run_tatsumaki(history.back(), history, {}, config, cancel);
    bool boosted = false;
    for (const CandidateScore& candidate : outcome.candidates) {
        if (move_to_usi(candidate.move) == "2g2f") {
            boosted = candidate.branch_bonus_cp > 0;
        } else {
            assert(candidate.branch_bonus_cp == 0);
        }
    }
    assert(boosted);
    assert(make_tatsumaki_participant(config).id.value != make_tatsumaki_participant().id.value);
}

// {
//   責務: [test_pure_participants: 3 版の個体が別の ID になり、定義違いを拒否することを確かめる]
// }
void test_pure_participants() {
    TatsumakiConfig territory;
    TatsumakiConfig plain;
    plain.territory_enabled = false;
    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(make_pure_participant(kPureKamaitachiBookId, plain));
    registry.register_participant(make_pure_participant(kPureKamaitachiTerritoryId, territory));
    registry.register_participant(make_pure_participant(kPureKamaitachiSpecializationId, territory));
    expect_throws([&] { (void)make_pure_participant(kPureKamaitachiBookId, territory); });
    expect_throws([&] { (void)make_pure_participant(kPureKamaitachiTerritoryId, territory, "a\tb\t7g7f\n"); });
    expect_throws([&] { (void)make_pure_participant("unknown", territory); });
}

// {
//   責務: [test_detail_report: 領域を保った対局と外れた対局を分けて集計することを確かめる]
// }
void test_detail_report() {
    LeagueGameLog kept;
    kept.black_id = "me";
    kept.white_id = "other";
    kept.result = "black_win";
    kept.history = play({"7g7f", "3c3d"});
    LeagueGameLog exited = kept;
    exited.result = "white_win";
    exited.history = play(deviated());
    const DetailReport report = summarize_games({kept, exited}, "me", default_kamaitachi_anchors(), {});
    assert(report.total.games == 2 && report.total.wins == 1 && report.total.losses == 1);
    assert(report.retained.games == 1 && report.retained.wins == 1);
    assert(report.exited.games == 1 && report.exited.losses == 1 && report.never_entered.games == 0);
    assert(report.recovery_attempts == 1 && report.recovery_successes == 0);
    assert(report.deviation_plies.size() == 1 && report.timelines.size() == 2);
    assert(to_json(report).find("\"adoption_rate\":1.000000") != std::string::npos);
    assert(summarize_games({kept}, "absent", default_kamaitachi_anchors(), {}).total.games == 0);
}

} // namespace

// {
//   責務: [main: 分岐方策・Pure 版・詳細指標の試験を順に実行する],
//   戻り値: [code: すべて通れば 0]
// }
int main() {
    test_policy();
    test_pure_participants();
    test_detail_report();
    return 0;
}
