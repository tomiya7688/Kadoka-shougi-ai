#include "kadoka/attack.hpp"
#include "kadoka/finish_evaluator/heuristic_finish_evaluator.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace {

using namespace kadoka::finish_evaluator;
using kadoka::shogi::generate_legal_moves;
using kadoka::shogi::Move;

/* {"責務": "Problem: 勝ちの手がある人工局面と、その正解を保持する", "フィールド": {"position": "先手番の局面", "moves": "合法手", "winning": "合法手ごとの、3手以内で勝てるか", "features": "合法手ごとの寄せの特徴（重みの比較で再利用する）"}} */
struct Problem {
    Position position;
    std::vector<Move> moves;
    std::vector<bool> winning;
    std::vector<FinishFeatures> features;
};

/* {"責務": "random_sfen: 後手玉の近くに駒を置いた人工局面を作る", "処理": ["1: 後手玉を上段、先手玉を下段に置く", "2: 玉の周辺に受け駒と攻め駒を重ならないように置き、持駒を1枚か2枚与える"], "引数": {"random": "乱数列"}, "戻り値": {"sfen": "先手番のSFEN"}, "副作用": "乱数列を進める", "エラー": "なし"} */
std::string random_sfen(std::mt19937_64& random) {
    std::array<std::array<char, 9>, 9> board{};
    const int king_column = static_cast<int>(random() % 9);
    const int king_row = static_cast<int>(random() % 2);
    board[king_row][king_column] = 'k';
    board[8][random() % 9] = 'K';
    const auto place = [&](const char piece) {
        const int row = static_cast<int>(random() % 4);
        const int column = std::clamp(king_column + static_cast<int>(random() % 5) - 2, 0, 8);
        if (board[row][column] == 0)
            board[row][column] = piece;
    };
    place(random() % 2 == 0 ? 'g' : 's');
    place(random() % 2 == 0 ? 'g' : 'n');
    for (const char piece : {'G', 'S'})
        if (random() % 2 == 0)
            place(piece);
    if (random() % 3 == 0)
        place('R');

    std::string sfen;
    for (int row = 0; row < 9; ++row) {
        int empty = 0;
        for (int column = 0; column < 9; ++column) {
            if (board[row][column] == 0) {
                ++empty;
                continue;
            }
            if (empty != 0)
                sfen += std::to_string(empty);
            empty = 0;
            sfen += board[row][column];
        }
        if (empty != 0)
            sfen += std::to_string(empty);
        if (row != 8)
            sfen += '/';
    }
    constexpr std::array<const char*, 5> hands{"G", "S", "GS", "GN", "BG"};
    return sfen + " b " + hands[random() % hands.size()] + " 1";
}

/* {"責務": "make_problems: 勝ちの手とそうでない手が両方ある局面を、指定の件数だけ集める", "引数": {"seed": "乱数の種", "count": "件数"}, "戻り値": {"problems": "正解付きの局面"}, "副作用": "なし", "エラー": "なし"} */
std::vector<Problem> make_problems(const std::uint64_t seed, const std::size_t count) {
    std::mt19937_64 random(seed);
    const HeuristicFinishEvaluator prover{};
    std::vector<Problem> problems;
    while (problems.size() < count) {
        Problem problem{Position::from_sfen(random_sfen(random)), {}, {}, {}};
        /* 後手玉に王手が掛かった局面は、先手番として成立しないため捨てる。 */
        if (kadoka::shogi::is_in_check(problem.position, kadoka::shogi::Color::White))
            continue;
        problem.moves = generate_legal_moves(problem.position);
        std::size_t wins = 0;
        for (const FinishScore& score : prover.evaluate(problem.position, problem.moves)) {
            problem.winning.push_back(score.status == ProofStatus::ProvenWin);
            wins += problem.winning.back() ? 1U : 0U;
        }
        if (wins == 0 || wins == problem.moves.size())
            continue;
        for (const Move& move : problem.moves)
            problem.features.push_back(compute_finish_features(problem.position.after_move(move)));
        std::cerr << problem.position.to_sfen() << " wins=" << wins << '/' << problem.moves.size() << '\n';
        problems.push_back(std::move(problem));
    }
    return problems;
}

/* {"責務": "count_solved: 短手数の証明を切った評価器が、勝ちの手を第1候補にした局面数を数える", "引数": {"problems": "正解付きの局面", "weights": "比較する重み"}, "戻り値": {"solved": "勝ちの手を選んだ局面数"}, "副作用": "なし", "エラー": "なし"} */
std::size_t count_solved(const std::vector<Problem>& problems, const FinishWeights& weights) {
    std::size_t solved = 0;
    for (const Problem& problem : problems) {
        std::vector<FinishCandidate> candidates;
        for (std::size_t i = 0; i < problem.moves.size(); ++i)
            candidates.push_back(
                {problem.moves[i], {ProofStatus::Unknown, score_finish_features(problem.features[i], weights)}});
        solved += problem.winning[order_finish_candidates(candidates).front()] ? 1U : 0U;
    }
    return solved;
}

} /* namespace */

/* {"責務": "main: 重みの候補を、選定用と未使用の評価用の局面で比較して表を出力する", "戻り値": {"code": "0"}, "副作用": "標準出力へ書く", "エラー": "なし"} */
int main() {
    struct Profile {
        const char* name;
        FinishWeights weights;
    };
    /* 重みの順は escape, reply, sealed, attacker, threat, proximity。 */
    const std::vector<Profile> profiles = {
        {"order_only", {0, 0, 0, 0, 0, 0}},
        {"replies_only", {0, 1, 0, 0, 0, 0}},
        {"escape_only", {1, 0, 0, 0, 0, 0}},
        {"threat_only", {0, 0, 0, 0, 1, 0}},
        {"uniform", {1, 1, 1, 1, 1, 1}},
        {"balanced", {1, 0.5, 0.5, 0.5, 3, 0.2}},
        {"balanced_no_escape", {0, 0.5, 0.5, 0.5, 3, 0.2}},
        {"balanced_no_reply", {1, 0, 0.5, 0.5, 3, 0.2}},
        {"balanced_no_sealed", {1, 0.5, 0, 0.5, 3, 0.2}},
        {"balanced_no_attacker", {1, 0.5, 0.5, 0, 3, 0.2}},
        {"balanced_no_threat", {1, 0.5, 0.5, 0.5, 0, 0.2}},
        {"balanced_no_proximity", {1, 0.5, 0.5, 0.5, 3, 0}},
        {"reply_heavy", {0.5, 3, 0.5, 0.5, 1, 0.2}},
        {"escape_reply", {1, 1, 0, 0, 0, 0}},
        {"escape_reply_heavy", {0.5, 3, 0, 0, 0, 0}},
        {"reply_threat", {0, 3, 0, 0, 1, 0}},
        {"reply_sealed", {0, 3, 0.5, 0, 0, 0}},
        {"reply_attacker", {0, 3, 0, 0.5, 0, 0}},
        {"reply_proximity", {0, 3, 0, 0, 0, 0.2}},
        {"escape_reply_attacker", {0.5, 3, 0, 0.5, 0, 0}},
    };
    const auto tuning = make_problems(193, 60);
    const auto holdout = make_problems(19300, 60);
    std::cout << "profile tuning/" << tuning.size() << " holdout/" << holdout.size() << '\n';
    for (const Profile& profile : profiles)
        std::cout << profile.name << ' ' << count_solved(tuning, profile.weights) << ' '
                  << count_solved(holdout, profile.weights) << std::endl;
    return 0;
}
