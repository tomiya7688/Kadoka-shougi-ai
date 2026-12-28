#include "kadoka/search_family/alpha_beta_searcher.hpp"

#include "kadoka/movegen.hpp"

#include <stdexcept>

namespace kadoka::search_family {
namespace {

// {
//   責務: [infer_stop_reason: αβ探索の結果から停止理由を決める（αβ探索は停止理由を返さないため、結果から推定する）],
//   処理: [1: 完了した深さが最大なら Completed] [2: 指す手が無く合法手も無いなら NoAction] [3: 残りは、ノード上限に達していれば NodeLimit、そうでなければ TimeLimit],
//   引数: [root: 探索した局面] [raw: αβ探索の結果] [max_depth: 最大の深さ] [node_limit: ノード上限],
//   戻り値: [reason: 停止理由],
//   副作用: [なし],
//   エラー: [なし]
// }
StopReason infer_stop_reason(const shogi::Position& root, const alpha_beta::SearchResult& raw, int max_depth,
                             std::int64_t node_limit) {
    if (raw.best_move.has_value() && raw.depth_reached == max_depth)
        return StopReason::Completed;
    if (!raw.best_move.has_value() && shogi::generate_legal_moves(root).empty())
        return StopReason::NoAction;
    // 両方の上限に達した場合はノード上限を優先する（時間上限かどうかは結果だけでは区別できない）。
    return static_cast<std::int64_t>(raw.nodes) >= node_limit ? StopReason::NodeLimit : StopReason::TimeLimit;
}

} // namespace

// {
//   責務: [AlphaBetaSearcher: 評価関数を参照して探索器を作る],
//   引数: [evaluator: 葉の評価に使う評価関数],
//   戻り値: [searcher: 作った探索器],
//   副作用: [なし],
//   エラー: [なし]
// }
AlphaBetaSearcher::AlphaBetaSearcher(const alpha_beta::Evaluator& evaluator) : search_(evaluator) {}

// {
//   責務: [family: Alpha-Beta の方式を返す],
//   戻り値: [family: SearchFamily::AlphaBeta],
//   副作用: [なし],
//   エラー: [なし]
// }
SearchFamily AlphaBetaSearcher::family() const {
    return SearchFamily::AlphaBeta;
}

// {
//   責務: [name: 表示名を返す],
//   戻り値: [name: "alpha_beta"],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string AlphaBetaSearcher::name() const {
    return "alpha_beta";
}

// {
//   責務: [search: 局面をαβ探索し、指す手・評価値・停止理由を報告する],
//   処理: [1: validate_settings で値域を検査する] [2: family が AlphaBeta か確かめる] [3: 予算を SearchOptions に写して探索する] [4: 停止理由を決める],
//   引数: [root: 探索する局面（変更しない）] [settings: 共通設定（family は AlphaBeta）],
//   戻り値: [report: 探索の結果],
//   副作用: [なし],
//   エラー: [family が AlphaBeta でない、または値域外なら invalid_argument]
// }
SearchReport<shogi::Move> AlphaBetaSearcher::search(const shogi::Position& root, const SearchSettings& settings) const {
    validate_settings(settings);
    if (settings.family != SearchFamily::AlphaBeta)
        throw std::invalid_argument("AlphaBetaSearcher requires SearchFamily::AlphaBeta");

    alpha_beta::SearchOptions options;
    options.max_depth = settings.max_depth;
    options.node_limit = settings.budget.node_limit;
    options.time_limit_ms = settings.budget.time_limit_ms;
    const alpha_beta::SearchResult raw = search_.search(root, options);

    SearchReport<shogi::Move> report;
    report.best_action = raw.best_move;
    report.score = static_cast<double>(raw.score);
    report.depth_reached = raw.depth_reached;
    report.nodes = raw.nodes;
    report.completion_ratio = static_cast<double>(raw.depth_reached) / static_cast<double>(settings.max_depth);
    report.confidence = std::nullopt;
    report.stop_reason = infer_stop_reason(root, raw, settings.max_depth, settings.budget.node_limit);
    return report;
}

// {
//   責務: [search_timed: 時間予算モードで探索し、共通の報告に詰め替える],
//   処理: [1: AlphaBetaSearch::search_timed で探索する] [2: 止まった理由を StopReason に写す]
//   [3: completion_ratio を depth_reached / max_depth にする],
//   引数: [root: 探索する局面] [options: 時間予算の設定],
//   戻り値: [report: 探索の結果],
//   副作用: [時計を読む],
//   エラー: [options が値域外なら invalid_argument]
// }
SearchReport<shogi::Move> AlphaBetaSearcher::search_timed(const shogi::Position& root,
                                                          const alpha_beta::TimeBudgetOptions& options) const {
    const alpha_beta::TimedSearchResult timed = search_.search_timed(root, options);

    SearchReport<shogi::Move> report;
    report.best_action = timed.result.best_move;
    report.score = static_cast<double>(timed.result.score);
    report.depth_reached = timed.result.depth_reached;
    report.nodes = timed.result.nodes;
    report.completion_ratio = static_cast<double>(timed.result.depth_reached) / static_cast<double>(options.max_depth);
    report.confidence = std::nullopt;
    switch (timed.stop_cause) {
    case alpha_beta::TimedStopCause::Completed:
        report.stop_reason = StopReason::Completed;
        break;
    case alpha_beta::TimedStopCause::NodeLimit:
        report.stop_reason = StopReason::NodeLimit;
        break;
    case alpha_beta::TimedStopCause::TimeLimit:
        report.stop_reason = StopReason::TimeLimit;
        break;
    case alpha_beta::TimedStopCause::NoLegalMove:
        report.stop_reason = StopReason::NoAction;
        break;
    }
    return report;
}

} // namespace kadoka::search_family
