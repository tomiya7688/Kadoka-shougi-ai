#include "kadoka/game_ai/chess_adapter.hpp"
#include "kadoka/game_ai/othello_adapter.hpp"
#include "kadoka/game_ai/shogi_adapter.hpp"
#include "kadoka/game_ai/shogi_strategy_engine.hpp"
#include "kadoka/game_ai/tetris_adapter.hpp"

#include <cstdint>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::game_ai;
namespace shogi = kadoka::shogi;

static_assert(GameAdapter<ShogiAdapter>);
static_assert(GameAdapter<OthelloAdapter>);
static_assert(GameAdapter<ChessAdapter>);
static_assert(ChanceGameAdapter<TetrisAdapter>);

/* {
  "責務": "check: 条件が false なら検証を失敗させる",
  "処理": ["1: false なら例外を投げる"],
  "引数": ["condition: 条件", "message: 失敗理由"],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "std::runtime_error"
}
*/
void check(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "FirstStrategy: 合法手の並び順を優先する軽量 Strategy",
  "補足": "評価値は順位の負の値"
}
*/
template <typename G> struct FirstStrategy {
    /* {
      "責務": "rank: 合法手の順に評価値を付ける",
      "処理": ["1: 番号の負の値を付ける"],
      "引数": ["observation: 観測（未使用）", "actions: 合法手", "budget: 上限（未使用）"],
      "戻り値": "順位表",
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    std::vector<ActionScore<typename G::Action>>
    rank(const typename G::Observation&, const std::vector<typename G::Action>& actions, const ComputeBudget&) const {
        std::vector<ActionScore<typename G::Action>> ranked;
        for (std::size_t i = 0; i < actions.size(); ++i)
            ranked.push_back({actions[i], -static_cast<double>(i), std::nullopt});
        return ranked;
    }
};

/* {
  "責務": "RandomStrategy: seed から決まる乱数で順位を付ける軽量 Strategy",
  "フィールド": ["engine: 乱数生成器"]
}
*/
template <typename G> struct RandomStrategy {
    std::mt19937_64 engine{208};

    /* {
      "責務": "rank: 合法手に乱数の評価値を付けて降順に並べる",
      "処理": ["1: 乱数を付ける", "2: 降順に並べる"],
      "引数": ["observation: 観測（未使用）", "actions: 合法手", "budget: 上限（未使用）"],
      "戻り値": "順位表",
      "副作用": "engine が進む",
      "エラー": "なし"
    }
    */
    std::vector<ActionScore<typename G::Action>>
    rank(const typename G::Observation&, const std::vector<typename G::Action>& actions, const ComputeBudget&) {
        std::vector<ActionScore<typename G::Action>> ranked;
        for (const auto& action : actions)
            ranked.push_back({action, static_cast<double>(engine() % 1000000), std::nullopt});
        std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.score > b.score; });
        return ranked;
    }
};

/* {
  "責務": "play: 1 つの Strategy で手数上限まで進め、chance node は seed の乱数で抽選する",
  "処理": ["1: chance node なら事象を適用する", "2: それ以外は select_action の手を適用する"],
  "引数": ["game: Adapter", "state: 開始状態", "strategy: 方式", "max_steps: 上限"],
  "戻り値": "最後の状態",
  "副作用": "strategy の内部状態が進む",
  "エラー": "契約違反は例外"
}
*/
template <typename G, typename S>
typename G::State play(const G& game, typename G::State state, S&& strategy, const int max_steps) {
    std::mt19937_64 chance(205);
    for (int step = 0; step < max_steps && !game.is_terminal(state); ++step) {
        if constexpr (ChanceGameAdapter<G>) {
            const auto outcomes = game.chance_outcomes(state);
            if (!outcomes.empty()) {
                const std::uint64_t total = validate_chance_outcomes(outcomes);
                state = game.apply_chance(state, outcomes[chance() % total].event);
                continue;
            }
        }
        const auto actions = game.legal_actions(state);
        state = game.apply(state, select_action<G>(strategy, game.observe(state, 0), actions, ComputeBudget{}));
    }
    return state;
}

/* {
  "責務": "perft: 指定した深さの末端局面の数を返す",
  "処理": ["1: 深さ 1 は合法手数", "2: それ以外は各手の先を合計する"],
  "引数": ["game: Adapter", "state: 状態", "depth: 深さ（1 以上）"],
  "戻り値": "末端の数",
  "副作用": "なし",
  "エラー": "なし"
}
*/
template <typename G> std::uint64_t perft(const G& game, const typename G::State& state, const int depth) {
    const auto actions = game.legal_actions(state);
    if (depth == 1)
        return actions.size();
    std::uint64_t total = 0;
    for (const auto& action : actions)
        total += perft(game, game.apply(state, action), depth - 1);
    return total;
}

/* {
  "責務": "main: 4 ゲームの Adapter の規則、Strategy の差し替え、StrategyEngine を確かめる",
  "処理": [
    "1: 既知の末端局面数と一致することを確かめる",
    "2: 終局と outcome の代表例を確かめる",
    "3: 2 種類の Strategy で対局を進める",
    "4: ShogiStrategyEngine を Engine として呼ぶ"
  ],
  "引数": [],
  "戻り値": "成功なら 0、失敗なら 1",
  "副作用": "標準出力と標準エラーへ表示する",
  "エラー": "失敗理由を表示して 1 を返す"
}
*/
int main() {
    try {
        const ShogiAdapter shogi_game{};
        const OthelloAdapter othello{};
        const ChessAdapter chess{};
        const TetrisAdapter tetris{};

        check(perft(shogi_game, {}, 3) == 25470, "将棋の深さ 3");
        check(perft(othello, OthelloAdapter::initial_state(), 6) == 8200, "オセロの深さ 6");
        check(perft(chess, ChessAdapter::initial_state(), 4) == 197281, "チェス開始局面の深さ 4");
        check(perft(chess,
                    ChessAdapter::from_fen("r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1"),
                    3) == 97862,
              "チェスのキャスリングとアンパッサンを含む局面の深さ 3");
        check(perft(chess, ChessAdapter::from_fen("8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1"), 4) == 43238,
              "チェスのピンを含む終盤の深さ 4");

        const auto mate = ChessAdapter::from_fen("7k/6Q1/6K1/8/8/8/8/8 b - - 0 1");
        check(chess.is_terminal(mate) && chess.outcome(mate, 0) == 1.0 && chess.outcome(mate, 1) == 0.0,
              "チェスの詰み");
        const auto stale = ChessAdapter::from_fen("7k/5Q2/6K1/8/8/8/8/8 b - - 0 1");
        check(chess.is_terminal(stale) && chess.outcome(stale, 0) == 0.5, "チェスの手詰まり");
        auto repeated = ChessAdapter::initial_state();
        for (int i = 0; i < 2; ++i) {
            for (const ChessAction& action :
                 {ChessAction{6, 21}, ChessAction{62, 45}, ChessAction{21, 6}, ChessAction{45, 62}})
                repeated = chess.apply(repeated, action);
        }
        check(chess.is_terminal(repeated) && chess.outcome(repeated, 1) == 0.5, "チェスの 3 回同形");

        ShogiAdapter::State cycle;
        const auto move = [](int f1, int r1, int f2, int r2) {
            return ShogiAction{shogi::Move{shogi::Square{static_cast<std::uint8_t>(f1), static_cast<std::uint8_t>(r1)},
                                           shogi::Square{static_cast<std::uint8_t>(f2), static_cast<std::uint8_t>(r2)},
                                           shogi::PieceType::None, false}};
        };
        for (int i = 0; i < 3; ++i) {
            for (const ShogiAction& action : {move(2, 8, 3, 8), move(8, 2, 7, 2), move(3, 8, 2, 8), move(7, 2, 8, 2)})
                cycle = shogi_game.apply(cycle, action);
        }
        check(shogi_game.is_terminal(cycle) && shogi_game.outcome(cycle, 0) == 0.5, "将棋の千日手");

        TetrisAdapter::State board;
        board.rows[0] = 0x3F0;
        board.piece = 0;
        const auto cleared = tetris.apply(board, {1, 0});
        check(cleared.lines == 1 && cleared.rows[0] == 0, "テトリスの行消去");

        const auto end = play(othello, OthelloAdapter::initial_state(), FirstStrategy<OthelloAdapter>{}, 200);
        check(othello.is_terminal(end) && othello.outcome(end, 0) + othello.outcome(end, 1) == 1.0, "オセロの終局");
        const auto other = play(othello, OthelloAdapter::initial_state(), RandomStrategy<OthelloAdapter>{}, 200);
        check(othello.is_terminal(other), "オセロの差し替え");
        const auto tetris_first = play(tetris, {}, FirstStrategy<TetrisAdapter>{}, 2000);
        const auto tetris_random = play(tetris, {}, RandomStrategy<TetrisAdapter>{}, 2000);
        check(tetris.is_terminal(tetris_first) && tetris.is_terminal(tetris_random), "テトリスの 2 方式");
        play(chess, ChessAdapter::initial_state(), FirstStrategy<ChessAdapter>{}, 40);
        play(chess, ChessAdapter::initial_state(), RandomStrategy<ChessAdapter>{}, 40);
        play(shogi_game, {}, FirstStrategy<ShogiAdapter>{}, 40);
        play(shogi_game, {}, RandomStrategy<ShogiAdapter>{}, 40);

        FirstStrategy<ShogiAdapter> first;
        ShogiStrategyEngine engine(first, "first");
        shogi::Engine& base = engine;
        const shogi::Position start = shogi::Position::startpos();
        const auto result = base.search(start, shogi::SearchLimits{});
        check(result.action == shogi::EngineAction::Move &&
                  ShogiAction{result.best_move} == shogi_game.legal_actions({}).front(),
              "StrategyEngine の手");
        const shogi::SearchRequest repeated_request{cycle.history.back(), {}, {cycle.history}};
        check(base.search(repeated_request).action == shogi::EngineAction::Resign, "終局した履歴では手を返さない");
        bool rejected = false;
        try {
            static_cast<void>(
                base.search(shogi::SearchRequest{start.after_move(result.best_move), {}, {cycle.history}}));
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "履歴の末尾の不一致を拒否する");
    } catch (const std::exception& error) {
        std::cerr << "失敗: " << error.what() << '\n';
        return 1;
    }
    std::cout << "game_ai_adapters_test: ok\n";
    return 0;
}
