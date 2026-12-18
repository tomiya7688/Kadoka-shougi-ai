#include "kadoka/evaluation_program/match_fitness.hpp"

#include "kadoka/evaluation_program/mutation.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <cmath>
#include <cstdlib>
#include <sstream>
#include <stdexcept>

namespace kadoka::evaluation_program {

namespace {

/*
{
  "責務": {"parse_opening": "開始局面のSFENを局面にする（不正は invalid_argument）"},
  "引数": {"sfen": "開始局面"},
  "戻り値": {"position": "局面"},
  "副作用": {},
  "エラー": {},
  "補足": ["不正な SFEN は std::invalid_argument"]
}
*/
shogi::Position parse_opening(const std::string& sfen) {
    try {
        return shogi::Position::from_sfen(sfen);
    } catch (const std::exception& error) {
        throw std::invalid_argument(std::string("開始局面の SFEN が不正です: ") + error.what());
    }
}

/*
{
  "責務": {"play_game": "1局を指し、subject の得点（勝ち1・引き分け0.5・負け0）を返す"},
  "処理": ["終局なら勝敗を決める", "手番側の評価器で探索して指す", "手数の上限に達したら駒の差で判定する"],
  "引数": {"subject": "評価する側", "reference": "相手", "start": "開始局面", "subject_is_black": "subject が先手か", "settings": "対局の条件"},
  "戻り値": {"points": "subject の得点"},
  "副作用": {},
  "エラー": {}
}
*/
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

std::vector<double> match_points(const alpha_beta::Evaluator& subject, const alpha_beta::Evaluator& reference,
                                 const MatchSettings& settings) {
    if (settings.opening_sfens.empty())
        throw std::invalid_argument("開始局面が1つもありません");
    if (settings.max_plies < 1 || settings.search_depth < 1 || settings.node_limit < 1)
        throw std::invalid_argument("対局の条件は1以上である必要があります");

    std::vector<double> points;
    for (const auto& sfen : settings.opening_sfens) {
        const shogi::Position start = parse_opening(sfen);
        // 先後を入れ替えて2局指し、色の有利を打ち消す
        points.push_back(play_game(subject, reference, start, true, settings));
        points.push_back(play_game(subject, reference, start, false, settings));
    }
    return points;
}

ScoreSummary summarize_points(const std::vector<double>& points) {
    ScoreSummary summary;
    summary.games = points.size();
    if (points.empty())
        return summary;
    double total = 0.0;
    for (const double point : points)
        total += point;
    summary.mean = total / static_cast<double>(points.size());
    if (points.size() > 1) {
        double squares = 0.0;
        for (const double point : points)
            squares += (point - summary.mean) * (point - summary.mean);
        const double variance = squares / static_cast<double>(points.size() - 1);
        summary.standard_error = std::sqrt(variance / static_cast<double>(points.size()));
    }
    return summary;
}

double match_score(const alpha_beta::Evaluator& subject, const alpha_beta::Evaluator& reference,
                   const MatchSettings& settings) {
    const std::vector<double> points = match_points(subject, reference, settings);
    return summarize_points(points).mean;
}

std::vector<LeagueResult> parse_league_results(std::string_view text) {
    // 形式: 1行目 "kadoka.league_results.v1"、以後 "相手ID\t局数\t得点" の行（LF 区切り、末尾改行必須）
    const std::string header = "kadoka.league_results.v1";
    if (text.empty() || text.back() != '\n')
        throw std::invalid_argument("League 結果は末尾の改行が必要です");
    std::istringstream stream{std::string(text)};
    std::string line;
    if (!std::getline(stream, line) || line != header)
        throw std::invalid_argument("League 結果のヘッダーが不正です");
    std::vector<LeagueResult> results;
    std::vector<std::string> seen;
    while (std::getline(stream, line)) {
        const auto first = line.find('\t');
        const auto second = first == std::string::npos ? std::string::npos : line.find('\t', first + 1);
        if (second == std::string::npos || line.find('\t', second + 1) != std::string::npos)
            throw std::invalid_argument("League 結果の列数が不正です");
        LeagueResult result;
        result.opponent_id = line.substr(0, first);
        if (result.opponent_id.empty() || result.opponent_id.find(' ') != std::string::npos)
            throw std::invalid_argument("相手の識別子が不正です");
        const std::string games_text = line.substr(first + 1, second - first - 1);
        const std::string points_text = line.substr(second + 1);
        char* end = nullptr;
        const long long games = std::strtoll(games_text.c_str(), &end, 10);
        if (games_text.empty() || *end != '\0' || games < 1)
            throw std::invalid_argument("局数は1以上の整数である必要があります");
        result.games = static_cast<std::size_t>(games);
        result.points = std::strtod(points_text.c_str(), &end);
        if (points_text.empty() || *end != '\0' || !std::isfinite(result.points))
            throw std::invalid_argument("得点が数値ではありません");
        if (result.points < 0.0 || result.points > static_cast<double>(result.games))
            throw std::invalid_argument("得点は0以上で局数以下である必要があります");
        if (std::fmod(result.points * 2.0, 1.0) != 0.0)
            throw std::invalid_argument("得点は0.5刻みである必要があります");
        for (const auto& id : seen) {
            if (id == result.opponent_id)
                throw std::invalid_argument("相手の行が重複しています");
        }
        seen.push_back(result.opponent_id);
        results.push_back(result);
    }
    return results;
}

double league_score(const std::vector<LeagueResult>& results) {
    if (results.empty())
        throw std::invalid_argument("League の結果が空です");
    double points = 0.0;
    std::size_t games = 0;
    for (const auto& result : results) {
        points += result.points;
        games += result.games;
    }
    return points / static_cast<double>(games);
}

std::vector<std::string> procedural_openings(std::uint64_t seed, std::size_t count, int plies) {
    std::vector<std::string> sfens;
    SplitMix64 rng(seed);
    for (std::size_t i = 0; i < count; ++i) {
        shogi::Position position = shogi::Position::startpos();
        for (int ply = 0; ply < plies; ++ply) {
            const auto legal = shogi::generate_legal_moves(position);
            if (legal.empty())
                break;
            position = position.after_move(legal[static_cast<std::size_t>(rng.below(legal.size()))]);
        }
        sfens.push_back(position.to_sfen());
    }
    return sfens;
}

} // namespace kadoka::evaluation_program
