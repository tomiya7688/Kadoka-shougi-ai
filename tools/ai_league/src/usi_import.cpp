#include "kadoka/league/usi_import.hpp"

#include "kadoka/json/json_document.hpp"

#include <set>
#include <stdexcept>
#include <string>

namespace kadoka::league {

std::vector<UsiGame> parse_usi_games(std::string_view document) {
    namespace json = shogi::json;
    std::vector<UsiGame> games;
    std::set<std::string> numbers;
    while (!document.empty()) {
        const auto newline = document.find('\n');
        const auto line = document.substr(0, newline);
        document.remove_prefix(newline == std::string_view::npos ? document.size() : newline + 1);
        if (line.find_first_not_of(" \t\r") == std::string_view::npos)
            continue;
        json::Node node;
        try {
            node = json::parse(line);
        } catch (const std::exception& error) {
            throw std::invalid_argument(std::string("invalid games.jsonl line: ") + error.what());
        }
        const auto* number = node.find("game");
        const auto* black = node.find("a_is_black");
        const auto* result = node.find("result");
        if (number == nullptr || number->kind != json::Kind::Number || black == nullptr ||
            black->kind != json::Kind::Boolean || result == nullptr || result->kind != json::Kind::String)
            throw std::invalid_argument("games.jsonl record requires game, a_is_black and result");
        if (!numbers.insert(number->text).second)
            throw std::invalid_argument("duplicate game number in games.jsonl");

        GameResult outcome = GameResult::draw;
        if (result->text == "a_win")
            outcome = black->boolean ? GameResult::black_win : GameResult::white_win;
        else if (result->text == "b_win")
            outcome = black->boolean ? GameResult::white_win : GameResult::black_win;
        else if (result->text != "draw")
            throw std::invalid_argument("unknown result in games.jsonl");
        games.push_back({black->boolean, outcome});
    }
    if (games.empty())
        throw std::invalid_argument("games.jsonl has no games");
    return games;
}

RatingStore apply_usi_games(const RatingStore* previous, const best::ParticipantRegistry& registry,
                            const best::ParticipantId& a, const best::ParticipantId& b,
                            const std::vector<UsiGame>& games) {
    if (a == b || registry.find(a) == nullptr || registry.find(b) == nullptr)
        throw std::invalid_argument("two different registered participants are required");

    std::set<std::string> ids;
    for (const auto& [id, participant] : registry.participants())
        ids.insert(id);
    if (previous != nullptr) {
        for (const auto& [id, snapshot] : previous->participants())
            ids.insert(id);
    }
    std::vector<best::ParticipantId> participants;
    for (const auto& id : ids)
        participants.push_back({id});

    RatingStore store(participants);
    if (previous != nullptr) {
        for (const auto& entry : previous->history())
            store.record_result(entry.black, entry.white, entry.result);
    }
    for (const auto& game : games)
        store.record_result(game.a_is_black ? a : b, game.a_is_black ? b : a, game.result);
    return store;
}

} // namespace kadoka::league
