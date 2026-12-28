#include "kadoka/mine_fox/kifu_import.hpp"

#include "kadoka/usi.hpp"

#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::mine_fox {

namespace {

/*
{
  "責務": { "parse_game": "棋譜1行を検証して経験列へ変える" },
  "引数": { "line": "1局ぶんの行", "model_version": "経験へ記録する版" },
  "戻り値": { "trajectory": "指した順の経験" },
  "エラー": { "std::invalid_argument": "形式不正、不正な局面、合法でない着手" }
}
*/
std::vector<PositionExperience> parse_game(const std::string& line, const std::string& model_version) {
    std::istringstream in(line);
    std::string head;
    in >> head;
    std::string sfen;
    if (head == "sfen") {
        for (int field = 0; field < 4; ++field) {
            std::string token;
            if (!(in >> token)) {
                throw std::invalid_argument("kifu: sfen needs four fields");
            }
            sfen += (field == 0 ? "" : " ") + token;
        }
    } else if (head != "startpos") {
        throw std::invalid_argument("kifu: line must start with startpos or sfen");
    }
    Position position = head == "sfen" ? Position::from_sfen(sfen) : Position::startpos();

    std::vector<std::string> tokens;
    for (std::string token; in >> token;) {
        tokens.push_back(std::move(token));
    }
    if (tokens.size() < 2 || tokens[tokens.size() - 2] != "result") {
        throw std::invalid_argument("kifu: line must end with result black|white|draw");
    }
    const std::string& result = tokens.back();
    if (result != "black" && result != "white" && result != "draw") {
        throw std::invalid_argument("kifu: unknown result");
    }
    const std::size_t move_end = tokens.size() - 2;
    if (move_end > 0 && tokens.front() != "moves") {
        throw std::invalid_argument("kifu: expected moves");
    }

    std::vector<PositionExperience> trajectory;
    for (std::size_t index = 1; index < move_end; ++index) {
        const std::optional<Move> move = move_from_usi(position, tokens[index]);
        if (!move) {
            throw std::invalid_argument("kifu: illegal move " + tokens[index]);
        }
        PositionExperience experience;
        experience.position_key = make_position_key(position);
        experience.selected_action = tokens[index];
        if (result != "draw") {
            const bool black_won = result == "black";
            experience.outcome = (position.side_to_move() == Color::Black) == black_won ? 1.0 : 0.0;
        }
        experience.source = ExperienceSource::External;
        experience.model_version = model_version;
        position = position.after_move(*move);
        experience.next_position_key = make_position_key(position);
        trajectory.push_back(std::move(experience));
    }
    if (!trajectory.empty()) {
        trajectory.back().terminal = true;
    }
    return trajectory;
}

} // namespace

/*
{
  "責務": { "import_external_games": "全局を検証してから学習する" },
  "引数": { "store": "学習対象", "learner": "learner", "text": "棋譜テキスト" },
  "戻り値": { "report": "取り込み件数" },
  "エラー": { "std::invalid_argument": "不正な行がある" }
}
*/
ImportReport import_external_games(ExperienceStore& store, ValueLearner& learner, std::string_view text) {
    std::istringstream lines{std::string(text)};
    std::vector<std::vector<PositionExperience>> games;
    for (std::string line; std::getline(lines, line);) {
        const std::size_t first = line.find_first_not_of(" \t\r");
        if (first == std::string::npos || line[first] == '#') {
            continue;
        }
        games.push_back(parse_game(line, store.model_version()));
    }
    ImportReport report;
    for (const std::vector<PositionExperience>& game : games) {
        learner.learn(store, game);
        ++report.games;
        report.experiences += game.size();
    }
    return report;
}

} // namespace kadoka::shogi::mine_fox
