#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::alpha_beta::AlphaBetaSearch;
using kadoka::alpha_beta::KingSafetyEvaluator;
using kadoka::alpha_beta::kMateScore;
using kadoka::alpha_beta::MaterialEvaluator;
using kadoka::alpha_beta::SearchOptions;
using kadoka::alpha_beta::SearchResult;
using kadoka::alpha_beta::TimeBudgetOptions;
using kadoka::alpha_beta::TimedSearchResult;
using kadoka::alpha_beta::TimedStopCause;
using kadoka::shogi::Move;
using kadoka::shogi::Position;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [same_move: 2つの指し手が同じかを判定する],
//   処理: [1: 移動元・移動先・打つ駒・成りを比べる],
//   引数: [a: 比較する手] [b: 比較する手],
//   戻り値: [same: 同じ手ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool same_move(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

// {
//   責務: [is_legal_move: 指し手が局面の合法手の一つかを判定する],
//   処理: [1: 合法手を生成する] [2: 同じ手があるか探す],
//   引数: [position: 局面] [move: 判定する手],
//   戻り値: [legal: 合法手ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_legal_move(const Position& position, const Move& move) {
    for (const auto& legal : kadoka::shogi::generate_legal_moves(position)) {
        if (same_move(legal, move))
            return true;
    }
    return false;
}

// {
//   責務: [test_startpos_returns_legal_move: 初期局面で合法手の一つを最善手として返すことを確かめる],
//   処理: [1: 初期局面を探索する] [2: 最善手が合法手の一つか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_startpos_returns_legal_move() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    const Position position = Position::startpos();
    const SearchResult result = search.search(position, SearchOptions{});
    require(result.best_move.has_value(), "startpos must have a best move");
    require(is_legal_move(position, *result.best_move), "best move must be a legal move");
    require(result.depth_reached == 3, "startpos must complete the default depth");
}

// {
//   責務: [test_mate_has_no_best_move: 合法手が無い局面で最善手が空、スコアが負の詰み点になることを確かめる],
//   処理: [1: 後手玉が詰んでいる局面を探索する] [2: 最善手が空か確かめる] [3: スコアが詰み点か確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_mate_has_no_best_move() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    // 後手玉1一、先手金2二（王手）を先手の利きで守る。後手には合法手が無い。
    const Position position = Position::from_sfen("8k/7G1/7L1/9/9/9/9/9/K8 w - 1");
    require(kadoka::shogi::generate_legal_moves(position).empty(), "test position must be mate");
    const SearchResult result = search.search(position, SearchOptions{});
    require(!result.best_move.has_value(), "mated position must have no best move");
    require(result.score < 0, "mate score must be negative");
    require(result.score == -kMateScore, "mate score must be -kMateScore at the root");
}

// {
//   責務: [test_prefers_capture: 駒を取れる局面で、取る手を選ぶことを確かめる],
//   処理: [1: 飛車の利きで無防備の角を取れる局面を探索する] [2: 5五から5八への手（角を取る）が選ばれるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_prefers_capture() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    // 先手飛車5五、後手角5八（取られない守りが無い）。先手番。
    const Position position = Position::from_sfen("k8/9/9/9/4R4/9/9/4b4/K8 b - 1");
    const SearchResult result = search.search(position, SearchOptions{});
    require(result.best_move.has_value(), "capture position must have a best move");
    const Move& move = *result.best_move;
    require(move.from.has_value() && move.from->file == 5 && move.from->rank == 5,
            "best move must start from the rook square 5five");
    require(move.to.file == 5 && move.to.rank == 8, "best move must capture the bishop on 5eight");
}

// {
//   責務: [test_search_is_deterministic: 同じ局面と設定で2回探索すると結果が一致することを確かめる],
//   処理: [1: 同じ局面と設定で2回探索する] [2: 最善手・評価値・深さ・ノード数を比べる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_search_is_deterministic() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    const Position position = Position::startpos();
    const SearchResult first = search.search(position, SearchOptions{});
    const SearchResult second = search.search(position, SearchOptions{});
    require(first.best_move.has_value() == second.best_move.has_value(), "best move presence must match");
    require(!first.best_move.has_value() || same_move(*first.best_move, *second.best_move),
            "best move must match across runs");
    require(first.score == second.score, "score must match across runs");
    require(first.depth_reached == second.depth_reached, "depth must match across runs");
    require(first.nodes == second.nodes, "node count must match across runs");
}

// {
//   責務: [test_node_limit_returns_completed_depth: ノード上限で打ち切ると完了した深さの結果を返すことを確かめる],
//   処理: [1: 上限を小さくして探索する] [2: 完了した深さがmax_depthより小さいか確かめる] [3: 最善手が空でないか確かめる]
//   [4: 深さ1も完了しない上限では合法手の先頭を返すか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_node_limit_returns_completed_depth() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    const Position position = Position::startpos();

    SearchOptions limited;
    limited.node_limit = 40;
    const SearchResult partial = search.search(position, limited);
    require(partial.depth_reached < limited.max_depth, "limited search must stop before max_depth");
    require(partial.depth_reached >= 1, "limited search must keep the completed depth 1");
    require(partial.best_move.has_value(), "limited search must return a best move");
    require(is_legal_move(position, *partial.best_move), "limited best move must be legal");

    SearchOptions tiny;
    tiny.node_limit = 5;
    const SearchResult shallow = search.search(position, tiny);
    require(shallow.depth_reached == 0, "depth 0 means depth 1 was not completed");
    require(shallow.best_move.has_value(), "unfinished search must return the first legal move");
    require(is_legal_move(position, *shallow.best_move), "fallback best move must be legal");
}

// {
//   責務: [test_invalid_options_throw: 不正な設定（max_depthまたはnode_limitが0以下）で例外を投げることを確かめる],
//   処理: [1: max_depthが0の設定で探索し、invalid_argumentを確かめる] [2: node_limitが0の設定も同様に確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [例外が投げられなければruntime_error]
// }
void test_invalid_options_throw() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    const Position position = Position::startpos();

    SearchOptions zero_depth;
    zero_depth.max_depth = 0;
    bool thrown = false;
    try {
        (void)search.search(position, zero_depth);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "max_depth 0 must throw invalid_argument");

    SearchOptions zero_nodes;
    zero_nodes.node_limit = 0;
    thrown = false;
    try {
        (void)search.search(position, zero_nodes);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "node_limit 0 must throw invalid_argument");
}

// {
//   責務: [test_king_guard_raises_score: 玉の隣に味方の金がある局面が、無い局面より評価が高いことを確かめる],
//   処理: [1: 金が玉の隣にある局面と遠い局面を用意する] [2: 駒の価値の合計が同じことを確かめる] [3: 評価値の差が玉安全点の30点だけか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_king_guard_raises_score() {
    const KingSafetyEvaluator king_safety;
    const MaterialEvaluator material;
    // 先手玉5九、先手金9九（玉の隣ではない）。後手玉5一。
    const Position far_gold = Position::from_sfen("4k4/9/9/9/9/9/9/9/G3K4 b - 1");
    // 先手玉5九、先手金4九（玉の隣）。後手玉5一。
    const Position near_gold = Position::from_sfen("4k4/9/9/9/9/9/9/9/4KG3 b - 1");
    require(material.evaluate(far_gold) == material.evaluate(near_gold),
            "material must be equal when only the gold position differs");
    const int far_score = king_safety.evaluate(far_gold);
    const int near_score = king_safety.evaluate(near_gold);
    require(near_score > far_score, "gold next to the king must raise the score");
    require(near_score - far_score == 30, "guard difference must be 30 points per adjacent piece");
}

// {
//   責務: [test_king_safety_is_antisymmetric: 手番を入れ替えると評価値の符号が反転することを確かめる],
//   処理: [1: 同じ盤面で先手番と後手番の局面を用意する] [2: 両方を評価する] [3: 符号が反転しているか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_king_safety_is_antisymmetric() {
    const KingSafetyEvaluator king_safety;
    const Position black_to_move = Position::from_sfen("4k4/9/9/9/9/9/9/9/4KG3 b - 1");
    const Position white_to_move = Position::from_sfen("4k4/9/9/9/9/9/9/9/4KG3 w - 1");
    require(king_safety.evaluate(black_to_move) == -king_safety.evaluate(white_to_move),
            "swapping the side to move must negate the score");
}

// {
//   責務: [test_king_safety_without_king_matches_material: 玉が盤上に無い局面で例外にならず、駒の価値と同じ値を返すことを確かめる],
//   処理: [1: 先手玉の無い局面を用意する] [2: 玉安全点が0の評価値を確かめる] [3: MaterialEvaluatorと同じ値か確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_king_safety_without_king_matches_material() {
    const KingSafetyEvaluator king_safety;
    const MaterialEvaluator material;
    // 先手玉が無く、先手の金が5九にある。後手玉は5一。
    const Position no_black_king = Position::from_sfen("4k4/9/9/9/9/9/9/9/4G4 b - 1");
    require(king_safety.evaluate(no_black_king) == material.evaluate(no_black_king),
            "without a king the score must equal the material score");
    require(king_safety.evaluate(no_black_king) == 600, "the lone gold must be worth 600 points");
}

// {
//   責務: [test_time_limit_stops_early: 時間上限で探索が早く止まり、完了済みの手を返すことを確かめる],
//   処理: [1: 深さを大きく・ノード上限も大きくして時間上限50msで探索する] [2: 経過時間が大きく超えないことを確かめる]
//   [3: 手が合法手であることを確かめる] [4: 0以下の時間上限は例外になることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void test_time_limit_stops_early() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    const Position position = Position::startpos();

    SearchOptions options;
    options.max_depth = 20;
    options.node_limit = 1000000000;
    options.time_limit_ms = 50;

    const auto start = std::chrono::steady_clock::now();
    const SearchResult result = search.search(position, options);
    const auto elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();

    require(elapsed_ms < 1000, "the search must stop soon after the time limit");
    require(result.depth_reached < 20, "the search must be cut before the max depth");
    require(result.best_move.has_value() && is_legal_move(position, *result.best_move),
            "the time-limited search must return a legal move");

    options.time_limit_ms = 0;
    bool threw = false;
    try {
        (void)search.search(position, options);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "time_limit_ms of 0 must throw");
}

// {
//   責務: [test_root_extension: 根の延長の仕様（空で不変・特定手の延長でノード増・負値は0扱い）を確かめる],
//   処理: [1: 延長なしと恒常0の延長で結果が一致するか確かめる] [2: 7筋への手だけ延長するとノード数が増えるか確かめる]
//   [3: 負値の延長が延長なしと同じ結果になるか確かめる] [4: 延長関数が例外を投げずに探索が終わるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_root_extension() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    const Position position = Position::startpos();

    SearchOptions base;
    base.max_depth = 2;
    const SearchResult plain = search.search(position, base);

    // (a) 延長なし（空・恒常0）で結果が変わらない。
    SearchOptions zero = base;
    zero.root_extension = [](const Move&) { return 0; };
    const SearchResult with_zero = search.search(position, zero);
    require(with_zero.nodes == plain.nodes && with_zero.score == plain.score &&
                with_zero.depth_reached == plain.depth_reached && same_move(*with_zero.best_move, *plain.best_move),
            "zero extension must not change the result");

    // (b) 特定の根手（7筋への手）だけ延長するとノード数が増える。
    SearchOptions extended = base;
    extended.root_extension = [](const Move& move) { return move.to.file == 7 ? 1 : 0; };
    const SearchResult with_extension = search.search(position, extended);
    require(with_extension.best_move.has_value() && is_legal_move(position, *with_extension.best_move),
            "extended search must return a legal move");
    require(with_extension.nodes > plain.nodes, "extending a root move must increase nodes");

    // 負値は0として扱う。
    SearchOptions negative = base;
    negative.root_extension = [](const Move&) { return -5; };
    const SearchResult with_negative = search.search(position, negative);
    require(with_negative.nodes == plain.nodes && with_negative.score == plain.score,
            "negative extension must be treated as zero");

    // (c) 延長関数が例外を投げない（探索が例外なしで完了する）。
    bool threw = false;
    try {
        (void)search.search(position, extended);
    } catch (const std::exception&) {
        threw = true;
    }
    require(!threw, "root extension search must not throw");
}

} // namespace

// {
//   責務: [fake_clock: 呼ぶたびに1ミリ秒進む固定の時計を作る],
//   処理: [1: 呼ばれた回数をミリ秒の時刻として返す],
//   引数: [なし],
//   戻り値: [clock: 独立した回数を持つ時計の関数],
//   副作用: [なし],
//   エラー: [なし]
// }
std::function<std::chrono::steady_clock::time_point()> fake_clock() {
    return [ticks = std::int64_t{0}]() mutable {
        return std::chrono::steady_clock::time_point{std::chrono::milliseconds(ticks++)};
    };
}

// {
//   責務: [test_time_budget_keeps_completed_depth: 時間予算の途中で切れた深さを捨て、完了した深さの結果を返すことを確かめる],
//   処理: [1: 深さ1・2の結果を回数の予算で求める] [2: 深さ2の途中で切れる時間予算で探索し、深さ1の結果と一致することを確かめる]
//   [3: 深さ1の途中で切れる時は合法手の先頭と深さ0になることを確かめる] [4: 余裕の分だけ早く切れることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void test_time_budget_keeps_completed_depth() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    const Position position = Position::startpos();

    SearchOptions fixed;
    fixed.max_depth = 1;
    const SearchResult depth1 = search.search(position, fixed);
    fixed.max_depth = 2;
    const SearchResult depth2 = search.search(position, fixed);
    require(depth2.nodes > depth1.nodes + 1, "depth 2 must visit more nodes");

    // 時計は1ノードで1ミリ秒進むので、経過ミリ秒は訪問したノードの番号と一致する。
    TimeBudgetOptions options;
    options.margin_ms = 0;
    options.time_limit_ms = static_cast<std::int64_t>(depth1.nodes) + 2;
    options.clock = fake_clock();
    const TimedSearchResult cut = search.search_timed(position, options);
    require(cut.stop_cause == TimedStopCause::TimeLimit, "must stop by time");
    require(cut.result.depth_reached == 1, "the unfinished depth 2 must be discarded");
    require(cut.result.best_move && same_move(*cut.result.best_move, *depth1.best_move), "must keep depth 1 move");
    require(cut.result.score == depth1.score, "must keep depth 1 score");

    options.time_limit_ms = 2;
    options.clock = fake_clock();
    const TimedSearchResult none = search.search_timed(position, options);
    require(none.result.depth_reached == 0 && none.stop_cause == TimedStopCause::TimeLimit, "depth 1 must be cut");
    require(none.result.best_move && is_legal_move(position, *none.result.best_move), "fallback must be legal");

    options.time_limit_ms = static_cast<std::int64_t>(depth1.nodes) + 102;
    options.margin_ms = 100;
    options.clock = fake_clock();
    const TimedSearchResult margin = search.search_timed(position, options);
    require(margin.result.nodes == cut.result.nodes, "the margin must shorten the budget");
}

// {
//   責務: [test_time_budget_respects_limits: 時間が余っても深さとノード数の上限を超えず、不正な設定と詰みを扱うことを確かめる],
//   処理: [1: 進まない時計で深さの上限まで完了し、回数の予算の結果と一致することを確かめる] [2: ノード上限で NodeLimit になる]
//   [3: 詰みの局面で NoLegalMove になる] [4: 不正な時間・余裕・深さ・ノード数が例外になる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void test_time_budget_respects_limits() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearch search(evaluator);
    const Position position = Position::startpos();

    TimeBudgetOptions options;
    options.time_limit_ms = std::numeric_limits<std::int64_t>::max();
    options.clock = [] { return std::chrono::steady_clock::time_point{}; };
    const TimedSearchResult full = search.search_timed(position, options);
    const SearchResult fixed = search.search(position, SearchOptions{});
    require(full.stop_cause == TimedStopCause::Completed && full.result.depth_reached == 3, "must stop at max_depth");
    require(full.result.nodes == fixed.nodes && full.result.score == fixed.score, "must match the count budget");

    options.node_limit = 40;
    const TimedSearchResult nodes = search.search_timed(position, options);
    require(nodes.stop_cause == TimedStopCause::NodeLimit && nodes.result.nodes == 40, "node limit must hold");

    const Position mated = Position::from_sfen("8k/7G1/7L1/9/9/9/9/9/K8 w - 1");
    const TimedSearchResult none = search.search_timed(mated, options);
    require(none.stop_cause == TimedStopCause::NoLegalMove && !none.result.best_move, "mate must have no move");

    const auto rejects = [&](TimeBudgetOptions bad) {
        try {
            (void)search.search_timed(position, bad);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    TimeBudgetOptions valid;
    valid.time_limit_ms = 1000;
    TimeBudgetOptions bad = valid;
    bad.time_limit_ms = 0;
    require(rejects(bad), "time_limit_ms 0 must throw");
    bad = valid;
    bad.margin_ms = -1;
    require(rejects(bad), "negative margin must throw");
    bad.margin_ms = bad.time_limit_ms;
    require(rejects(bad), "margin equal to the limit must throw");
    bad = valid;
    bad.max_depth = 0;
    require(rejects(bad), "max_depth 0 must throw");
    bad = valid;
    bad.node_limit = 0;
    require(rejects(bad), "node_limit 0 must throw");
}

int main() {
    try {
        test_time_budget_keeps_completed_depth();
        test_time_budget_respects_limits();
        test_root_extension();
        test_startpos_returns_legal_move();
        test_mate_has_no_best_move();
        test_prefers_capture();
        test_search_is_deterministic();
        test_node_limit_returns_completed_depth();
        test_invalid_options_throw();
        test_time_limit_stops_early();
        test_king_guard_raises_score();
        test_king_safety_is_antisymmetric();
        test_king_safety_without_king_matches_material();
    } catch (const std::exception& error) {
        std::cerr << "alpha_beta_search_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
