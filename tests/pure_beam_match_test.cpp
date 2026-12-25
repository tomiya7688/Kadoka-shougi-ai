#include "kadoka/beam/pure_beam_engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

// {
//   責務: [expect: 失敗した契約検証を位置と共にテスト失敗へ変換する],
//   引数: [condition: 成立を期待する条件] [message: 失敗理由],
//   処理: [1: 条件が偽なら例外を送出する],
//   戻り値: [なし]
// }
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [play_match: 同じ Beam Search 同士を固定の上限で対局させ、結果を返す],
//   引数: [start: 開始局面] [node_limit: 両者のノード上限] [max_plies: 手数の上限],
//   戻り値: [対局の結果],
//   副作用: [なし（探索器は対局ごとに作り直す）],
//   エラー: [なし]
// }
kadoka::shogi::runtime::MatchResult play_match(const kadoka::shogi::Position& start, std::uint64_t node_limit,
                                               std::uint32_t max_plies) {
    kadoka::beam::PureBeamSearchEngine black;
    kadoka::beam::PureBeamSearchEngine white;
    kadoka::shogi::runtime::MatchLimits limits;
    limits.black_search.node_limit = node_limit;
    limits.white_search.node_limit = node_limit;
    limits.max_plies = max_plies;
    return kadoka::shogi::runtime::run_headless_match(black, white, start, limits);
}

// {
//   責務: [test_headless_match: 固定の開始局面の対局で非合法出力が無く、同じ条件なら同じ棋譜になることを検証する],
//   処理: [1: 2つの開始局面で対局し、非合法出力が無いことを確かめる] [2: 同じ開始局面で再度対局し、棋譜の長さと結果が同じことを確かめる]
// }
void test_headless_match() {
    using namespace kadoka::shogi;

    // 2つ目の開始局面は、初期局面の先頭の合法手を指した後の局面（後手番）
    const Position initial = Position::startpos();
    const std::vector<Position> starts{initial, initial.after_move(generate_legal_moves(initial).front())};
    for (const Position& start : starts) {
        const kadoka::shogi::runtime::MatchResult first = play_match(start, 300, 40);
        expect(first.black_illegal_outputs == 0 && first.white_illegal_outputs == 0,
               "beam search must not output illegal moves");
        expect(!first.accepted_moves.empty(), "the match must play at least one move");

        const kadoka::shogi::runtime::MatchResult again = play_match(start, 300, 40);
        expect(again.accepted_moves.size() == first.accepted_moves.size() &&
                   again.outcome.reason == first.outcome.reason,
               "the same match must give the same record length and result");
        for (std::size_t i = 0; i < first.accepted_moves.size(); ++i) {
            const Move& lhs = first.accepted_moves[i];
            const Move& rhs = again.accepted_moves[i];
            expect(lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece &&
                       lhs.promote == rhs.promote,
                   "the same match must give the same moves");
        }
    }
}

} // namespace

// {
//   責務: [main: Beam Search の固定条件の対局で、合法性と決定性を確かめる],
//   戻り値: [全検証成功時0、失敗時1],
//   処理: [1: 対局の合法性と決定性を検証する],
//   引数: [なし]
// }
int main() {
    try {
        test_headless_match();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    std::cout << "pure_beam_match_test: 1 passed\n";
    return 0;
}
