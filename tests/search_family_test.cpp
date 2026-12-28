#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/search_family/alpha_beta_searcher.hpp"

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using kadoka::alpha_beta::MaterialEvaluator;
using kadoka::search_family::AlphaBetaSearcher;
using kadoka::search_family::Searcher;
using kadoka::search_family::SearchFamily;
using kadoka::search_family::SearchReport;
using kadoka::search_family::SearchSettings;
using kadoka::search_family::StopReason;
using kadoka::search_family::validate_settings;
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
//   責務: [test_validate_settings_rejects_out_of_range: 共通設定の値域外（深さ・ノード上限・時間上限が0以下）を拒否することを確かめる],
//   処理: [1: 既定値が通ることを確かめる] [2: 0 の各項目が invalid_argument になることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_validate_settings_rejects_out_of_range() {
    validate_settings(SearchSettings{});

    SearchSettings depth;
    depth.max_depth = 0;
    bool thrown = false;
    try {
        validate_settings(depth);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "max_depth 0 must be rejected");

    SearchSettings nodes;
    nodes.budget.node_limit = 0;
    thrown = false;
    try {
        validate_settings(nodes);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "node_limit 0 must be rejected");

    SearchSettings time;
    time.budget.time_limit_ms = 0;
    thrown = false;
    try {
        validate_settings(time);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "time_limit_ms 0 must be rejected");
}

// {
//   責務: [test_alpha_beta_completes_default_depth: 既定の予算で初期局面が完了し、完了率と信頼度を確かめる],
//   処理: [1: 基底ポインタ経由で探索する] [2: 方式・名前・指す手・深さ・停止理由を確かめる] [3: 完了率が1、信頼度が空であることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_alpha_beta_completes_default_depth() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearcher concrete(evaluator);
    const Searcher<Position, Move>& searcher = concrete;
    require(searcher.family() == SearchFamily::AlphaBeta, "family must be AlphaBeta");
    require(searcher.name() == "alpha_beta", "name must be alpha_beta");

    const Position position = Position::startpos();
    const SearchReport<Move> report = searcher.search(position, SearchSettings{});
    require(report.best_action.has_value(), "startpos must have a best action");
    require(kadoka::shogi::generate_legal_moves(position).size() > 0, "startpos must have legal moves");
    require(report.depth_reached == 3, "default depth must be completed");
    require(report.stop_reason == StopReason::Completed, "completed search must report Completed");
    require(report.completion_ratio == 1.0, "completed search must have completion ratio 1");
    require(!report.confidence.has_value(), "v1 alpha-beta must leave confidence empty");
    require(report.nodes > 0, "search must count nodes");
}

// {
//   責務: [test_node_limit_reports_stop_reason: ノード上限で止まると NodeLimit と部分的な完了率を返すことを確かめる],
//   処理: [1: ノード上限40で探索する] [2: 停止理由と完了率が部分的であることを確かめる] [3: 同じ設定で結果が一致することを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_node_limit_reports_stop_reason() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearcher searcher(evaluator);
    const Position position = Position::startpos();

    SearchSettings settings;
    settings.budget.node_limit = 40;
    const SearchReport<Move> first = searcher.search(position, settings);
    require(first.stop_reason == StopReason::NodeLimit, "node limit must report NodeLimit");
    require(first.depth_reached < settings.max_depth, "node limit must stop before max_depth");
    require(first.completion_ratio < 1.0, "partial search must have completion ratio below 1");
    require(first.best_action.has_value(), "partial search must keep a best action");

    const SearchReport<Move> second = searcher.search(position, settings);
    require(second.nodes == first.nodes && second.score == first.score, "same settings must give the same result");
}

// {
//   責務: [test_no_legal_move_reports_no_action: 合法手が無い局面で NoAction を返すことを確かめる],
//   処理: [1: 後手が詰まされた局面を探索する] [2: 指す手が無く NoAction であることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_no_legal_move_reports_no_action() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearcher searcher(evaluator);
    // 後手玉1一、先手金2二（王手）を先手の利きで守る。後手には合法手が無い（alpha_beta_search_test と同じ局面）。
    const Position mated = Position::from_sfen("8k/7G1/7L1/9/9/9/9/9/K8 w - 1");
    require(kadoka::shogi::generate_legal_moves(mated).empty(), "test position must be mate");
    const SearchReport<Move> report = searcher.search(mated, SearchSettings{});
    require(!report.best_action.has_value(), "mated position must have no best action");
    require(report.stop_reason == StopReason::NoAction, "mated position must report NoAction");
}

// {
//   責務: [test_family_mismatch_and_bad_budget_throw: 方式の不一致と不正な予算が invalid_argument になることを確かめる],
//   処理: [1: family が MCTS の設定を拒否する] [2: node_limit が0の設定を拒否する],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_family_mismatch_and_bad_budget_throw() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearcher searcher(evaluator);
    const Position position = Position::startpos();

    SearchSettings mcts;
    mcts.family = SearchFamily::Mcts;
    bool thrown = false;
    try {
        static_cast<void>(searcher.search(position, mcts));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "family mismatch must be rejected");

    SearchSettings no_budget;
    no_budget.budget.node_limit = 0;
    thrown = false;
    try {
        static_cast<void>(searcher.search(position, no_budget));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "node_limit 0 must be rejected by search");
}

// {
//   責務: [test_timed_search_reports_stop_reason: 時間予算モードの報告が停止理由と完了率を正しく写すことを確かめる],
//   処理: [1: 進まない時計では深さの上限まで完了する] [2: 呼ぶたびに進む時計では TimeLimit になる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_timed_search_reports_stop_reason() {
    const MaterialEvaluator evaluator;
    const AlphaBetaSearcher searcher(evaluator);
    const Position position = Position::startpos();

    kadoka::alpha_beta::TimeBudgetOptions options;
    options.time_limit_ms = 1000;
    options.clock = [] { return std::chrono::steady_clock::time_point{}; };
    const SearchReport<Move> done = searcher.search_timed(position, options);
    require(done.stop_reason == StopReason::Completed && done.completion_ratio == 1.0, "must complete");

    options.margin_ms = 0;
    options.time_limit_ms = 2;
    options.clock = [ticks = 0]() mutable {
        return std::chrono::steady_clock::time_point{std::chrono::milliseconds(ticks++)};
    };
    const SearchReport<Move> cut = searcher.search_timed(position, options);
    require(cut.stop_reason == StopReason::TimeLimit, "must report TimeLimit");
    require(cut.depth_reached == 0 && cut.completion_ratio == 0.0 && cut.best_action.has_value(), "must fall back");
}

} // namespace

int main() {
    try {
        test_timed_search_reports_stop_reason();
        test_validate_settings_rejects_out_of_range();
        test_alpha_beta_completes_default_depth();
        test_node_limit_reports_stop_reason();
        test_no_legal_move_reports_no_action();
        test_family_mismatch_and_bad_budget_throw();
    } catch (const std::exception& error) {
        std::cerr << "search_family_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
