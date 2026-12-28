/* {
  "責務": {"search_family_algorithms_test": "4つの探索ファミリの反復関数を、小さなゲームで検証する（#210）"},
  "依存": ["kadoka_shogi_search_family"]
}
*/

#include "kadoka/search_family/search_algorithms.hpp"

#include <chrono>
#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace family = kadoka::search_family;
using family::SearchFamily;

/* {
  "責務": {"require": "条件が偽なら失敗理由を例外にする"},
  "処理": ["1: 条件を確かめる"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "期待条件が偽"}
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {"Nim": "1〜3個ずつ取り、最後の1個を取った側が勝つ2人ゲーム（State は残り個数）"},
  "フィールド": {"alternates": "true"}
}
*/
struct Nim {
    using State = int;
    using Move = int;
    static constexpr bool alternates = true;

    /* {
      "責務": {"legal_moves": "取れる個数を返す"},
      "処理": ["1: 残り以下の1〜3を並べる"],
      "引数": {"state": "残り個数"},
      "戻り値": {"moves": "取れる個数"},
      "副作用": "なし",
      "エラー": {}
    }
    */
    std::vector<int> legal_moves(const int state) const {
        std::vector<int> moves;
        for (int take = 1; take <= 3 && take <= state; ++take)
            moves.push_back(take);
        return moves;
    }

    /* {
      "責務": {"apply": "取った後の残り個数を返す"},
      "処理": ["1: 引く"],
      "引数": {"state": "残り個数", "move": "取る個数"},
      "戻り値": {"next": "残り個数"},
      "副作用": "なし",
      "エラー": {}
    }
    */
    int apply(const int state, const int move) const {
        return state - move;
    }

    /* {
      "責務": {"evaluate": "途中の局面は互角とする"},
      "処理": ["1: 0を返す"],
      "引数": {"state": "残り個数"},
      "戻り値": {"value": "0"},
      "副作用": "なし",
      "エラー": {}
    }
    */
    double evaluate(const int) const {
        return 0;
    }

    /* {
      "責務": {"terminal_value": "残り0は手番側の負け"},
      "処理": ["1: -1000を返す"],
      "引数": {"state": "残り個数"},
      "戻り値": {"value": "-1000"},
      "副作用": "なし",
      "エラー": {}
    }
    */
    double terminal_value(const int) const {
        return -1000;
    }
};

/* {
  "責務": {"Gamble": "1人の偶然ゲーム。手0は確定で40点、手1は半々で0点か100点（期待値50）"},
  "フィールド": {"alternates": "false", "State": "0 は開始、1 は偶然の局面、それ以外は得点+10"}
}
*/
struct Gamble {
    using State = int;
    using Move = int;
    static constexpr bool alternates = false;

    /* {
      "責務": {"legal_moves": "開始局面だけに2つの手がある"},
      "処理": ["1: 局面が0なら手を返す"],
      "引数": {"state": "局面"},
      "戻り値": {"moves": "手"},
      "副作用": "なし",
      "エラー": {}
    }
    */
    std::vector<int> legal_moves(const int state) const {
        return state == 0 ? std::vector<int>{0, 1} : std::vector<int>{};
    }

    /* {
      "責務": {"apply": "手0は40点の終局、手1は偶然の局面にする"},
      "処理": ["1: 手で分ける"],
      "引数": {"state": "局面", "move": "手"},
      "戻り値": {"next": "局面"},
      "副作用": "なし",
      "エラー": {}
    }
    */
    int apply(const int, const int move) const {
        return move == 0 ? 50 : 1;
    }

    /* {
      "責務": {"chance_outcomes": "偶然の局面の結果を返す"},
      "処理": ["1: 局面が1なら半々の2結果を返す"],
      "引数": {"state": "局面"},
      "戻り値": {"outcomes": "（確率, 局面）"},
      "副作用": "なし",
      "エラー": {}
    }
    */
    std::vector<std::pair<double, int>> chance_outcomes(const int state) const {
        if (state != 1)
            return {};
        return {{0.5, 10}, {0.5, 110}};
    }

    /* {
      "責務": {"evaluate": "得点を返す"},
      "処理": ["1: 局面から10を引く"],
      "引数": {"state": "局面"},
      "戻り値": {"value": "得点"},
      "副作用": "なし",
      "エラー": {}
    }
    */
    double evaluate(const int state) const {
        return state - 10;
    }

    /* {
      "責務": {"terminal_value": "終局の得点を返す"},
      "処理": ["1: evaluate と同じ値を返す"],
      "引数": {"state": "局面"},
      "戻り値": {"value": "得点"},
      "副作用": "なし",
      "エラー": {}
    }
    */
    double terminal_value(const int state) const {
        return evaluate(state);
    }
};

static_assert(family::SearchGame<Nim> && !family::ChanceGame<Nim>);
static_assert(family::ChanceGame<Gamble>);

/* {
  "責務": {"decide": "反復関数を FamilyStrategy に載せて1手を決める"},
  "処理": ["1: 予算と深さ上限の設定を作る", "2: 合法手を渡して decide する"],
  "引数": {"game": "ゲーム", "kind": "ファミリ", "iterate": "反復関数", "state": "局面", "budget": "ノード予算"},
  "戻り値": {"decision": "決定結果"},
  "副作用": "なし",
  "エラー": {}
}
*/
template <class Game>
kadoka::ai_technique::Decision<int> decide(const Game& game, const SearchFamily kind,
                                           const family::IterationFunction<int, int>& iterate, const int state,
                                           const std::uint64_t budget) {
    family::FamilyConfig config;
    config.family = kind;
    config.max_nodes = budget;
    config.max_depth = 12;
    family::FamilyStrategy<int, int> strategy(kind, config, "1", iterate);
    const std::vector<int> moves = game.legal_moves(state);
    return strategy.decide({state, moves, {}, 0});
}

/* {
  "責務": {"test_two_player": "Nim の必勝手（残りを4の倍数にする）を各ファミリが選び、予算を守ることを確かめる"},
  "処理": ["1: 残り7と6で4ファミリを呼ぶ", "2: 手とノード数を確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致"}
}
*/
void test_two_player() {
    const Nim game;
    for (const int state : {6, 7}) {
        const int winning = state % 4;
        const auto alpha_beta =
            decide(game, SearchFamily::AlphaBeta, family::make_alpha_beta_iteration(game), state, 100000);
        const auto expectimax =
            decide(game, SearchFamily::Expectimax, family::make_expectimax_iteration(game), state, 100000);
        const auto mcts = decide(game, SearchFamily::Mcts, family::make_mcts_iteration(game), state, 20000);
        const auto beam =
            decide(game, SearchFamily::Beam, family::make_beam_iteration(game, {.beam_width = 1000}), state, 100000);
        require(alpha_beta.move == winning, "alpha-beta must find the winning move");
        require(expectimax.move == winning, "expectimax must find the winning move");
        require(mcts.move == winning, "mcts must find the winning move");
        require(beam.move == winning, "wide beam must find the winning move");
        require(alpha_beta.nodes <= expectimax.nodes, "pruning must not use more nodes than full width");
        require(mcts.nodes <= 20000 && beam.nodes <= 100000, "node budget");
    }
}

/* {
  "責務": {"test_chance": "偶然の分岐の期待値で手を選ぶことを確かめる"},
  "処理": ["1: Expectimax と MCTS が期待値の高い手1を選ぶ", "2: Expectimax の評価が50になる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致"}
}
*/
void test_chance() {
    const Gamble game;
    const auto expectimax = decide(game, SearchFamily::Expectimax, family::make_expectimax_iteration(game), 0, 1000);
    require(expectimax.move == 1 && expectimax.score == 50.0, "expectimax value");
    const auto mcts =
        decide(game, SearchFamily::Mcts, family::make_mcts_iteration(game, {.value_scale = 1000.0}), 0, 500);
    require(mcts.move == 1, "mcts must prefer the higher expectation");
}

/* {
  "責務": {"test_budget_and_reuse": "極小の予算・再利用・信頼度・時間の上限・不正な調整値を確かめる"},
  "処理": [
    "1: 予算1でも合法手を返す",
    "2: 同じ Strategy を2回呼んで同じ結果になる",
    "3: 同じ最善手が続くと信頼度が上がる",
    "4: 大きい予算でも time_limit で打ち切る",
    "5: beam_width 0 と value_scale 0 を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"runtime_error": "不一致"}
}
*/
void test_budget_and_reuse() {
    const Nim game;
    for (const auto& [kind, iterate] : std::vector<std::pair<SearchFamily, family::IterationFunction<int, int>>>{
             {SearchFamily::AlphaBeta, family::make_alpha_beta_iteration(game)},
             {SearchFamily::Mcts, family::make_mcts_iteration(game)},
             {SearchFamily::Expectimax, family::make_expectimax_iteration(game)},
             {SearchFamily::Beam, family::make_beam_iteration(game)}}) {
        const auto tiny = decide(game, kind, iterate, 7, 1);
        require(tiny.nodes == 1 && tiny.move >= 1 && tiny.move <= 3, "budget of one node");
        const auto first = decide(game, kind, iterate, 7, 200);
        const auto second = decide(game, kind, iterate, 7, 200);
        require(first.move == second.move && first.nodes == second.nodes, "strategy must be reusable");
        require(first.nodes <= 200, "node budget");
    }

    family::StabilityConfidence<int> stability;
    require(stability.update(1) == 0.0 && stability.update(1) == 0.5, "stable best move");
    require(stability.update(2) == 0.0, "changed best move");

    family::FamilyConfig config;
    config.family = SearchFamily::Expectimax;
    config.max_nodes = 1'000'000'000;
    family::FamilyStrategy<int, int> strategy(SearchFamily::Expectimax, config, "1",
                                              family::make_expectimax_iteration(game));
    const std::vector<int> moves = game.legal_moves(60);
    const int state = 60;
    kadoka::ai_technique::DecisionLimits limits;
    limits.time_limit = std::chrono::milliseconds(20);
    const auto timed = strategy.decide({state, moves, limits, 0});
    require(timed.info.find("time_limit_reached") != std::string::npos, "time limit inside an iteration");
    require(timed.nodes < 1'000'000'000, "time limit must stop before the node budget");

    for (const auto& invalid : {family::SearchOptions{.beam_width = 0}, family::SearchOptions{.value_scale = 0.0}}) {
        bool thrown = false;
        try {
            if (invalid.beam_width == 0)
                (void)family::make_beam_iteration(game, invalid);
            else
                (void)family::make_mcts_iteration(game, invalid);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        require(thrown, "invalid options must be rejected");
    }
}

} // namespace

/* {
  "責務": {"main": "試験を順に実行する"},
  "処理": ["1: 各試験を呼び、失敗は1を返す"],
  "引数": {},
  "戻り値": {"code": "成功は0"},
  "副作用": "標準出力へ書く",
  "エラー": {}
}
*/
int main() {
    try {
        test_two_player();
        test_chance();
        test_budget_and_reuse();
    } catch (const std::exception& error) {
        std::cerr << "search_family_algorithms_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "search_family_algorithms_test passed\n";
    return 0;
}
