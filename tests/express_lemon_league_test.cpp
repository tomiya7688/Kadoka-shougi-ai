#include "kadoka/express_lemon/express_lemon_league.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

/* {
  "責務": ["expect: 失敗した契約検証を例外としてテスト失敗へ変換する"],
  "引数": ["condition: 成立を期待する条件", "message: 失敗理由"],
  "戻り値": ["なし"],
  "副作用": ["条件が偽なら例外を投げる"],
  "エラー": ["std::runtime_error: 条件が偽"]
} */
void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": ["expect_throws: 例外が投げられることを確かめる"],
  "引数": ["action: 例外を期待する処理"],
  "戻り値": ["なし"],
  "副作用": ["処理を1回実行する"],
  "エラー": ["std::runtime_error: 例外が投げられなかった"]
} */
void expect_throws(const std::function<void()>& action) {
    bool thrown = false;
    try {
        action();
    } catch (const std::exception&) {
        thrown = true;
    }
    expect(thrown, "expected an exception");
}

/* {
  "責務": ["short_limits: 試験用の短い対局上限を作る（Issue #343）"],
  "戻り値": ["limits: 両者 node 上限 6、最大 12 手（試験の予算。実局面の値は未定）"],
  "副作用": ["なし"],
  "エラー": ["なし"]
} */
kadoka::shogi::runtime::MatchLimits short_limits() {
    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = 6; // 試験用の予算（Issue #343）
    limits.white_search.node_limit = 6; // 試験用の予算（Issue #343）
    limits.max_plies = 12;              // 試験用の手数上限（Issue #343）
    return limits;
}

/* {
  "責務": ["small_options: 試験用に探索を浅くした特急レモン号の設定を作る（Issue #343）"],
  "引数": ["mode: 選択方式", "seed: 設定の seed"],
  "戻り値": ["options: minimax 深さ 1 の設定"],
  "副作用": ["なし"],
  "エラー": ["なし"]
} */
kadoka::express_lemon::ExpressOptions small_options(kadoka::express_lemon::ExpressMode mode, std::uint64_t seed) {
    kadoka::express_lemon::ExpressOptions options;
    options.mode = mode;
    options.seed = seed;
    options.minimax_depth = 1;       // 試験用の探索の深さ（Issue #343）
    options.mate_attacker_moves = 2; // 試験用の詰み探索の攻め手数（Issue #343）
    return options;
}

/* {
  "責務": ["test_registry_registration: Registry への登録、ID の安定、重複登録の拒否を確かめる"],
  "処理": ["1: 登録して ID を検索する", "2: 同じ設定の ID が一致する", "3: 方式を変えると ID が変わる", "4: 同じ個体の再登録が例外になる"],
  "引数": ["なし"],
  "戻り値": ["なし"],
  "副作用": ["なし"],
  "エラー": ["契約が破れた時は std::runtime_error"]
} */
void test_registry_registration() {
    using kadoka::express_lemon::ExpressMode;
    kadoka::best::ParticipantRegistry registry;
    const kadoka::best::Participant registered =
        kadoka::express_lemon::register_express_lemon_participant(registry, small_options(ExpressMode::Express, 0));
    expect(registered.family == "express_lemon_v1", "family must be the registry id");
    expect(registry.find(registered.id) != nullptr, "registered participant must be found");
    expect(kadoka::express_lemon::make_express_lemon_participant(small_options(ExpressMode::Express, 0)).id ==
               registered.id,
           "same options must give the same id");
    const kadoka::best::Participant other =
        kadoka::express_lemon::make_express_lemon_participant(small_options(ExpressMode::NoSpeedControl, 0));
    expect(!(other.id == registered.id), "a different mode must give a different id");
    expect(kadoka::best::validate_participant(registered).empty(), "participant must be valid");
    expect_throws([&] {
        (void)kadoka::express_lemon::register_express_lemon_participant(registry,
                                                                        small_options(ExpressMode::Express, 0));
    });
}

/* {
  "責務": ["test_league_harness: ai_league の計画どおりに 2 個体が対局し、不正手が 0 であることを確かめる"],
  "処理": ["1: 2 個体を登録して往復 2 局を対局する", "2: ログと不正手 0 を確かめる", "3: 個体が 1 件なら拒否する", "4: Engine が空なら拒否する"],
  "引数": ["なし"],
  "戻り値": ["なし"],
  "副作用": ["Engine の search が呼ばれる"],
  "エラー": ["契約が破れた時は std::runtime_error"]
} */
void test_league_harness() {
    using kadoka::express_lemon::ExpressLeagueEntrant;
    using kadoka::express_lemon::ExpressMode;
    kadoka::express_lemon::ExpressLemonEngine first(small_options(ExpressMode::Express, 0));
    kadoka::express_lemon::ExpressLemonEngine second(small_options(ExpressMode::NoSpeedControl, 0));
    const std::vector<ExpressLeagueEntrant> entrants{
        {kadoka::express_lemon::make_express_lemon_participant(small_options(ExpressMode::Express, 0)), &first},
        {kadoka::express_lemon::make_express_lemon_participant(small_options(ExpressMode::NoSpeedControl, 0)),
         &second}};
    const kadoka::express_lemon::ExpressLeagueRun run = kadoka::express_lemon::run_express_lemon_league(
        entrants, kadoka::league::SchedulerOptions{}, short_limits(), kadoka::shogi::Position::startpos());
    expect(run.games.size() == 2, "round robin of two must give two games");
    expect(run.registry_text.find("express_lemon_v1") != std::string::npos, "registry text must list the entrant");
    for (const auto& game : run.games) {
        expect(game.black_illegal == 0 && game.white_illegal == 0, "illegal outputs must be zero");
        expect(game.plies > 0, "a game must have moves");
    }
    expect_throws([&] {
        (void)kadoka::express_lemon::run_express_lemon_league({entrants.front()}, {}, short_limits(),
                                                              kadoka::shogi::Position::startpos());
    });
    expect_throws([&] {
        (void)kadoka::express_lemon::run_express_lemon_league(
            {{entrants.front().participant, nullptr}, entrants.back()}, {}, short_limits(),
            kadoka::shogi::Position::startpos());
    });
}

/* {
  "責務": ["test_fixed_seed_league_reproducible: 固定 seed の対局は同じ結果と手数になることを確かめる"],
  "処理": ["1: 同じ条件で2回対局する", "2: 結果・手数・ID が一致することを確かめる"],
  "引数": ["なし"],
  "戻り値": ["なし"],
  "副作用": ["Engine の search が呼ばれる"],
  "エラー": ["契約が破れた時は std::runtime_error"]
} */
void test_fixed_seed_league_reproducible() {
    using kadoka::express_lemon::ExpressLeagueEntrant;
    using kadoka::express_lemon::ExpressMode;
    auto play = []() {
        kadoka::express_lemon::ExpressLemonEngine first(small_options(ExpressMode::Express, 3));
        kadoka::express_lemon::ExpressLemonEngine second(small_options(ExpressMode::SafeExpress, 3));
        const std::vector<ExpressLeagueEntrant> entrants{
            {kadoka::express_lemon::make_express_lemon_participant(small_options(ExpressMode::Express, 3)), &first},
            {kadoka::express_lemon::make_express_lemon_participant(small_options(ExpressMode::SafeExpress, 3)),
             &second}};
        return kadoka::express_lemon::run_express_lemon_league(entrants, kadoka::league::SchedulerOptions{},
                                                               short_limits(), kadoka::shogi::Position::startpos());
    };
    const kadoka::express_lemon::ExpressLeagueRun left = play();
    const kadoka::express_lemon::ExpressLeagueRun right = play();
    expect(left.registry_text == right.registry_text, "registry text must be reproducible");
    expect(left.games.size() == right.games.size(), "game count must be reproducible");
    for (std::size_t index = 0; index < left.games.size(); ++index) {
        expect(left.games[index].result == right.games[index].result, "result must be reproducible");
        expect(left.games[index].plies == right.games[index].plies, "plies must be reproducible");
    }
}

} // namespace

/* {
  "責務": ["main: 特急レモン号の Registry 登録とリーグ対局の試験を順に実行する"],
  "処理": ["1: Registry の登録を試験する", "2: リーグ対局を試験する", "3: 固定 seed の再現を試験する"],
  "引数": ["なし"],
  "戻り値": ["終了コード: 成功は 0、失敗は 1"],
  "副作用": ["標準出力・標準エラーへ結果を出す"],
  "エラー": ["試験の失敗は標準エラーへ出して 1 を返す"]
} */
int main() {
    try {
        test_registry_registration();
        test_league_harness();
        test_fixed_seed_league_reproducible();
    } catch (const std::exception& error) {
        std::cerr << "express_lemon_league test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "express_lemon_league tests passed\n";
    return 0;
}
