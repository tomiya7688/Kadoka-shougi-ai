// 同じ軽量手法を将棋とオセロの Adapter で動かす試験（Issue #205）。
// Adapter は試験内に置き、盤面の型を共通ヘッダへ持ち込まない。

#include "kadoka/ai_technique/baselines.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"

#include <array>
#include <cstdlib>
#include <iostream>
#include <vector>

namespace {

using namespace kadoka::ai_technique;
namespace shogi = kadoka::shogi;

/*
{
  "責務": { "require": "条件が偽なら理由を出して試験を失敗終了する" },
  "引数": { "condition": "確かめる条件", "message": "失敗の理由" },
  "戻り値": {}
}
*/
void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

/*
{
  "責務": { "ShogiAction": "比較できる将棋の指し手" },
  "フィールド": { "move": "core の指し手" }
}
*/
struct ShogiAction {
    shogi::Move move{};

    /*
    {
      "責務": { "operator==": "移動元、移動先、打つ駒、成りが同じかを判定する" },
      "引数": { "a": "指し手", "b": "指し手" },
      "戻り値": { "equal": "同じなら true" }
    }
    */
    friend bool operator==(const ShogiAction& a, const ShogiAction& b) {
        return a.move.from == b.move.from && a.move.to == b.move.to && a.move.drop_piece == b.move.drop_piece &&
               a.move.promote == b.move.promote;
    }
};

/*
{
  "責務": { "ShogiAdapter": "将棋 core を GameAdapterLike の形で公開する" },
  "補足": ["履歴を持たないため、千日手などの裁定は扱わない（#205 の試験の範囲）"]
}
*/
struct ShogiAdapter {
    using State = shogi::Position;
    using Action = ShogiAction;

    /*
    {
      "責務": { "legal_actions": "合法手を列挙する" },
      "引数": { "state": "局面" },
      "戻り値": { "actions": "合法手の列" }
    }
    */
    std::vector<Action> legal_actions(const State& state) const {
        std::vector<Action> actions;
        for (const auto& move : shogi::generate_legal_moves(state)) {
            actions.push_back({move});
        }
        return actions;
    }

    /*
    {
      "責務": { "apply": "指し手を適用した局面を返す" },
      "引数": { "state": "局面", "action": "指し手" },
      "戻り値": { "next": "後継局面" }
    }
    */
    State apply(const State& state, const Action& action) const {
        return state.after_move(action.move);
    }

    /*
    {
      "責務": { "is_terminal": "合法手が無いかを返す" },
      "引数": { "state": "局面" },
      "戻り値": { "terminal": "合法手が無ければ true" }
    }
    */
    bool is_terminal(const State& state) const {
        return shogi::generate_legal_moves(state).empty();
    }

    /*
    {
      "責務": { "outcome": "終局局面の結果を返す（合法手の無い側の負け）" },
      "引数": { "state": "終局局面", "viewer": "視点の席" },
      "戻り値": { "value": "勝ちなら 1、負けなら 0" }
    }
    */
    double outcome(const State& state, std::uint32_t viewer) const {
        return viewer == side_to_move(state) ? 0.0 : 1.0;
    }

    /*
    {
      "責務": { "side_to_move": "手番の席を返す" },
      "引数": { "state": "局面" },
      "戻り値": { "seat": "先手は 0、後手は 1" }
    }
    */
    std::uint32_t side_to_move(const State& state) const {
        return static_cast<std::uint32_t>(state.side_to_move());
    }

    /*
    {
      "責務": { "evaluate": "盤上と持ち駒の駒価値の差を返す" },
      "引数": { "state": "局面", "viewer": "視点の席" },
      "戻り値": { "value": "viewer の駒価値の合計から相手の合計を引いた値" },
      "補足": ["駒価値は試験用の値（#205 仮）"]
    }
    */
    double evaluate(const State& state, std::uint32_t viewer) const {
        // PieceType の順（None, 歩, 香, 桂, 銀, 金, 角, 飛, 玉, と, 成香, 成桂, 成銀, 馬, 龍）。
        constexpr std::array<double, 15> values{0, 1, 3, 3, 5, 6, 8, 10, 0, 6, 6, 6, 6, 10, 12};
        double total = 0.0;
        for (const auto& piece : state.board()) {
            if (!piece.empty()) {
                const double value = values[static_cast<std::size_t>(piece.type)];
                total += static_cast<std::uint32_t>(piece.color) == viewer ? value : -value;
            }
        }
        for (std::size_t i = 0; i < 7; ++i) {
            const double difference =
                static_cast<double>(state.hands().black[i]) - static_cast<double>(state.hands().white[i]);
            total += (viewer == 0U ? difference : -difference) * values[i + 1];
        }
        return total;
    }
};

/*
{
  "責務": { "OthelloState": "オセロの局面" },
  "フィールド": { "cells": "0 は空、1 は黒、2 は白", "side": "手番の席（0 は黒）" }
}
*/
struct OthelloState {
    std::array<int, 64> cells{};
    std::uint32_t side{0};
};

/*
{
  "責務": { "OthelloAdapter": "8x8 オセロの規則を GameAdapterLike の形で実装する（試験用）" },
  "補足": ["手は 0..63 のマス。打てない時はパス（kPass）だけが合法手"]
}
*/
struct OthelloAdapter {
    using State = OthelloState;
    using Action = int;
    static constexpr Action kPass = 64;

    /*
    {
      "責務": { "initial": "初期配置を返す" },
      "引数": {},
      "戻り値": { "state": "黒番の初期局面" }
    }
    */
    static State initial() {
        State state;
        state.cells[27] = state.cells[36] = 2;
        state.cells[28] = state.cells[35] = 1;
        return state;
    }

    /*
    {
      "責務": { "flips": "指定のマスに打つと裏返る石を返す" },
      "引数": { "state": "局面", "cell": "打つマス" },
      "戻り値": { "cells": "裏返るマスの列。空なら非合法" }
    }
    */
    static std::vector<int> flips(const State& state, int cell) {
        std::vector<int> result;
        if (state.cells[cell] != 0) {
            return result;
        }
        const int own = static_cast<int>(state.side) + 1;
        for (int dr = -1; dr <= 1; ++dr) {
            for (int df = -1; df <= 1; ++df) {
                std::vector<int> line;
                int row = cell / 8 + dr;
                int file = cell % 8 + df;
                while ((dr != 0 || df != 0) && row >= 0 && row < 8 && file >= 0 && file < 8) {
                    const int value = state.cells[row * 8 + file];
                    if (value == own) {
                        result.insert(result.end(), line.begin(), line.end());
                        break;
                    }
                    if (value == 0) {
                        break;
                    }
                    line.push_back(row * 8 + file);
                    row += dr;
                    file += df;
                }
            }
        }
        return result;
    }

    /*
    {
      "責務": { "placements": "手番側が石を打てるマスを返す" },
      "引数": { "state": "局面" },
      "戻り値": { "actions": "打てるマスの列" }
    }
    */
    static std::vector<Action> placements(const State& state) {
        std::vector<Action> actions;
        for (int cell = 0; cell < 64; ++cell) {
            if (!flips(state, cell).empty()) {
                actions.push_back(cell);
            }
        }
        return actions;
    }

    /*
    {
      "責務": { "legal_actions": "合法手を返す。打てなければパス" },
      "引数": { "state": "局面" },
      "戻り値": { "actions": "合法手の列。終局なら空" }
    }
    */
    std::vector<Action> legal_actions(const State& state) const {
        if (is_terminal(state)) {
            return {};
        }
        auto actions = placements(state);
        if (actions.empty()) {
            actions.push_back(kPass);
        }
        return actions;
    }

    /*
    {
      "責務": { "apply": "石を打って裏返し、手番を交代する" },
      "引数": { "state": "局面", "action": "マスかパス" },
      "戻り値": { "next": "後継局面" }
    }
    */
    State apply(const State& state, const Action& action) const {
        State next = state;
        if (action != kPass) {
            for (const int cell : flips(state, action)) {
                next.cells[cell] = static_cast<int>(state.side) + 1;
            }
            next.cells[action] = static_cast<int>(state.side) + 1;
        }
        next.side = 1U - state.side;
        return next;
    }

    /*
    {
      "責務": { "is_terminal": "両者とも打てないかを返す" },
      "引数": { "state": "局面" },
      "戻り値": { "terminal": "終局なら true" }
    }
    */
    bool is_terminal(const State& state) const {
        State other = state;
        other.side = 1U - state.side;
        return placements(state).empty() && placements(other).empty();
    }

    /*
    {
      "責務": { "outcome": "石数で勝敗を返す" },
      "引数": { "state": "終局局面", "viewer": "視点の席" },
      "戻り値": { "value": "勝ち 1、引き分け 0.5、負け 0" }
    }
    */
    double outcome(const State& state, std::uint32_t viewer) const {
        const double difference = evaluate(state, viewer);
        return difference > 0 ? 1.0 : (difference < 0 ? 0.0 : 0.5);
    }

    /*
    {
      "責務": { "side_to_move": "手番の席を返す" },
      "引数": { "state": "局面" },
      "戻り値": { "seat": "黒は 0、白は 1" }
    }
    */
    std::uint32_t side_to_move(const State& state) const {
        return state.side;
    }

    /*
    {
      "責務": { "evaluate": "石数の差を返す" },
      "引数": { "state": "局面", "viewer": "視点の席" },
      "戻り値": { "value": "viewer の石数から相手の石数を引いた値" }
    }
    */
    double evaluate(const State& state, std::uint32_t viewer) const {
        double total = 0.0;
        for (const int value : state.cells) {
            if (value != 0) {
                total += value == static_cast<int>(viewer) + 1 ? 1.0 : -1.0;
            }
        }
        return total;
    }
};

static_assert(EvaluatingGameAdapterLike<ShogiAdapter>);
static_assert(EvaluatingGameAdapterLike<OthelloAdapter>);

/*
{
  "責務": { "play": "先手と後手の手法を交代で呼び、指定の手数か終局まで進める" },
  "引数": { "game": "Adapter", "state": "開始局面", "first": "席0の手法", "second": "席1の手法", "plies": "手数の上限" },
  "戻り値": { "state": "最後の局面" }
}
*/
template <class G, class A, class B>
typename G::State play(const G& game, typename G::State state, A& first, B& second, unsigned plies) {
    for (unsigned ply = 0; ply < plies && !game.is_terminal(state); ++ply) {
        const auto actions = game.legal_actions(state);
        const DecisionRequest<typename G::State, typename G::Action> request{
            .state = state, .legal_moves = actions, .seed = ply};
        const auto decision =
            game.side_to_move(state) == 0U ? checked_decide(first, request) : checked_decide(second, request);
        state = game.apply(state, decision.move);
    }
    return state;
}

/*
{
  "責務": { "run_game": "同じ3手法を1つのゲームで動かし、合法手と再現性を確かめる" },
  "引数": { "game": "Adapter", "start": "開始局面", "plies": "手数の上限" },
  "戻り値": { "state": "ミニマックス対1手読みの最後の局面" }
}
*/
template <class G> typename G::State run_game(const G& game, const typename G::State& start, unsigned plies) {
    UniformRandomStrategy<G> random;
    MinimaxStrategy<G> greedy(game, true);
    MinimaxStrategy<G> minimax(game);
    play(game, start, random, greedy, plies);
    const auto end = play(game, start, minimax, greedy, plies);

    const auto actions = game.legal_actions(start);
    const DecisionRequest<typename G::State, typename G::Action> request{
        .state = start, .legal_moves = actions, .seed = 7};
    require(checked_decide(random, request).move == checked_decide(random, request).move, "random reproducible");
    const auto searched = checked_decide(minimax, request);
    require(searched.depth == kDefaultSearchDepth && searched.nodes > actions.size(), "minimax searched two plies");

    const DecisionRequest<typename G::State, typename G::Action> limited{
        .state = start, .legal_moves = actions, .limits = {.node_limit = 0U}};
    const auto stopped = checked_decide(minimax, limited);
    require(stopped.nodes == 0 && stopped.depth == 0 && stopped.move == actions.front(), "node limit fallback");
    return end;
}

} // namespace

/*
{
  "責務": { "main": "将棋とオセロで軽量手法を動かし、1手読みが得な手を選ぶことを確かめる" },
  "引数": {},
  "戻り値": { "code": "全て通れば 0" }
}
*/
int main() {
    const ShogiAdapter shogi_game;
    run_game(shogi_game, shogi::Position::startpos(), 12);

    // 先手の飛が後手の飛を取れる局面。1手読みは取る手を選ぶ。
    const auto capture = shogi::Position::from_sfen("4k4/9/9/4r4/9/4R4/9/9/K8 b - 1");
    const auto actions = shogi_game.legal_actions(capture);
    MinimaxStrategy<ShogiAdapter> greedy(shogi_game, true);
    const auto taken =
        checked_decide(greedy, DecisionRequest<shogi::Position, ShogiAction>{.state = capture, .legal_moves = actions});
    require(taken.move.move.to == shogi::Square{5, 4}, "greedy captures the rook");

    const OthelloAdapter othello;
    const auto end = run_game(othello, OthelloAdapter::initial(), 200);
    require(othello.is_terminal(end), "othello game reaches the end");

    std::cout << "ok\n";
    return 0;
}
