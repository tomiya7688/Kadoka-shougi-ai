#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/alpha_beta/risk_backup_search.hpp"
#include "kadoka/movegen.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using kadoka::alpha_beta::AlphaBetaSearch;
using kadoka::alpha_beta::MaterialEvaluator;
using kadoka::alpha_beta::RiskBackupSearch;
using kadoka::alpha_beta::SearchOptions;
using kadoka::shogi::Position;

// { 責務: [require: 条件が偽なら例外を送出して失敗を報告する], 引数: [condition: 期待条件] [message: 失敗理由], エラー: [偽ならruntime_error] }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [test_zero_lambda_matches_minimax: リスク係数 0 の平均が、同じ深さの通常の minimax の評価値に一致することを確かめる],
//   処理: [1: 深さ 1〜2 で αβ 探索とリスク感応の探索を比べる] [2: 読み筋が合法に連なることを確かめる]
// }
void test_zero_lambda_matches_minimax() {
    const Position position = Position::startpos();
    const MaterialEvaluator evaluator;
    for (int depth = 1; depth <= 2; ++depth) {
        SearchOptions options;
        options.max_depth = depth;
        const auto reference = AlphaBetaSearch(evaluator).search(position, options);
        const auto risk = RiskBackupSearch(evaluator, 0.0).search(position, options);
        require(risk.best_move.has_value(), "risk search must return a move");
        require(static_cast<int>(std::lround(risk.value.mean)) == reference.score, "lambda 0 must match minimax value");
        require(risk.depth_reached == depth, "risk search must complete the depth");
        Position walk = position;
        for (const auto& move : risk.candidates.front().pv) {
            bool legal = false;
            for (const auto& candidate : kadoka::shogi::generate_legal_moves(walk)) {
                if (candidate.from == move.from && candidate.to == move.to && candidate.drop_piece == move.drop_piece &&
                    candidate.promote == move.promote)
                    legal = true;
            }
            require(legal, "pv must be legal");
            walk = walk.after_move(move);
        }
    }
}

// {
//   責務: [test_lambda_orders_by_risk: リスク係数を大きくすると、調整点の降順に候補が並び、係数 0 と順序が変わりうることを確かめる],
//   処理: [1: 係数 0 と正の係数で候補の調整点が降順になることを確かめる] [2: ノード上限で打ち切った時は完了した深さの結果を返す]
// }
void test_lambda_orders_by_risk() {
    const Position position = Position::startpos();
    const MaterialEvaluator evaluator;
    SearchOptions options;
    options.max_depth = 2;
    for (const double lambda : {0.0, 1.0, -1.0}) {
        const auto result = RiskBackupSearch(evaluator, lambda).search(position, options);
        for (std::size_t i = 1; i < result.candidates.size(); ++i) {
            const double prev = result.candidates[i - 1].value.mean - lambda * result.candidates[i - 1].value.stddev;
            const double cur = result.candidates[i].value.mean - lambda * result.candidates[i].value.stddev;
            require(prev >= cur, "candidates must be sorted by adjusted score");
        }
    }
    SearchOptions limited;
    limited.max_depth = 4;
    limited.node_limit = 200;
    const auto cut = RiskBackupSearch(evaluator, 0.5).search(position, limited);
    require(cut.best_move.has_value() && cut.depth_reached < 4, "node limit must cut the search but keep a move");
}

// { 責務: [test_invalid: 不正な設定が invalid_argument になることを確かめる] }
void test_invalid() {
    const MaterialEvaluator evaluator;
    bool thrown = false;
    try {
        RiskBackupSearch(evaluator, std::nan(""));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "non-finite lambda must throw");
    SearchOptions bad;
    bad.max_depth = 0;
    thrown = false;
    try {
        (void)RiskBackupSearch(evaluator, 0.0).search(Position::startpos(), bad);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "max_depth 0 must throw");
}

} // namespace

// { 責務: [main: リスク感応の探索の検査を順に実行する], 戻り値: [成功は 0、失敗は 1] }
int main() {
    try {
        test_zero_lambda_matches_minimax();
        test_lambda_orders_by_risk();
        test_invalid();
    } catch (const std::exception& error) {
        std::cerr << "risk_backup_search_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
