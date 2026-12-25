#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using kadoka::alpha_beta::AlphaBetaSearch;
using kadoka::alpha_beta::kMateScore;
using kadoka::alpha_beta::MaterialEvaluator;
using kadoka::alpha_beta::SearchOptions;
using kadoka::alpha_beta::SearchResult;
using kadoka::shogi::Move;
using kadoka::shogi::Position;

// {
//   責務: [require: Releaseでも契約条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [is_legal_move: 指し手が局面の合法手の一つかを判定する],
//   処理: [1: 合法手を生成する] [2: 移動元・移動先・打つ駒・成りが一致する手があるか探す],
//   引数: [position: 局面] [move: 判定する手],
//   戻り値: [legal: 合法手ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_legal_move(const Position& position, const Move& move) {
    for (const auto& legal : kadoka::shogi::generate_legal_moves(position)) {
        if (legal.from == move.from && legal.to == move.to && legal.drop_piece == move.drop_piece &&
            legal.promote == move.promote)
            return true;
    }
    return false;
}

// {
//   責務: [test_root_result_is_legal_point_estimate: 深さ1の既定の設定（時間制限なし）で、初期局面の結果が合法手の点推定になることを確かめる],
//   処理: [1: 深さ1・時間制限なしの設定で探索する] [2: 最善手が合法手であることを確かめる] [3: 完了した深さが1であることを確かめる] [4: 評価値が詰みの値でないことを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [契約を満たさなければruntime_error]
// }
void test_root_result_is_legal_point_estimate() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    const Position position = Position::startpos();

    SearchOptions options;
    options.max_depth = 1;
    const SearchResult result = search.search(position, options);
    require(result.best_move.has_value(), "startpos must return a best move");
    require(is_legal_move(position, *result.best_move), "best move must be legal");
    require(result.depth_reached == 1, "depth 1 must be completed");
    require(result.score < kMateScore && result.score > -kMateScore, "startpos score must not be a mate score");
}

// {
//   責務: [test_no_legal_move_returns_empty_best: 合法手が無い局面で、最善手が空になることを確かめる],
//   処理: [1: 詰みの局面で探索する] [2: 最善手が空であることを確かめる] [3: 評価値が-kMateScoreであることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [契約を満たさなければruntime_error]
// }
void test_no_legal_move_returns_empty_best() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    // 後手玉1一、先手金2二（王手）を先手の利きで守る。後手には合法手が無い。
    const Position position = Position::from_sfen("8k/7G1/7L1/9/9/9/9/9/K8 w - 1");
    const SearchResult result = search.search(position, SearchOptions{});
    require(!result.best_move.has_value(), "mated position must have no best move");
    require(result.score == -kMateScore, "mated root score must be -kMateScore");
}

// {
//   責務: [test_limit_stop_keeps_legal_fallback: 上限に早く達した時、完了した深さ0でも合法手の先頭が返ることを確かめる],
//   処理: [1: ノード上限1の設定で探索する] [2: 完了した深さが0であることを確かめる] [3: 合法手が返ることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [契約を満たさなければruntime_error]
// }
void test_limit_stop_keeps_legal_fallback() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    const Position position = Position::startpos();

    SearchOptions tiny;
    tiny.max_depth = 1;
    tiny.node_limit = 1;
    const SearchResult result = search.search(position, tiny);
    require(result.depth_reached == 0, "node limit 1 must stop before depth 1 completes");
    require(result.best_move.has_value(), "unfinished search must return a legal fallback move");
    require(is_legal_move(position, *result.best_move), "fallback move must be legal");
}

// {
//   責務: [test_invalid_limits_throw: 深さ・ノード数・時間の上限が0のとき、不正な設定として拒否することを確かめる],
//   処理: [1: max_depth・node_limit・time_limit_msをそれぞれ0にして探索し、invalid_argumentを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [例外が投げられなければruntime_error]
// }
void test_invalid_limits_throw() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    const Position position = Position::startpos();

    SearchOptions depth_zero;
    depth_zero.max_depth = 0;
    SearchOptions node_zero;
    node_zero.node_limit = 0;
    SearchOptions time_zero;
    time_zero.time_limit_ms = 0;

    for (const SearchOptions* options : {&depth_zero, &node_zero, &time_zero}) {
        bool thrown = false;
        try {
            static_cast<void>(search.search(position, *options));
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        require(thrown, "zero limit must throw invalid_argument");
    }
}

} // namespace

int main() {
    try {
        test_root_result_is_legal_point_estimate();
        test_no_legal_move_returns_empty_best();
        test_limit_stop_keeps_legal_fallback();
        test_invalid_limits_throw();
    } catch (const std::exception& error) {
        std::cerr << "merry_slime_ab_contract_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
