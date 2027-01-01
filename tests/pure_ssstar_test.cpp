#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/impasse.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/pure_ssstar/pure_ssstar_engine.hpp"
#include "kadoka/pure_ssstar/ssstar_core.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::alpha_beta::kMateScore;
using kadoka::alpha_beta::MaterialEvaluator;
using kadoka::pure_ssstar::NodeId;
using kadoka::pure_ssstar::PureSsstarEngine;
using kadoka::pure_ssstar::ShogiSsstarTree;
using kadoka::pure_ssstar::SsstarOptions;
using kadoka::pure_ssstar::SsstarResult;
using kadoka::pure_ssstar::SsstarStatus;
using kadoka::pure_ssstar::SsstarTree;
using kadoka::shogi::Color;
using kadoka::shogi::EngineAction;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::RepetitionStatus;
using kadoka::shogi::SearchHistoryView;
using kadoka::shogi::SearchLimits;
using kadoka::shogi::SearchRequest;
using kadoka::shogi::TerminalPositionStatus;

/*
{
  "責務": { "require": "条件が偽なら例外を投げ、テストを失敗させる" },
  "引数": {
    "condition": "満たすべき条件",
    "message": "失敗時の説明"
  },
  "戻り値": { "なし": "戻り値は無い" },
  "処理": ["条件が偽なら runtime_error を投げる"],
  "副作用": ["なし"],
  "エラー": ["条件が偽なら std::runtime_error"]
}
*/
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "SynNode": "合成木の1節（最大化の有無・葉の値・子）を保持する" },
  "フィールド": {
    "maximize": "根視点で最大化する節か",
    "leaf": "葉の値。内部節なら空",
    "kids": "子の識別子の列"
  }
}
*/
struct SynNode {
    bool maximize = true;
    std::optional<std::int32_t> leaf{};
    std::vector<NodeId> kids{};
};

/*
{
  "責務": { "RandomTree": "乱数seedから作る合成木を提供する。葉の値は小さい範囲にして同点を多くする" },
  "フィールド": {
    "nodes_": "節の配列。添字が NodeId",
    "max_depth_": "葉を強制する深さ"
  },
  "補足": [
    "根は必ず内部節",
    "深さは1〜4、分岐は1〜4、途中の葉は一定確率で出る"
  ]
}
*/
class RandomTree final : public SsstarTree {
  public:
    /*
    {
      "責務": { "RandomTree": "seedから木を作る" },
      "引数": { "seed": "乱数seed" },
      "処理": ["深さを乱数で決める", "根から再帰的に節を作る"],
      "副作用": ["節の配列を作る"],
      "エラー": ["なし"]
    }
    */
    explicit RandomTree(std::uint32_t seed) {
        std::mt19937 rng(seed);
        max_depth_ = std::uniform_int_distribution<unsigned>(1, 4)(rng);
        add(rng, 0);
    }

    /*
    {
      "責務": { "root": "根の識別子（0）を返す" },
      "戻り値": { "根": "0" },
      "副作用": ["なし"],
      "エラー": ["なし"]
    }
    */
    [[nodiscard]] NodeId root() const override {
        return 0;
    }

    /*
    {
      "責務": { "is_max": "節が最大化するかを返す" },
      "引数": { "node": "節の識別子" },
      "戻り値": { "最大化": "最大化なら true" },
      "副作用": ["なし"],
      "エラー": ["範囲外の識別子は std::out_of_range"]
    }
    */
    [[nodiscard]] bool is_max(NodeId node) const override {
        return nodes_.at(node).maximize;
    }

    /*
    {
      "責務": { "leaf_value": "葉なら値を返す" },
      "引数": { "node": "節の識別子" },
      "戻り値": { "値": "葉の値。内部節なら空" },
      "副作用": ["なし"],
      "エラー": ["範囲外の識別子は std::out_of_range"]
    }
    */
    [[nodiscard]] std::optional<std::int32_t> leaf_value(NodeId node) override {
        return nodes_.at(node).leaf;
    }

    /*
    {
      "責務": { "children": "内部節の子の列を返す" },
      "引数": { "node": "内部節の識別子" },
      "戻り値": { "子": "子の識別子の列" },
      "副作用": ["なし"],
      "エラー": ["範囲外の識別子は std::out_of_range"]
    }
    */
    [[nodiscard]] std::vector<NodeId> children(NodeId node) override {
        return nodes_.at(node).kids;
    }

  private:
    /*
    {
      "責務": { "add": "深さ depth の節を作り、その識別子を返す" },
      "引数": {
        "rng": "乱数源",
        "depth": "根からの深さ"
      },
      "処理": [
        "葉か内部節かを決める",
        "葉なら値を決める",
        "内部節なら子を再帰的に作る"
      ],
      "戻り値": { "id": "作った節の識別子" },
      "副作用": ["節の配列を伸ばす"],
      "エラー": ["なし"]
    }
    */
    NodeId add(std::mt19937& rng, unsigned depth) {
        const NodeId id = nodes_.size();
        SynNode node;
        node.maximize = depth % 2 == 0;
        nodes_.push_back(node);
        const bool leaf = depth >= max_depth_ || (depth > 0 && std::uniform_real_distribution<double>(0, 1)(rng) < 0.1);
        if (leaf) {
            nodes_[id].leaf = std::uniform_int_distribution<std::int32_t>(-5, 5)(rng);
            return id;
        }
        const unsigned branching = std::uniform_int_distribution<unsigned>(1, 4)(rng);
        for (unsigned i = 0; i < branching; ++i) {
            const NodeId child = add(rng, depth + 1);
            nodes_[id].kids.push_back(child);
        }
        return id;
    }

    std::vector<SynNode> nodes_{};
    unsigned max_depth_ = 1;
};

/*
{
  "責務": { "minimax_value": "木を全列挙して根視点の minimax 値を求める（SSS*の参照oracle）" },
  "引数": {
    "tree": "探索する木",
    "node": "評価する節"
  },
  "戻り値": { "値": "節の minimax 値（根視点）" },
  "処理": [
    "葉なら値を返す",
    "内部節なら子の値の最大（最小化節なら最小）を返す"
  ],
  "副作用": ["木の子節の記録を作る"],
  "エラー": ["内部節に子が無ければ std::runtime_error"]
}
*/
std::int32_t minimax_value(SsstarTree& tree, NodeId node) {
    if (const auto leaf = tree.leaf_value(node)) {
        return *leaf;
    }
    const std::vector<NodeId> kids = tree.children(node);
    require(!kids.empty(), "internal node must have children");
    const bool maximize = tree.is_max(node);
    std::int32_t best = maximize ? std::numeric_limits<std::int32_t>::min() : std::numeric_limits<std::int32_t>::max();
    for (const NodeId kid : kids) {
        const std::int32_t value = minimax_value(tree, kid);
        best = maximize ? std::max(best, value) : std::min(best, value);
    }
    return best;
}

/*
{
  "責務": { "test_random_trees_match_minimax": "合成木で SSS* の根値が全列挙 minimax と一致し、最善の子も最大値を持つことを確かめる" },
  "処理": [
    "seed 1〜300 の木を作る",
    "SSS* と minimax を別の木で求める",
    "根値と最善の子の値を比べる",
    "同じ seed の再実行で結果が同じかを比べる"
  ],
  "副作用": ["なし"],
  "エラー": ["不一致なら std::runtime_error"]
}
*/
void test_random_trees_match_minimax() {
    for (std::uint32_t seed = 1; seed <= 300; ++seed) {
        RandomTree oracle_tree(seed);
        const std::int32_t expected = minimax_value(oracle_tree, oracle_tree.root());

        RandomTree tree(seed);
        const SsstarResult result = kadoka::pure_ssstar::run_ssstar(tree, SsstarOptions{});
        require(result.status == SsstarStatus::Completed, "random tree must complete");
        require(result.value == expected,
                "SSS* root value must equal minimax value (seed " + std::to_string(seed) + ")");
        if (result.best_child.has_value()) {
            require(minimax_value(oracle_tree, *result.best_child) == expected,
                    "best child must reach the root value (seed " + std::to_string(seed) + ")");
        }

        RandomTree again(seed);
        const SsstarResult repeat = kadoka::pure_ssstar::run_ssstar(again, SsstarOptions{});
        require(repeat.value == result.value && repeat.best_child == result.best_child &&
                    repeat.expansions == result.expansions,
                "SSS* must be deterministic (seed " + std::to_string(seed) + ")");
    }
}

/*
{
  "責務": { "test_budgets_stop_without_value": "ノード上限・保持ノード上限・締切で値を返さずに中断することを確かめる" },
  "処理": [
    "ノード上限1で NodeLimit を確かめる",
    "保持ノード上限1で MemoryLimit を確かめる",
    "過去の締切で DeadlineReached を確かめる",
    "0の予算が invalid_argument になることを確かめる"
  ],
  "副作用": ["なし"],
  "エラー": ["期待と違えば std::runtime_error"]
}
*/
void test_budgets_stop_without_value() {
    RandomTree tree(7);
    SsstarOptions node_limited;
    node_limited.node_limit = 1;
    const SsstarResult by_nodes = kadoka::pure_ssstar::run_ssstar(tree, node_limited);
    require(by_nodes.status == SsstarStatus::NodeLimit, "node limit must stop SSS*");
    require(by_nodes.expansions <= 1, "node limit must bound expansions");

    RandomTree tree_memory(7);
    SsstarOptions arena_limited;
    arena_limited.max_arena_nodes = 1;
    const SsstarResult by_memory = kadoka::pure_ssstar::run_ssstar(tree_memory, arena_limited);
    require(by_memory.status == SsstarStatus::MemoryLimit, "arena limit must stop SSS*");

    RandomTree tree_time(7);
    SsstarOptions expired;
    expired.deadline = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    const SsstarResult by_time = kadoka::pure_ssstar::run_ssstar(tree_time, expired);
    require(by_time.status == SsstarStatus::DeadlineReached, "past deadline must stop SSS*");

    RandomTree tree_invalid(7);
    SsstarOptions zero_nodes;
    zero_nodes.node_limit = 0;
    bool rejected = false;
    try {
        (void)kadoka::pure_ssstar::run_ssstar(tree_invalid, zero_nodes);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "zero node limit must be rejected");
}

/*
{
  "責務": { "test_upper_bound_trace": "予算で止めた時の根の上界が、全列挙 minimax 以上で、予算を増やすほど増えないことを確かめる（#483）" },
  "処理": [
    "seed 1〜60 の木で、全列挙 minimax と完了時の消費量を求める",
    "ノード上限を1から完了時の展開数まで増やし、上界を並べる",
    "保持ノード上限を1から完了時の節数まで増やし、上界を並べる",
    "上界は常に minimax 以上で、ノード上限を増やすと上界が増えないことを確かめる",
    "完了した時は上界と根値が minimax と一致することを確かめる"
  ],
  "副作用": ["なし"],
  "エラー": ["不一致なら std::runtime_error"]
}
*/
void test_upper_bound_trace() {
    for (std::uint32_t seed = 1; seed <= 60; ++seed) {
        RandomTree oracle_tree(seed);
        const std::int32_t expected = minimax_value(oracle_tree, oracle_tree.root());

        RandomTree full_tree(seed);
        const SsstarResult full = kadoka::pure_ssstar::run_ssstar(full_tree, SsstarOptions{});
        require(full.status == SsstarStatus::Completed, "random tree must complete for the trace");
        require(full.upper_bound == expected,
                "completed upper bound must equal the root value (seed " + std::to_string(seed) + ")");

        std::optional<std::int32_t> previous{};
        for (std::uint64_t limit = 1; limit <= full.expansions; ++limit) {
            RandomTree tree(seed);
            SsstarOptions options;
            options.node_limit = limit;
            const SsstarResult partial = kadoka::pure_ssstar::run_ssstar(tree, options);
            require(partial.upper_bound.has_value(), "every result must record an upper bound");
            require(*partial.upper_bound >= expected,
                    "upper bound must not be below the root value (seed " + std::to_string(seed) + ")");
            if (previous.has_value()) {
                require(*partial.upper_bound <= *previous,
                        "upper bound must not grow with more expansions (seed " + std::to_string(seed) + ")");
            }
            if (partial.status == SsstarStatus::Completed) {
                require(partial.value == expected, "completed run must reach the root value");
            }
            previous = partial.upper_bound;
        }

        for (std::size_t arena = 1; arena <= full.arena_nodes; ++arena) {
            RandomTree tree(seed);
            SsstarOptions options;
            options.max_arena_nodes = arena;
            const SsstarResult limited = kadoka::pure_ssstar::run_ssstar(tree, options);
            require(limited.upper_bound.has_value() && *limited.upper_bound >= expected,
                    "arena-limited upper bound must not be below the root value (seed " + std::to_string(seed) + ")");
        }
    }
}

/*
{
  "責務": { "check_shogi_tree": "将棋の固定深さ木で、SSS*の根値と全列挙 minimax が一致することを確かめる" },
  "引数": {
    "history": "初期局面から根までの履歴",
    "root": "根の局面",
    "depth": "固定の深さ"
  },
  "処理": [
    "同じ作り方の木を2本作る",
    "片方で minimax を求める",
    "もう片方で SSS* を求める",
    "値を比べる"
  ],
  "副作用": ["なし"],
  "エラー": ["不一致なら std::runtime_error"]
}
*/
void check_shogi_tree(const std::vector<Position>& history, const Position& root, unsigned depth) {
    const kadoka::alpha_beta::MaterialEvaluator evaluator;
    kadoka::pure_ssstar::ShogiSsstarTree oracle(history, root, depth, evaluator);
    const std::int32_t expected = minimax_value(oracle, oracle.root());

    kadoka::pure_ssstar::ShogiSsstarTree tree(history, root, depth, evaluator);
    const SsstarResult result = kadoka::pure_ssstar::run_ssstar(tree, SsstarOptions{});
    require(result.status == SsstarStatus::Completed, "shogi tree must complete");
    require(result.value == expected,
            "SSS* shogi root value must equal minimax value at depth " + std::to_string(depth));
}

/*
{
  "責務": { "test_shogi_tree_matches_minimax": "将棋の固定深さ木で SSS* の根値が全列挙 minimax と一致することを確かめる" },
  "処理": [
    "初期局面で深さ2と3を比べる",
    "初期局面から1手進めた局面で深さ2を比べる"
  ],
  "副作用": ["なし"],
  "エラー": ["不一致なら std::runtime_error"]
}
*/
void test_shogi_tree_matches_minimax() {
    const Position start = Position::startpos();
    const std::vector<Position> start_history{start};
    check_shogi_tree(start_history, start, 2);
    check_shogi_tree(start_history, start, 3);

    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(start);
    const Position after_first = start.after_move(legal.front());
    const std::vector<Position> history{start, after_first};
    check_shogi_tree(history, after_first, 2);
}

/*
{
  "責務": { "test_engine_finds_mate_in_one": "詰みの一手を Engine が選ぶことを確かめる" },
  "処理": [
    "先手の金を持ち駒にした局面を読む",
    "深さ1で探索する",
    "選んだ手の後に後手の合法手が無いことを確かめる",
    "評価値が詰み点であることを確かめる"
  ],
  "副作用": ["なし"],
  "エラー": ["不一致なら std::runtime_error"]
}
*/
void test_engine_finds_mate_in_one() {
    const Position position = Position::from_sfen("8k/9/7L1/9/9/9/9/9/K8 b G 1");
    const std::vector<Position> history{position};
    kadoka::shogi::SearchLimits limits;
    limits.depth_limit = 1u;
    const kadoka::shogi::SearchRequest request{position, limits, kadoka::shogi::SearchHistoryView{history}};
    PureSsstarEngine engine;
    const kadoka::shogi::SearchResult result = engine.search(request);
    require(result.action == kadoka::shogi::EngineAction::Move, "mate-in-one position must have a move");
    const Position after = position.after_move(result.best_move);
    require(kadoka::shogi::generate_legal_moves(after).empty(), "chosen move must mate");
    require(result.score_cp == kadoka::alpha_beta::kMateScore - 1, "mating move must score the mate value at depth 1");
}

/*
{
  "責務": { "test_engine_validates_request": "Engine が不正な要求を拒否し、合法な手を返すことを確かめる" },
  "処理": [
    "空の履歴・末尾の不一致・0の深さ・0のノード上限を拒否する",
    "時間0で完了した深さ0の合法手を返す",
    "同じ要求の結果が同じかを確かめる",
    "詰みの局面は投了を返す"
  ],
  "副作用": ["なし"],
  "エラー": ["不一致なら std::runtime_error"]
}
*/
void test_engine_validates_request() {
    const Position start = Position::startpos();
    const std::vector<Position> history{start};
    PureSsstarEngine engine;

    auto expect_invalid = [&](const kadoka::shogi::SearchRequest& request, const std::string& message) {
        bool rejected = false;
        try {
            (void)engine.search(request);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, message);
    };

    const std::vector<Position> empty_history{};
    expect_invalid(kadoka::shogi::SearchRequest{start, {}, kadoka::shogi::SearchHistoryView{empty_history}},
                   "empty history must be rejected");
    const Position other = start.after_move(kadoka::shogi::generate_legal_moves(start).front());
    expect_invalid(kadoka::shogi::SearchRequest{other, {}, kadoka::shogi::SearchHistoryView{history}},
                   "history that does not end at the position must be rejected");
    kadoka::shogi::SearchLimits zero_depth;
    zero_depth.depth_limit = 0u;
    expect_invalid(kadoka::shogi::SearchRequest{start, zero_depth, kadoka::shogi::SearchHistoryView{history}},
                   "zero depth must be rejected");
    kadoka::shogi::SearchLimits zero_nodes;
    zero_nodes.node_limit = 0;
    expect_invalid(kadoka::shogi::SearchRequest{start, zero_nodes, kadoka::shogi::SearchHistoryView{history}},
                   "zero node limit must be rejected");

    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(start);
    kadoka::shogi::SearchLimits expired;
    expired.time_limit = std::chrono::milliseconds(0);
    const kadoka::shogi::SearchResult fallback =
        engine.search(kadoka::shogi::SearchRequest{start, expired, kadoka::shogi::SearchHistoryView{history}});
    require(fallback.action == kadoka::shogi::EngineAction::Move, "time limit must still return a move");
    require(fallback.best_move.to == legal.front().to && fallback.best_move.from == legal.front().from,
            "time limit must return the first legal move as the fallback");
    require(fallback.depth == 0, "no depth must complete under a zero time limit");

    kadoka::shogi::SearchLimits fixed;
    fixed.depth_limit = 2u;
    const kadoka::shogi::SearchResult first =
        engine.search(kadoka::shogi::SearchRequest{start, fixed, kadoka::shogi::SearchHistoryView{history}});
    const kadoka::shogi::SearchResult second =
        engine.search(kadoka::shogi::SearchRequest{start, fixed, kadoka::shogi::SearchHistoryView{history}});
    require(first.best_move.to == second.best_move.to && first.best_move.from == second.best_move.from &&
                first.score_cp == second.score_cp && first.nodes == second.nodes,
            "same request must give the same result");
    require(first.depth == 2, "depth 2 must complete for the start position");

    const Position mated = Position::from_sfen("8k/7G1/7L1/9/9/9/9/9/K8 w - 1");
    const std::vector<Position> mated_history{mated};
    const kadoka::shogi::SearchResult none =
        engine.search(kadoka::shogi::SearchRequest{mated, {}, kadoka::shogi::SearchHistoryView{mated_history}});
    require(none.action == kadoka::shogi::EngineAction::Resign, "mated position must resign");
}

/*
{
  "責務": { "play_self_game": "同じ Engine 同士の短い対局を指し、棋譜を返す（合法性と千日手・終局で止める）" },
  "戻り値": { "record": "各手の後の局面の SFEN の列" },
  "処理": [
    "初期局面から深さ2の Engine で両手番を指す",
    "各手が合法手かを確かめる",
    "終局か千日手で止める"
  ],
  "副作用": ["なし"],
  "エラー": ["非合法手・投了の不備は std::runtime_error"]
}
*/
std::vector<std::string> play_self_game() {
    PureSsstarEngine engine;
    Position position = Position::startpos();
    std::vector<Position> history{position};
    std::vector<std::string> record;
    kadoka::shogi::SearchLimits limits;
    limits.depth_limit = 2u;
    for (int ply = 0; ply < 12; ++ply) {
        const kadoka::shogi::TerminalPositionResult terminal = kadoka::shogi::adjudicate_terminal_position(position);
        if (terminal.status != kadoka::shogi::TerminalPositionStatus::Ongoing) {
            break;
        }
        const kadoka::shogi::SearchResult result =
            engine.search(kadoka::shogi::SearchRequest{position, limits, kadoka::shogi::SearchHistoryView{history}});
        require(result.action == kadoka::shogi::EngineAction::Move, "engine must move while the game is ongoing");
        const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(position);
        bool is_legal = false;
        for (const Move& move : legal) {
            if (move.to == result.best_move.to && move.from == result.best_move.from &&
                move.drop_piece == result.best_move.drop_piece && move.promote == result.best_move.promote) {
                is_legal = true;
                break;
            }
        }
        require(is_legal, "engine move must be legal");
        position = position.after_move(result.best_move);
        history.push_back(position);
        record.push_back(position.to_sfen());
        if (kadoka::shogi::adjudicate_repetition(history).status != kadoka::shogi::RepetitionStatus::None) {
            break;
        }
    }
    return record;
}

/*
{
  "責務": { "test_self_play_is_legal_and_deterministic": "対局試験を2回行い、全手が合法で棋譜が一致することを確かめる" },
  "処理": [
    "対局を2回行う",
    "棋譜の長さと内容を比べる",
    "1手以上進んだことを確かめる"
  ],
  "副作用": ["なし"],
  "エラー": ["不一致なら std::runtime_error"]
}
*/
void test_self_play_is_legal_and_deterministic() {
    const std::vector<std::string> first = play_self_game();
    const std::vector<std::string> second = play_self_game();
    require(!first.empty(), "self play must make at least one move");
    require(first == second, "self play record must be identical across runs");
}

/*
{
  "責務": { "write_game_log": "対局の棋譜（手番ごとの SFEN）をテキストファイルへ保存し、読み直して内容を確かめる" },
  "引数": {
    "path": "保存先のファイルパス",
    "record": "対局の SFEN 列（1手後の局面ごと）"
  },
  "戻り値": { "なし": "戻り値は無い" },
  "処理": [
    "先頭行に個体名と手数を書く",
    "手ごとに「手番号 TAB SFEN」の行を書く",
    "書いた内容を読み直し、行数と内容が一致するか確かめる"
  ],
  "副作用": ["path のファイルを上書きする"],
  "エラー": ["開けない・書けない・読み直しが一致しないなら std::runtime_error"]
}
*/
void write_game_log(const std::filesystem::path& path, const std::vector<std::string>& record) {
    {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        require(static_cast<bool>(output), "game log file must open for writing");
        output << "# pure_ssstar self-play plies=" << record.size() << '\n';
        for (std::size_t index = 0; index < record.size(); ++index) {
            output << (index + 1) << '\t' << record[index] << '\n';
        }
        require(static_cast<bool>(output), "game log file must be written");
    }
    std::ifstream input(path, std::ios::binary);
    require(static_cast<bool>(input), "game log file must open for reading");
    std::string line;
    std::getline(input, line);
    require(line == "# pure_ssstar self-play plies=" + std::to_string(record.size()), "game log header must match");
    for (std::size_t index = 0; index < record.size(); ++index) {
        require(static_cast<bool>(std::getline(input, line)), "game log must have one line per ply");
        require(line == std::to_string(index + 1) + "\t" + record[index], "game log line must match the record");
    }
    require(!std::getline(input, line), "game log must not have extra lines");
}

/*
{
  "責務": { "test_self_play_saves_game_log": "対局の棋譜をファイルへ保存し、読み直して一致することを確かめる" },
  "処理": [
    "対局を1回行う",
    "一時ディレクトリに棋譜ファイルを保存し、読み直して照合する",
    "確認後に一時ファイルを削除する"
  ],
  "副作用": ["一時ディレクトリに一時ファイルを作り、最後に削除する"],
  "エラー": ["保存・照合の不備は std::runtime_error"]
}
*/
void test_self_play_saves_game_log() {
    const std::vector<std::string> record = play_self_game();
    require(!record.empty(), "self play must make at least one move");
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "pure_ssstar_selfplay_test.log";
    write_game_log(path, record);
    std::filesystem::remove(path);
}

/*
{
  "責務": { "test_registry_entry": "pure_ssstar の競技個体が検証を通り、Registry に登録でき、対局カードに載ることを確かめる" },
  "処理": [
    "個体を作り、検証結果が空か確かめる",
    "Registry へ登録し、IDで検索できるか確かめる",
    "同じ設定の別個体（対局カード生成の確認専用）を加え、総当たりの対局カードに pure_ssstar が含まれるか確かめる"
  ],
  "副作用": ["なし"],
  "エラー": ["不一致なら std::runtime_error"]
}
*/
void test_registry_entry() {
    const kadoka::best::Participant participant = kadoka::pure_ssstar::pure_ssstar_participant();
    require(kadoka::best::validate_participant(participant).empty(), "pure_ssstar participant must validate");
    require(participant.family == "pure_ssstar", "family must be pure_ssstar");
    require(participant.id.value.rfind("sha256:", 0) == 0, "participant id must be a sha256 id");
    require(kadoka::best::participant_id(participant) == participant.id, "participant id must be reproducible");

    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(participant);
    const kadoka::best::Participant* found = registry.find(participant.id);
    require(found != nullptr, "registered participant must be found by id");
    require(found->family == "pure_ssstar", "found participant must keep the family");

    // 対局カード生成の確認用に、設定hashだけ変えた別個体を加える（同系統の比較個体の代わりではない）
    kadoka::best::Participant opponent = participant;
    opponent.orchestrator_config_hash = kadoka::best::compute_config_hash({{"orchestrator", "schedule_check"}});
    opponent.id = kadoka::best::participant_id(opponent);
    registry.register_participant(opponent);
    const std::vector<kadoka::league::MatchConfig> cards =
        kadoka::league::create_schedule(registry, kadoka::league::SchedulerOptions{});
    require(!cards.empty(), "league schedule must contain cards");
    bool contains_entry = false;
    for (const kadoka::league::MatchConfig& card : cards) {
        if (card.black == participant.id || card.white == participant.id) {
            contains_entry = true;
            break;
        }
    }
    require(contains_entry, "league schedule must include pure_ssstar");
}

/*
{
  "責務": { "ExplicitTree": "節の列から手で作った固定の木を提供する（遷移の手計算値の確認用）" },
  "フィールド": { "nodes_": "節の配列。添字が NodeId で、根は添字0" },
  "補足": ["葉は leaf を持ち、内部節は kids と maximize を持つ"]
}
*/
class ExplicitTree final : public SsstarTree {
  public:
    /*
    {
      "責務": { "ExplicitTree": "節の列から木を作る" },
      "引数": { "nodes": "節の列。添字が NodeId" },
      "副作用": ["なし"],
      "エラー": ["なし"]
    }
    */
    explicit ExplicitTree(std::vector<SynNode> nodes) : nodes_(std::move(nodes)) {}

    /*
    {
      "責務": { "root": "根の識別子（0）を返す" },
      "戻り値": { "根": "0" },
      "副作用": ["なし"],
      "エラー": ["なし"]
    }
    */
    [[nodiscard]] NodeId root() const override {
        return 0;
    }

    /*
    {
      "責務": { "is_max": "節が最大化するかを返す" },
      "引数": { "node": "節の識別子" },
      "戻り値": { "最大化": "最大化なら true" },
      "副作用": ["なし"],
      "エラー": ["範囲外の識別子は std::out_of_range"]
    }
    */
    [[nodiscard]] bool is_max(NodeId node) const override {
        return nodes_.at(node).maximize;
    }

    /*
    {
      "責務": { "leaf_value": "葉なら値を返す" },
      "引数": { "node": "節の識別子" },
      "戻り値": { "値": "葉の値。内部節なら空" },
      "副作用": ["なし"],
      "エラー": ["範囲外の識別子は std::out_of_range"]
    }
    */
    [[nodiscard]] std::optional<std::int32_t> leaf_value(NodeId node) override {
        return nodes_.at(node).leaf;
    }

    /*
    {
      "責務": { "children": "内部節の子の列を返す" },
      "引数": { "node": "内部節の識別子" },
      "戻り値": { "子": "子の識別子の列" },
      "副作用": ["なし"],
      "エラー": ["範囲外の識別子は std::out_of_range"]
    }
    */
    [[nodiscard]] std::vector<NodeId> children(NodeId node) override {
        return nodes_.at(node).kids;
    }

  private:
    std::vector<SynNode> nodes_{};
};

/*
{
  "責務": { "leaf_node": "葉の節を作る" },
  "引数": {
    "maximize": "最大化の節として扱うか（葉では値の計算に使わない）",
    "value": "葉の値"
  },
  "戻り値": { "節": "葉の SynNode" },
  "処理": ["葉の値を入れた SynNode を返す"],
  "副作用": ["なし"],
  "エラー": ["なし"]
}
*/
SynNode leaf_node(bool maximize, std::int32_t value) {
    SynNode node;
    node.maximize = maximize;
    node.leaf = value;
    return node;
}

/*
{
  "責務": { "inner_node": "内部節を作る" },
  "引数": {
    "maximize": "根視点で最大化する節か",
    "kids": "子の識別子の列"
  },
  "戻り値": { "節": "内部節の SynNode" },
  "処理": ["子の列を入れた SynNode を返す"],
  "副作用": ["なし"],
  "エラー": ["なし"]
}
*/
SynNode inner_node(bool maximize, std::vector<NodeId> kids) {
    SynNode node;
    node.maximize = maximize;
    node.kids = std::move(kids);
    return node;
}

/*
{
  "責務": { "adjudicate_repetition_status": "履歴の千日手判定の結果の種類を返す（Core の adjudicate_repetition の薄い包み）" },
  "引数": { "history": "初期局面から現在までの履歴" },
  "戻り値": { "status": "Core の千日手の判定" },
  "処理": ["Core の adjudicate_repetition を呼び、状態だけを返す"],
  "副作用": ["なし"],
  "エラー": ["Core の判定が例外を投げたときはそのまま伝える"]
}
*/
RepetitionStatus adjudicate_repetition_status(const std::vector<Position>& history) {
    return kadoka::shogi::adjudicate_repetition(history).status;
}

/*
{
  "責務": { "test_fixed_trees_hand_values": "手で計算した根値と最善の子を持つ固定の木で、SSS* の遷移の結果を確かめる" },
  "処理": [
    "深さ2の木（根値3、最善の子は1）を確かめる",
    "深さ3の木（根値6、最善の子は1）を確かめる",
    "1つの子で値が決まらず、別の子の閉じた値が根になる木（根値4、最善の子は3）を確かめる",
    "根が葉だけの木（値-7、最善の子なし）を確かめる",
    "各木で minimax の値と一致することも確かめる"
  ],
  "副作用": ["なし"],
  "エラー": ["不一致なら std::runtime_error"]
}
*/
void test_fixed_trees_hand_values() {
    struct FixedCase {
        std::string name;
        std::vector<SynNode> nodes;
        std::int32_t value;
        std::optional<NodeId> best_child;
    };
    const std::vector<FixedCase> cases = {
        {"depth2",
         {inner_node(true, {1, 2}), inner_node(false, {3, 4}), inner_node(false, {5, 6}), leaf_node(false, 3),
          leaf_node(false, 5), leaf_node(false, 2), leaf_node(false, 9)},
         3,
         NodeId{1}},
        {"depth3",
         {inner_node(true, {1, 2}), inner_node(false, {3, 4}), inner_node(false, {5, 6}), inner_node(true, {7, 8}),
          inner_node(true, {9, 10}), inner_node(true, {11, 12}), inner_node(true, {13, 14}), leaf_node(true, 4),
          leaf_node(true, 6), leaf_node(true, 7), leaf_node(true, 2), leaf_node(true, 5), leaf_node(true, 3),
          leaf_node(true, 9), leaf_node(true, 10)},
         6,
         NodeId{1}},
        {"refutation",
         {inner_node(true, {1, 2, 3}), inner_node(false, {4, 5}), inner_node(false, {6, 7}), inner_node(false, {8, 9}),
          leaf_node(true, 10), leaf_node(true, 2), leaf_node(true, 1), leaf_node(true, 1000), leaf_node(true, 4),
          leaf_node(true, 5)},
         4,
         NodeId{3}},
        {"root_leaf", {leaf_node(true, -7)}, -7, std::nullopt},
    };
    for (const FixedCase& fixed : cases) {
        ExplicitTree tree(fixed.nodes);
        const SsstarResult result = kadoka::pure_ssstar::run_ssstar(tree, SsstarOptions{});
        require(result.status == SsstarStatus::Completed, "fixed tree must complete: " + fixed.name);
        require(result.value == fixed.value, "fixed tree value must match the hand value: " + fixed.name);
        require(result.best_child == fixed.best_child, "fixed tree best child must match: " + fixed.name);
        ExplicitTree oracle(fixed.nodes);
        require(minimax_value(oracle, oracle.root()) == fixed.value, "minimax must agree: " + fixed.name);
    }
}

/*
{
  "責務": { "test_terminal_fixtures": "終端局面（詰み・千日手・持ち駒による終局）の固定局面で、Core の判定と SSS* の葉の扱いを確かめる" },
  "処理": [
    "詰みの局面は Core が Checkmate と判定し、SSS* の根の葉の値が -kMateScore（根側が負け）になり、投了を返す",
    "同一局面が4回現れる千日手は Core が Draw と判定し、根の葉の値が0になる",
    "持ち駒による終局（入玉宣言・持将棋）は Core の判定で勝敗を確かめる。SSS* の木は持ち駒による終局を葉にしない（根は内部節）"
  ],
  "副作用": ["なし"],
  "エラー": ["不一致なら std::runtime_error"]
}
*/
void test_terminal_fixtures() {
    const MaterialEvaluator evaluator{};

    {
        const Position mated = Position::from_sfen("4k4/9/9/9/9/9/9/3grg3/4K4 b - 1");
        const auto terminal = kadoka::shogi::adjudicate_terminal_position(mated);
        require(terminal.status == TerminalPositionStatus::Checkmate, "mated fixture must be checkmate");
        require(terminal.loser == Color::Black, "mated fixture must lose for black");
        const std::vector<Position> history{mated};
        kadoka::pure_ssstar::ShogiSsstarTree tree(history, mated, 2, evaluator);
        const auto value = tree.leaf_value(tree.root());
        require(value.has_value() && *value == -kMateScore, "mated root must be the mate score for the root side");
        PureSsstarEngine engine;
        SearchLimits limits;
        limits.depth_limit = 2u;
        const auto result = engine.search(SearchRequest{mated, limits, SearchHistoryView{history}});
        require(result.action == EngineAction::Resign, "mated position must resign");
    }

    {
        // 開始局面から11手まで指し、12手目（5b5a）で開始局面が4回目に現れる。根の子の葉で千日手を確かめる
        std::vector<Position> history{Position::startpos()};
        Position current = Position::startpos();
        const char* cycle[] = {"5i5h", "5a5b", "5h5i", "5b5a"};
        for (int ply = 0; ply < 11; ++ply) {
            const auto move = kadoka::shogi::move_from_usi(current, cycle[ply % 4]);
            require(move.has_value(), "repetition fixture move must be legal");
            current = current.after_move(*move);
            history.push_back(current);
        }
        require(adjudicate_repetition_status(history) == RepetitionStatus::None,
                "repetition fixture must not repeat before the last move");
        kadoka::pure_ssstar::ShogiSsstarTree tree(history, current, 2, evaluator);
        bool found_draw_child = false;
        for (const NodeId child : tree.children(tree.root())) {
            const auto move = tree.move_of(child);
            require(move.has_value(), "child must have a move");
            if (kadoka::shogi::move_to_usi(*move) != "5b5a") {
                continue;
            }
            const auto value = tree.leaf_value(child);
            require(value.has_value() && *value == 0, "fourfold repetition child must be a zero leaf");
            found_draw_child = true;
        }
        require(found_draw_child, "repetition fixture must contain the 5b5a child");
    }

    {
        // 持ち駒による終局（Core の判定）。SSS* の木の根は内部節のままで、持ち駒の終局を葉にしない
        const Position declared = Position::from_sfen("9/PPPPPPPPP/G3K4/9/9/9/9/9/4k4 b 2R2BP 1");
        const auto declaration = kadoka::shogi::adjudicate_entering_king_declaration(declared, Color::Black);
        require(declaration.verdict == kadoka::shogi::EnteringKingDeclarationVerdict::Win,
                "entering king declaration fixture must be a win for black");
        const std::vector<Position> history{declared};
        kadoka::pure_ssstar::ShogiSsstarTree tree(history, declared, 1, evaluator);
        require(!tree.leaf_value(tree.root()).has_value(), "impasse position must not be a tree leaf");

        const Position replay = Position::from_sfen("9/PPPPPPPPP/G3K4/9/9/9/9/9/4k4 b 2RB 1");
        const auto replay_result = kadoka::shogi::adjudicate_entering_king_declaration(replay, Color::Black);
        require(replay_result.verdict == kadoka::shogi::EnteringKingDeclarationVerdict::Replay,
                "entering king declaration fixture must require replay");

        const Position mutual = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 2R2B3P2r2b4p 1");
        const auto points = kadoka::shogi::adjudicate_mutual_impasse_points(mutual);
        require(points.verdict == kadoka::shogi::MutualImpasseVerdict::BlackLoses,
                "mutual impasse fixture must be a loss for black");
    }
}

/*
{
  "責務": { "legal_move_of": "局面で合法な手のうち、USI が一致する手を返す（固定局面の手を検証する補助）" },
  "引数": {
    "position": "手を指す前の局面",
    "move": "検証したい手（Move の構造体）"
  },
  "戻り値": { "手": "Core の合法手生成が返した同じ手" },
  "処理": ["Core の合法手を列挙し、USI が一致する手を返す"],
  "副作用": ["なし"],
  "エラー": ["合法手に無ければ std::runtime_error"]
}
*/
Move legal_move_of(const Position& position, const Move& move) {
    const std::string usi = kadoka::shogi::move_to_usi(move);
    for (const Move& legal : kadoka::shogi::generate_legal_moves(position)) {
        if (kadoka::shogi::move_to_usi(legal) == usi) {
            return legal;
        }
    }
    throw std::runtime_error("fixture move must be legal: " + usi);
}

/*
{
  "責務": { "test_perpetual_check_fixture": "連続王手の反則で終わる固定局面で、SSS* の葉が反則側の負けの詰み点になることを確かめる" },
  "処理": [
    "黒の王手の循環を3回指した履歴を作る。履歴の末尾は白の手番の局面（根）で、白の1手で開始局面が4回目に現れる",
    "Core の判定で、4回目の局面は BlackLosesPerpetualCheck になることを確かめる",
    "深さ1の木で、その白の手の葉の値が根視点の詰み点（根側の勝ち、kMateScore - 1）になることを確かめる",
    "Engine の深さ1の探索が同じ手を選び、評価値が kMateScore - 1 になることを確かめる"
  ],
  "副作用": ["なし"],
  "エラー": ["不一致なら std::runtime_error"]
}
*/
void test_perpetual_check_fixture() {
    using kadoka::shogi::PieceType;
    using kadoka::shogi::Square;
    const auto move = [](Square from, Square to) { return Move{from, to, PieceType::None, false}; };
    // Core の千日手の判定テスト（repetition_test）と同じ王手の循環。黒が4手ごとに王手を続ける
    const Position start = Position::from_sfen("4k4/5R3/9/9/9/9/9/9/K8 b - 1");
    std::vector<Position> history{start};
    const Move cycle[] = {move(Square{4, 2}, Square{5, 2}), move(Square{5, 1}, Square{4, 1}),
                          move(Square{5, 2}, Square{4, 2}), move(Square{4, 1}, Square{5, 1})};
    for (int ply = 0; ply < 11; ++ply) {
        const Position current = history.back();
        history.push_back(current.after_move(legal_move_of(current, cycle[ply % 4])));
    }
    const Position root = history.back();
    require(root.side_to_move() == Color::White, "perpetual fixture root must be white to move");
    require(adjudicate_repetition_status(history) == RepetitionStatus::None,
            "perpetual fixture root must not be a repetition yet");

    // 根の白の手（4回目の開始局面を作る手）を求める
    const Move repeating = legal_move_of(root, cycle[3]);
    const std::string repeating_usi = kadoka::shogi::move_to_usi(repeating);
    const MaterialEvaluator evaluator{};
    kadoka::pure_ssstar::ShogiSsstarTree tree(history, root, 1, evaluator);
    bool found = false;
    for (const NodeId child : tree.children(tree.root())) {
        const auto child_move = tree.move_of(child);
        require(child_move.has_value(), "child must have a move");
        if (kadoka::shogi::move_to_usi(*child_move) != repeating_usi) {
            continue;
        }
        std::vector<Position> path = history;
        path.push_back(root.after_move(*child_move));
        require(adjudicate_repetition_status(path) == RepetitionStatus::BlackLosesPerpetualCheck,
                "fourth occurrence must be black's perpetual check loss");
        const auto value = tree.leaf_value(child);
        require(value.has_value() && *value == kMateScore - 1,
                "perpetual check foul by black must score the mate value for white at depth 1");
        found = true;
    }
    require(found, "perpetual fixture must contain the repeating child");

    PureSsstarEngine engine;
    SearchLimits limits;
    limits.depth_limit = 1u;
    const kadoka::shogi::SearchResult result = engine.search(SearchRequest{root, limits, SearchHistoryView{history}});
    require(result.action == EngineAction::Move, "perpetual fixture root must have a move");
    require(kadoka::shogi::move_to_usi(result.best_move) == repeating_usi,
            "engine must choose the perpetual check foul winning move at depth 1");
    require(result.score_cp == kMateScore - 1, "engine must score the perpetual check foul as the mate value");
}

} // namespace

/*
{
  "責務": { "check_shogi_tree_matches_alpha_beta": "同じ局面・同じ深さ・同じ葉評価で、SSS* の根値と αβ の根の評価値が一致することを確かめる" },
  "引数": {
    "history": "根までの履歴（末尾は根の局面）",
    "root": "探索の根の局面",
    "depth": "探索の深さ"
  },
  "処理": [
    "同じ MaterialEvaluator で ShogiSsstarTree を作り、SSS* の根値を求める",
    "同じ深さの αβ を時間制限なしで求め、完了した深さが指定の深さであることを確かめる",
    "両者の値を比べる（αβ の評価値は手番側の視点、SSS* の値は根視点で、根は手番側）"
  ],
  "副作用": ["なし"],
  "エラー": ["不一致、または αβ が指定の深さまで完了しない場合は std::runtime_error"]
}
*/
void check_shogi_tree_matches_alpha_beta(const std::vector<Position>& history, const Position& root, unsigned depth) {
    const kadoka::alpha_beta::MaterialEvaluator evaluator;
    kadoka::pure_ssstar::ShogiSsstarTree tree(history, root, depth, evaluator);
    const SsstarResult result = kadoka::pure_ssstar::run_ssstar(tree, SsstarOptions{});
    require(result.status == SsstarStatus::Completed, "shogi tree must complete for alpha-beta comparison");

    kadoka::alpha_beta::SearchOptions options;
    options.max_depth = static_cast<int>(depth);
    options.node_limit = 100000000; // 時間制限を使わず、深さを完了させるための大きな上限（#483）
    const kadoka::alpha_beta::AlphaBetaSearch search(evaluator);
    const kadoka::alpha_beta::SearchResult alpha_beta = search.search(root, options);
    require(alpha_beta.depth_reached == static_cast<int>(depth),
            "alpha-beta must complete depth " + std::to_string(depth));
    require(alpha_beta.score == result.value,
            "SSS* root value must equal alpha-beta score at depth " + std::to_string(depth));
}

/*
{
  "責務": { "test_shogi_tree_matches_alpha_beta": "将棋の固定深さ木で SSS* の根値が同じ葉評価の αβ の評価値と一致することを確かめる" },
  "処理": [
    "初期局面で深さ2と3を比べる",
    "初期局面から1手進めた局面で深さ2を比べる"
  ],
  "副作用": ["なし"],
  "エラー": ["不一致なら std::runtime_error"]
}
*/
void test_shogi_tree_matches_alpha_beta() {
    const Position start = Position::startpos();
    const std::vector<Position> start_history{start};
    check_shogi_tree_matches_alpha_beta(start_history, start, 2);
    check_shogi_tree_matches_alpha_beta(start_history, start, 3);

    const std::vector<Move> legal = kadoka::shogi::generate_legal_moves(start);
    const Position after_first = start.after_move(legal.front());
    const std::vector<Position> history{start, after_first};
    check_shogi_tree_matches_alpha_beta(history, after_first, 2);
}

int main() {
    try {
        test_random_trees_match_minimax();
        test_budgets_stop_without_value();
        test_upper_bound_trace();
        test_shogi_tree_matches_minimax();
        test_shogi_tree_matches_alpha_beta();
        test_engine_finds_mate_in_one();
        test_engine_validates_request();
        test_self_play_is_legal_and_deterministic();
        test_self_play_saves_game_log();
        test_registry_entry();
        test_fixed_trees_hand_values();
        test_terminal_fixtures();
        test_perpetual_check_fixture();
    } catch (const std::exception& error) {
        std::cerr << "pure_ssstar_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "pure_ssstar_test passed\n";
    return 0;
}
