#include "kadoka/evaluation_program/match_fitness.hpp"

#include "kadoka/evaluation_program/mutation.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <vector>

namespace kadoka::evaluation_program {
namespace {

using shogi::Color;
using shogi::Position;

/*
{
  "責務": {
    "candidate_color": "candidate が先手かどうかから手番の色を返す"
  },
  "処理": [
    "1: 先手なら Black、後手なら White を返す"
  ],
  "引数": {
    "candidate_is_black": "candidate が先手か"
  },
  "戻り値": {
    "color": "candidate の色"
  },
  "副作用": {},
  "エラー": {}
}
*/
Color candidate_color(const bool candidate_is_black) {
    return candidate_is_black ? Color::Black : Color::White;
}

/*
{
  "責務": {
    "program_opponents": "式の適応度に使う相手（駒の価値の差・玉安全点の差の2種）を作る"
  },
  "処理": [
    "1: 相手の評価関数を2つ作る"
  ],
  "引数": {},
  "戻り値": {
    "opponents": "相手の評価関数"
  },
  "副作用": {},
  "エラー": {}
}
*/
std::vector<std::unique_ptr<alpha_beta::Evaluator>> program_opponents() {
    std::vector<std::unique_ptr<alpha_beta::Evaluator>> opponents;
    opponents.push_back(std::make_unique<alpha_beta::MaterialEvaluator>());
    opponents.push_back(std::make_unique<alpha_beta::KingSafetyEvaluator>());
    return opponents;
}

} // namespace

/*
{
  "責務": {
    "make_openings": "平手から乱順の合法手で進めた開始局面を、種から決定的に作る"
  },
  "処理": [
    "1: 平手から指定の手数だけ乱順の合法手を指す",
    "2: 終局した局面は捨てる",
    "3: 指定の数になるまで別の乱順を試す"
  ],
  "引数": {
    "count": "開始局面の数",
    "plies": "手数",
    "seed": "種"
  },
  "戻り値": {
    "openings": "開始局面の列"
  },
  "副作用": {},
  "エラー": [
    "試行の上限に達したら、その時点までの局面を返す（空もありうる）"
  ]
}
*/
std::vector<Position> make_openings(const int count, const int plies, const std::uint64_t seed) {
    std::vector<Position> openings;
    SplitMix64 rng(seed);
    // 終局や手詰まりで捨てられても止まらないよう、試行の上限を設ける。
    const int attempt_limit = count * 10;
    for (int attempt = 0; attempt < attempt_limit && static_cast<int>(openings.size()) < count; ++attempt) {
        Position position = Position::startpos();
        bool playable = true;
        for (int ply = 0; ply < plies && playable; ++ply) {
            const auto moves = shogi::generate_legal_moves(position);
            if (moves.empty()) {
                playable = false;
                break;
            }
            position = position.after_move(moves[static_cast<std::size_t>(rng.below(moves.size()))]);
        }
        if (playable && shogi::adjudicate_terminal_position(position).status == shogi::TerminalPositionStatus::Ongoing)
            openings.push_back(position);
    }
    return openings;
}

/*
{
  "責務": {
    "play_game": "1局を指し、評価関数 candidate 側の得点（勝ち1・引き分け0.5・負け0）を返す"
  },
  "処理": [
    "1: 手番の評価関数を選ぶ",
    "2: 探索で最善手を選ぶ",
    "3: 終局を判定する",
    "4: 手数上限で引き分けにする"
  ],
  "引数": {
    "candidate": "評価対象",
    "opponent": "相手",
    "start": "開始局面",
    "candidate_is_black": "candidate が先手か",
    "config": "対局の条件"
  },
  "戻り値": {
    "score": "candidate の得点"
  },
  "副作用": {},
  "エラー": [
    "なし（探索に手が無い局面は手番側の負けとして扱う）"
  ]
}
*/
double play_game(const alpha_beta::Evaluator& candidate, const alpha_beta::Evaluator& opponent, const Position& start,
                 const bool candidate_is_black, const MatchConfig& config) {
    const Color candidate_side = candidate_color(candidate_is_black);
    Position position = start;
    alpha_beta::SearchOptions options;
    options.max_depth = config.search_depth;
    options.node_limit = config.node_limit;

    for (int ply = 0; ply < config.max_plies; ++ply) {
        const auto terminal = shogi::adjudicate_terminal_position(position);
        if (terminal.status != shogi::TerminalPositionStatus::Ongoing) {
            if (!terminal.winner)
                return 0.5;
            return *terminal.winner == candidate_side ? 1.0 : 0.0;
        }

        const Color mover = position.side_to_move();
        const alpha_beta::Evaluator& evaluator = mover == candidate_side ? candidate : opponent;
        const auto result = alpha_beta::AlphaBetaSearch(evaluator).search(position, options);
        if (!result.best_move) {
            // 指せる手が無い側の負け（終局判定と一致しない場合の保険）。
            return mover == candidate_side ? 0.0 : 1.0;
        }
        position = position.after_move(*result.best_move);
    }
    // 手数上限に達したら引き分けにする。
    return 0.5;
}

/*
{
  "責務": {
    "win_rate": "開始局面ごとに先後を入れ替えて対局し、candidate の平均得点を返す"
  },
  "処理": [
    "1: 開始局面ごとに2局（先後入替え）を指す",
    "2: 得点を合計する",
    "3: 局数で割る"
  ],
  "引数": {
    "candidate": "評価対象",
    "opponent": "相手",
    "openings": "開始局面",
    "config": "対局の条件"
  },
  "戻り値": {
    "rate": "平均得点（0以上1以下）。局が無ければ0.5"
  },
  "副作用": {},
  "エラー": {}
}
*/
double win_rate(const alpha_beta::Evaluator& candidate, const alpha_beta::Evaluator& opponent,
                const std::vector<Position>& openings, const MatchConfig& config) {
    if (openings.empty())
        return 0.5;
    double total = 0.0;
    for (const auto& start : openings) {
        total += play_game(candidate, opponent, start, true, config);
        total += play_game(candidate, opponent, start, false, config);
    }
    return total / static_cast<double>(2 * openings.size());
}

/*
{
  "責務": {
    "program_fitness": "評価式の適応度（複数の相手への平均勝率）を返す"
  },
  "処理": [
    "1: 式を評価関数にする",
    "2: 相手ごとに win_rate を求める",
    "3: 相手の数で平均する"
  ],
  "引数": {
    "program": "検査済みの式",
    "openings": "開始局面",
    "config": "対局の条件"
  },
  "戻り値": {
    "fitness": "0以上1以下の適応度"
  },
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "式が検査に通らない場合は"
  }
}
*/
double program_fitness(const Node& program, const std::vector<Position>& openings, const MatchConfig& config) {
    const ProgramEvaluator candidate(program);
    const auto opponents = program_opponents();
    double total = 0.0;
    for (const auto& opponent : opponents)
        total += win_rate(candidate, *opponent, openings, config);
    return total / static_cast<double>(opponents.size());
}

/*
{
  "責務": {
    "held_out_rate": "学習に使っていない開始局面（別の種）で、式の平均勝率を返す（過適合の検査）"
  },
  "処理": [
    "1: 学習と別の種で開始局面を作る",
    "2: program_fitness と同じ相手で対局する"
  ],
  "引数": {
    "program": "検査済みの式",
    "config": "対局の条件",
    "held_out_seed": "検査用の種"
  },
  "戻り値": {
    "rate": "検査用の開始局面での平均勝率"
  },
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "式が検査に通らない場合、または held_out_seed が config.seed と同じ場合は"
  }
}
*/
double held_out_rate(const Node& program, const MatchConfig& config, const std::uint64_t held_out_seed) {
    if (held_out_seed == config.seed)
        throw std::invalid_argument("検査用の種は学習の種と別にしてください");
    const auto openings = make_openings(config.opening_count, config.opening_plies, held_out_seed);
    return program_fitness(program, openings, config);
}

} // namespace kadoka::evaluation_program
