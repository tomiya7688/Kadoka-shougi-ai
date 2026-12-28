#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"

#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka;
using kadoka::alpha_beta::AlphaBetaSearch;
using kadoka::alpha_beta::KingSafetyEvaluator;
using kadoka::alpha_beta::SearchOptions;
using kadoka::alpha_beta::SearchResult;
using kadoka::shogi::Position;

// {
//   責務: [require: 条件が偽なら例外で失敗を報告する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   エラー: [条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [search_with_table: 置換表の枠数を指定して探索する],
//   処理: [1: 深さと置換表の枠数を設定に入れる] [2: 探索する],
//   引数: [search: 探索器] [position: 局面] [depth: 探索の深さ] [entries: 置換表の枠の数（0なら使わない）],
//   戻り値: [result: 探索の結果],
//   副作用: [なし],
//   エラー: [探索の設定が不正なら invalid_argument]
// }
SearchResult search_with_table(const AlphaBetaSearch& search, const Position& position, const int depth,
                               const std::size_t entries) {
    SearchOptions options;
    options.max_depth = depth;
    options.node_limit = 200000000;
    options.transposition_entries = entries;
    return search.search(position, options);
}

// {
//   責務: [test_scores_match_without_table: 置換表があっても固定局面の評価値と最善手の有無が変わらないことを確かめる],
//   処理: [1: 3つの固定局面を深さ3で、置換表なしと枠数1・4096・65536で探索する] [2: 評価値が置換表なしと一致することを確かめる] [3: 最善手が合法手であることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_scores_match_without_table() {
    const KingSafetyEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    const std::string sfens[] = {
        "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1",
        "4k4/9/9/9/9/9/7P1/9/4K4 b 2P3p 7",
        "ln1gkg1nl/1r1s3b1/p1ppp1p1p/1ps3pp1/9/2P1P4/PP1P1PPPP/1B5R1/LNSGKGSNL b - 1",
    };
    for (const auto& sfen : sfens) {
        const auto position = Position::from_sfen(sfen);
        const SearchResult plain = search_with_table(search, position, 3, 0);
        for (const std::size_t entries : {std::size_t{1}, std::size_t{4096}, std::size_t{65536}}) {
            const SearchResult with_table = search_with_table(search, position, 3, entries);
            require(with_table.score == plain.score, "table must not change the score of: " + sfen);
            require(with_table.best_move.has_value() == plain.best_move.has_value(),
                    "table must not remove the best move of: " + sfen);
            if (with_table.best_move) {
                const auto legal = shogi::generate_legal_moves(position);
                bool found = false;
                for (const auto& move : legal) {
                    found = found || (move.from == with_table.best_move->from && move.to == with_table.best_move->to &&
                                      move.drop_piece == with_table.best_move->drop_piece &&
                                      move.promote == with_table.best_move->promote);
                }
                require(found, "best move with table must be legal in: " + sfen);
            }
        }
    }
}

// {
//   責務: [test_mate_scores_match_with_table: 置換表があっても詰みの評価値が節点からの手数で正しく戻ることを確かめる],
//   処理: [1: 詰み1手の局面（評価値は詰み点-1）を置換表なし・枠数1・65536で探索する] [2: 詰み3手の局面（評価値は詰み点-3）を同じ条件で探索する] [3: 評価値が期待と一致することを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_mate_scores_match_with_table() {
    const KingSafetyEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    const auto mate_in_one = Position::from_sfen("8k/6G2/9/9/9/9/9/9/K3R4 b - 1");
    const auto mate_in_three = Position::from_sfen("k8/9/9/9/9/9/9/9/K3R4 b G 1");
    const int kMateInOneScore = alpha_beta::kMateScore - 1;
    const int kMateInThreeScore = alpha_beta::kMateScore - 3;
    for (const std::size_t entries : {std::size_t{0}, std::size_t{1}, std::size_t{65536}}) {
        const SearchResult one = search_with_table(search, mate_in_one, 3, entries);
        require(one.score == kMateInOneScore, "mate in one must score the mate point minus one ply");
        const SearchResult three = search_with_table(search, mate_in_three, 3, entries);
        require(three.score == kMateInThreeScore, "mate in three plies must score the mate point minus three plies");
    }
}

// {
//   責務: [test_table_reduces_nodes: 置換表が同じ局面の再探索を減らし、ノード数が減ることを確かめる],
//   処理: [1: 深さ3の固定局面を置換表なしと枠数65536で探索する] [2: 枠数65536のノード数が少ないことを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待と違えばruntime_error]
// }
void test_table_reduces_nodes() {
    const KingSafetyEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    const auto position =
        Position::from_sfen("ln1gkg1nl/1r1s3b1/p1ppp1p1p/1ps3pp1/9/2P1P4/PP1P1PPPP/1B5R1/LNSGKGSNL b - 1");
    const SearchResult plain = search_with_table(search, position, 3, 0);
    const SearchResult with_table = search_with_table(search, position, 3, 65536);
    require(with_table.nodes < plain.nodes, "table must reduce the number of nodes at depth 3");
}

} // namespace

int main() {
    try {
        test_scores_match_without_table();
        test_mate_scores_match_with_table();
        test_table_reduces_nodes();
    } catch (const std::exception& error) {
        std::cerr << "alpha_beta_transposition_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "alpha_beta_transposition_test passed\n";
    return 0;
}
