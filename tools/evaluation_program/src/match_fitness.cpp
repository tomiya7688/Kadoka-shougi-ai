#include "kadoka/evaluation_program/match_fitness.hpp"

#include "kadoka/terminal.hpp"

#include <stdexcept>

namespace kadoka::evaluation_program {

namespace {

// {
//   責務: [parse_opening: 開始局面のSFENを局面にする（不正は invalid_argument）],
//   引数: [sfen: 開始局面],
//   戻り値: [position: 局面],
//   副作用: [なし],
//   エラー: [不正な SFEN は std::invalid_argument]
// }
shogi::Position parse_opening(const std::string& sfen) {
    try {
        return shogi::Position::from_sfen(sfen);
    } catch (const std::exception& error) {
        throw std::invalid_argument(std::string("開始局面の SFEN が不正です: ") + error.what());
    }
}

// {
//   責務: [play_game: 1局を指し、subject の得点（勝ち1・引き分け0.5・負け0）を返す],
//   処理: [1: 終局なら勝敗を決める] [2: 手番側の評価器で探索して指す] [3: 手数の上限に達したら駒の差で判定する],
//   引数: [subject: 評価する側] [reference: 相手] [start: 開始局面] [subject_is_black: subject が先手か] [settings: 対局の条件],
//   戻り値: [points: subject の得点],
//   副作用: [なし],
//   エラー: [なし]
// }
double play_game(const alpha_beta::Evaluator& subject, const alpha_beta::Evaluator& reference,
                 const shogi::Position& start, bool subject_is_black, const MatchSettings& settings) {
    const shogi::Color subject_color = subject_is_black ? shogi::Color::Black : shogi::Color::White;
    shogi::Position position = start;
    alpha_beta::SearchOptions options;
    options.max_depth = settings.search_depth;
    options.node_limit = settings.node_limit;

    for (int ply = 0; ply < settings.max_plies; ++ply) {
        const shogi::TerminalPositionResult terminal = shogi::adjudicate_terminal_position(position);
        if (terminal.status != shogi::TerminalPositionStatus::Ongoing) {
            if (!terminal.loser.has_value())
                return 0.5;
            return *terminal.loser == subject_color ? 0.0 : 1.0;
        }

        const bool subject_to_move = position.side_to_move() == subject_color;
        const alpha_beta::Evaluator& evaluator = subject_to_move ? subject : reference;
        const alpha_beta::SearchResult result = alpha_beta::AlphaBetaSearch(evaluator).search(position, options);
        if (!result.best_move.has_value())
            return subject_to_move ? 0.0 : 1.0;
        position = position.after_move(*result.best_move);
    }

    // 手数の上限: 駒の価値の差（手番側の視点）を subject の視点に直して判定する
    const alpha_beta::MaterialEvaluator material;
    const int side_to_move_view = material.evaluate(position);
    const bool subject_to_move = position.side_to_move() == subject_color;
    const int subject_view = subject_to_move ? side_to_move_view : -side_to_move_view;
    if (subject_view > 0)
        return 1.0;
    if (subject_view < 0)
        return 0.0;
    return 0.5;
}

} // namespace

double match_score(const alpha_beta::Evaluator& subject, const alpha_beta::Evaluator& reference,
                   const MatchSettings& settings) {
    if (settings.opening_sfens.empty())
        throw std::invalid_argument("開始局面が1つもありません");
    if (settings.max_plies < 1 || settings.search_depth < 1 || settings.node_limit < 1)
        throw std::invalid_argument("対局の条件は1以上である必要があります");

    double total = 0.0;
    int games = 0;
    for (const auto& sfen : settings.opening_sfens) {
        const shogi::Position start = parse_opening(sfen);
        // 先後を入れ替えて2局指し、色の有利を打ち消す
        total += play_game(subject, reference, start, true, settings);
        total += play_game(subject, reference, start, false, settings);
        games += 2;
    }
    return total / static_cast<double>(games);
}

} // namespace kadoka::evaluation_program
