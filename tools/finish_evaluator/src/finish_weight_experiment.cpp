#include "kadoka/attack.hpp"
#include "kadoka/finish_evaluator/positional_finish_evaluator.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace {

using namespace kadoka::finish_evaluator;
using kadoka::shogi::Color;
using kadoka::shogi::generate_legal_moves;
using kadoka::shogi::is_in_check;

/* {"責務": "Problem: 3手詰めの問題（局面・合法手・正解の初手）を保持する", "フィールド": {"position": "先手番の局面", "moves": "合法手", "correct": "合法手と同じ順の正解フラグ"}} */
struct Problem {
    Position position;
    std::vector<Move> moves;
    std::vector<bool> correct;
};

/* {"責務": "has_mate_in_one: 手番側に1手詰めがあるかを調べる", "引数": {"position": "局面"}, "戻り値": {"mate": "あれば true"}, "副作用": "なし", "エラー": "なし"} */
bool has_mate_in_one(const Position& position) {
    for (const Move& move : generate_legal_moves(position)) {
        const Position next = position.after_move(move);
        if (is_in_check(next, next.side_to_move()) && generate_legal_moves(next).empty())
            return true;
    }
    return false;
}

/* {"責務": "starts_mate_in_three: 王手で、全応手の後に1手詰めがある手かを調べる", "引数": {"position": "局面", "move": "先手の手"}, "戻り値": {"mate": "3手詰めの初手なら true"}, "副作用": "なし", "エラー": "なし"} */
bool starts_mate_in_three(const Position& position, const Move& move) {
    const Position next = position.after_move(move);
    if (!is_in_check(next, next.side_to_move()))
        return false;
    const std::vector<Move> replies = generate_legal_moves(next);
    return !replies.empty() && std::all_of(replies.begin(), replies.end(), [&next](const Move& reply) {
        return has_mate_in_one(next.after_move(reply));
    });
}

/* {"責務": "random_sfen: 後手玉を上3段に置き、周囲に駒を散らした局面の SFEN を作る", "処理": ["1: 後手玉と先手玉を置く", "2: 守り駒と攻め駒を玉の近くに置く", "3: 先手の持ち駒を1〜2枚にする"], "引数": {"random": "乱数列（剰余で使い、処理系によらず同じ列にする）"}, "戻り値": {"sfen": "先手番の局面"}, "副作用": "乱数列を進める", "エラー": "なし"} */
std::string random_sfen(std::mt19937_64& random) {
    std::vector<char> board(81, ' ');
    const auto pick = [&random](const unsigned n) { return static_cast<unsigned>(random() % n); };
    const unsigned king_column = pick(9);
    const unsigned king_row = pick(3);
    board[king_row * 9 + king_column] = 'k';
    board[8 * 9 + pick(9)] = 'K';
    const auto place = [&](const char piece) {
        const int column = static_cast<int>(king_column) + static_cast<int>(pick(5)) - 2;
        const int row = static_cast<int>(king_row) + static_cast<int>(pick(5)) - 1;
        if (column >= 0 && column < 9 && row >= 1 && row < 9 && board[row * 9 + column] == ' ')
            board[row * 9 + column] = piece;
    };
    for (unsigned i = pick(4); i > 0; --i)
        place("gspl"[pick(4)]);
    for (unsigned i = 1 + pick(3); i > 0; --i)
        place("GSRBP"[pick(5)]);
    std::string sfen;
    for (unsigned row = 0; row < 9; ++row) {
        unsigned empty = 0;
        for (unsigned column = 0; column < 9; ++column) {
            const char piece = board[row * 9 + column];
            if (piece == ' ') {
                ++empty;
                continue;
            }
            if (empty != 0)
                sfen += std::to_string(empty);
            empty = 0;
            sfen += piece;
        }
        if (empty != 0)
            sfen += std::to_string(empty);
        if (row != 8)
            sfen += '/';
    }
    sfen += " b ";
    for (unsigned i = 1 + pick(2); i > 0; --i)
        sfen += "GSNRBL"[pick(6)];
    return sfen + " 1";
}

/* {"責務": "make_problems: 1手詰めが無く3手詰めがある局面を集める", "引数": {"seed": "乱数の種", "count": "問題数"}, "戻り値": {"problems": "問題の列"}, "副作用": "なし", "エラー": "なし"} */
std::vector<Problem> make_problems(const std::uint64_t seed, const std::size_t count) {
    std::mt19937_64 random(seed);
    std::vector<Problem> problems;
    while (problems.size() < count) {
        const Position position = Position::from_sfen(random_sfen(random));
        if (is_in_check(position, Color::Black) || is_in_check(position, Color::White) || has_mate_in_one(position))
            continue;
        Problem problem{position, generate_legal_moves(position), {}};
        for (const Move& move : problem.moves)
            problem.correct.push_back(starts_mate_in_three(position, move));
        if (std::find(problem.correct.begin(), problem.correct.end(), true) != problem.correct.end())
            problems.push_back(std::move(problem));
    }
    return problems;
}

/* {"責務": "Trial: 比較する重みと名前を保持する", "フィールド": {"name": "条件名", "weights": "重み"}} */
struct Trial {
    const char* name;
    FinishWeights weights;
};

/* {"責務": "solved: 評価器の選んだ手が正解だった問題数を数える", "引数": {"problems": "問題", "weights": "重み"}, "戻り値": {"count": "正解数"}, "副作用": "なし", "エラー": "なし"} */
std::size_t solved(const std::vector<Problem>& problems, const FinishWeights& weights) {
    const PositionalFinishEvaluator evaluator(weights);
    std::size_t count = 0;
    for (const Problem& problem : problems) {
        std::vector<FinishCandidate> candidates;
        const std::vector<FinishScore> scores = evaluator.evaluate(problem.position, problem.moves);
        for (std::size_t i = 0; i < scores.size(); ++i)
            candidates.push_back({problem.moves[i], scores[i]});
        if (problem.correct[order_finish_candidates(candidates).front()])
            ++count;
    }
    return count;
}

} /* namespace */

/* {"責務": "main: 重みの候補を調整用と確認用の問題で比べ、正解数を出力する", "引数": {}, "戻り値": {"code": "0"}, "副作用": "標準出力へ書く", "エラー": "なし"} */
int main() {
    const std::vector<Problem> tuning = make_problems(193, 200);
    const std::vector<Problem> holdout = make_problems(1930, 200);
    /* 順は king_escapes, escape_room, sealed_squares, attacker_sources, attacker_distance, replies。 */
    const Trial trials[] = {
        {"uniform", {1, 1, 1, 1, 1, 0}},
        {"uniform+replies", {1, 1, 1, 1, 1, 0.1}},
        {"no_escapes", {0, 1, 1, 1, 1, 0}},
        {"no_room", {1, 0, 1, 1, 1, 0}},
        {"no_sealed", {1, 1, 0, 1, 1, 0}},
        {"no_sources", {1, 1, 1, 0, 1, 0}},
        {"no_distance", {1, 1, 1, 1, 0, 0}},
        {"escape_heavy", {3, 2, 1, 1, 0.5, 0}},
        {"escape_replies", {3, 2, 1, 0.5, 0.5, 0.5}},
        {"replies_heavy", {1, 1, 1, 1, 0.5, 1}},
        {"no_sealed_no_distance", {1, 1, 0, 1, 0, 0}},
        {"escape_heavy_no_sealed", {3, 2, 0, 1, 0.5, 0}},
        {"room_heavy_no_sealed", {1, 3, 0, 1, 0.5, 0}},
    };
    std::size_t first = 0;
    std::size_t total = 0;
    std::size_t correct = 0;
    for (const Problem& problem : holdout) {
        first += problem.correct.front() ? 1 : 0;
        total += problem.moves.size();
        correct += static_cast<std::size_t>(std::count(problem.correct.begin(), problem.correct.end(), true));
    }
    std::cout << "holdout baseline: first_move=" << first
              << "/200 random_rate=" << static_cast<double>(correct) / static_cast<double>(total) << '\n';
    for (const Trial& trial : trials)
        std::cout << trial.name << " tuning=" << solved(tuning, trial.weights)
                  << "/200 holdout=" << solved(holdout, trial.weights) << "/200\n";
    return 0;
}
