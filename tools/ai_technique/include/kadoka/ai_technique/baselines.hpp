#pragma once

// 軽量な代表手法（一様ランダム、1手読み、固定深さミニマックス）。Issue #205。
// ゲーム固有の型を知らず、GameAdapterLike だけを通して局面を扱う。二人零和ゲームを対象とする。

#include "kadoka/ai_technique/contract.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <string>

namespace kadoka::ai_technique {

/*
{
  "責務": { "kTerminalScale": "終局の勝敗差を静的評価より常に大きく扱うための倍率" },
  "補足": ["静的評価の絶対値がこの値より小さいことが前提（#205 仮）"]
}
*/
inline constexpr double kTerminalScale = 1.0e9;

/*
{
  "責務": { "kDefaultSearchDepth": "depth_limit が未指定の時のミニマックスの深さ" },
  "補足": ["軽量な代表手法としての値（#205 仮）"]
}
*/
inline constexpr unsigned kDefaultSearchDepth = 2;

/*
{
  "責務": { "UniformRandomStrategy": "合法手から seed に従って一様に1手を選ぶ" }
}
*/
template <GameAdapterLike G> class UniformRandomStrategy {
  public:
    /*
    {
      "責務": { "name": "手法の識別子を返す" },
      "引数": {},
      "戻り値": { "id": "pure.uniform_random@1" }
    }
    */
    std::string name() const {
        return "pure.uniform_random@1";
    }

    /*
    {
      "責務": { "decide": "seed から決めた添字の合法手を返す" },
      "処理": [ "mt19937_64 の最初の値を合法手の数で割った余りを添字にする" ],
      "引数": { "request": "合法手は1件以上（checked_decide が検査する）" },
      "戻り値": { "decision": "選んだ手。score は 0" }
    }
    */
    Decision<typename G::Action> decide(const DecisionRequest<typename G::State, typename G::Action>& request) {
        std::mt19937_64 engine(request.seed);
        const auto index = static_cast<std::size_t>(engine() % request.legal_moves.size());
        return {.move = request.legal_moves[index], .info = "uniform random"};
    }
};

/*
{
  "責務": { "MinimaxStrategy": "固定深さのミニマックス探索で1手を選ぶ（深さ1なら1手読みの貪欲法）" },
  "フィールド": {
    "game_": "局面を扱う Adapter（借用。寿命は呼び出し側が保証する）",
    "greedy_": "true なら深さを1に固定する"
  },
  "補足": [
    "手番の席が根の手番と同じ節は最大化、違う節は最小化する。パスで手番が続くゲームも扱える",
    "seed は使わない。同点は合法手の列で先の手を選ぶ"
  ]
}
*/
template <EvaluatingGameAdapterLike G> class MinimaxStrategy {
  public:
    /*
    {
      "責務": { "MinimaxStrategy": "Adapter と探索の種類を受け取る" },
      "引数": { "game": "Adapter", "greedy": "true なら1手読み" },
      "戻り値": {}
    }
    */
    explicit MinimaxStrategy(const G& game, bool greedy = false) : game_(game), greedy_(greedy) {}

    /*
    {
      "責務": { "name": "手法の識別子を返す" },
      "引数": {},
      "戻り値": { "id": "search.greedy@1 または search.minimax@1" }
    }
    */
    std::string name() const {
        return greedy_ ? "search.greedy@1" : "search.minimax@1";
    }

    /*
    {
      "責務": { "decide": "各合法手を読み、根の手番に最も有利な手を返す" },
      "処理": [
        "深さは、greedy なら 1、それ以外は depth_limit（未指定は kDefaultSearchDepth、0 は 1）",
        "根の手を順に評価し、制限に達したら評価が完了した手だけから選ぶ",
        "1手も評価が完了しなければ先頭の合法手を返す（depth は 0、score は 0）"
      ],
      "引数": { "request": "局面、合法手、制限" },
      "戻り値": { "decision": "選んだ手、評価値、評価ノード数、深さ" }
    }
    */
    Decision<typename G::Action> decide(const DecisionRequest<typename G::State, typename G::Action>& request) {
        const unsigned depth = greedy_ ? 1U : std::max(1U, request.limits.depth_limit.value_or(kDefaultSearchDepth));
        Budget budget{.node_limit = request.limits.node_limit};
        if (request.limits.time_limit) {
            budget.deadline = std::chrono::steady_clock::now() + *request.limits.time_limit;
        }
        const std::uint32_t root = game_.side_to_move(request.state);
        Decision<typename G::Action> decision{.move = request.legal_moves.front(), .info = "minimax"};
        bool found = false;
        for (const auto& action : request.legal_moves) {
            const auto score = search(game_.apply(request.state, action), root, depth - 1U, budget);
            if (!score) {
                break;
            }
            if (!found || *score > decision.score) {
                decision.move = action;
                decision.score = *score;
                decision.depth = depth;
                found = true;
            }
        }
        decision.nodes = budget.nodes;
        return decision;
    }

  private:
    /*
    {
      "責務": { "Budget": "1回の決定で使う残りの制限と、評価ノード数を持つ" },
      "フィールド": { "node_limit": "ノード上限", "deadline": "時間の締切", "nodes": "評価したノード数" }
    }
    */
    struct Budget {
        std::optional<std::uint64_t> node_limit{};
        std::optional<std::chrono::steady_clock::time_point> deadline{};
        std::uint64_t nodes{0};
    };

    /*
    {
      "責務": { "search": "局面の値を根の手番の視点で返す" },
      "処理": [
        "ノード上限か締切に達していれば empty を返す",
        "終局なら勝敗差に kTerminalScale を掛けた値を返す",
        "深さ 0 なら静的評価を返す",
        "根の手番の節は最大値、それ以外は最小値を返す"
      ],
      "引数": { "state": "局面", "root": "根の手番の席（0 か 1）", "depth": "残りの深さ", "budget": "制限" },
      "戻り値": { "score": "局面の値。打ち切りなら empty" }
    }
    */
    std::optional<double> search(const typename G::State& state, std::uint32_t root, unsigned depth,
                                 Budget& budget) const {
        if ((budget.node_limit && budget.nodes >= *budget.node_limit) ||
            (budget.deadline && std::chrono::steady_clock::now() >= *budget.deadline)) {
            return std::nullopt;
        }
        ++budget.nodes;
        if (game_.is_terminal(state)) {
            return (game_.outcome(state, root) - game_.outcome(state, 1U - root)) * kTerminalScale;
        }
        if (depth == 0U) {
            return game_.evaluate(state, root);
        }
        const bool maximize = game_.side_to_move(state) == root;
        double best = maximize ? -std::numeric_limits<double>::max() : std::numeric_limits<double>::max();
        for (const auto& action : game_.legal_actions(state)) {
            const auto score = search(game_.apply(state, action), root, depth - 1U, budget);
            if (!score) {
                return std::nullopt;
            }
            best = maximize ? std::max(best, *score) : std::min(best, *score);
        }
        return best;
    }

    const G& game_;
    bool greedy_;
};

} // namespace kadoka::ai_technique
