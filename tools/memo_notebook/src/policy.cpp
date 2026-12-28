#include "kadoka/memo/policy.hpp"

#include "kadoka/memo/training.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace kadoka::memo {

std::string MemoPolicy::serialize() const {
    std::ostringstream out;
    out << "kadoka.memo_policy 1\n" << std::setprecision(17);
    for (const auto& [position, moves] : weights) {
        for (const auto& [move, weight] : moves)
            out << std::quoted(position) << ' ' << move << ' ' << weight << '\n';
    }
    return out.str();
}

MemoPolicy MemoPolicy::deserialize(std::string_view data) {
    std::istringstream in{std::string(data)};
    std::string magic;
    int version = 0;
    if (!(in >> magic >> version) || magic != "kadoka.memo_policy" || version != 1)
        throw std::invalid_argument("unknown memo policy format");
    MemoPolicy policy;
    std::string position;
    while (in >> std::quoted(position)) {
        std::string move;
        double weight = 0.0;
        if (!(in >> move >> weight))
            throw std::invalid_argument("broken memo policy");
        policy.weights[position][move] = weight;
    }
    if (!in.eof())
        throw std::invalid_argument("broken memo policy");
    return policy;
}

MemoEngine::MemoEngine(MemoPolicy policy) : policy_(std::move(policy)) {}

std::string MemoEngine::name() const {
    return "memo_notebook";
}

shogi::SearchResult MemoEngine::search(const shogi::Position& position, const shogi::SearchLimits&) {
    shogi::SearchResult result;
    const auto legal = shogi::generate_legal_moves(position);
    if (legal.empty()) {
        result.action = shogi::EngineAction::Resign;
        return result;
    }
    const auto found = policy_.weights.find(position_key(position));
    double best = 0.0;
    if (found != policy_.weights.end()) {
        for (const auto& move : legal) {
            const auto weight = found->second.find(shogi::move_to_usi(move));
            if (weight != found->second.end() && weight->second > best) {
                best = weight->second;
                result.best_move = move;
                result.info = "policy";
            }
        }
    }
    if (result.info.empty()) {
        std::mt19937_64 random(fingerprint(position.to_sfen()));
        result.best_move = legal[material_opponent().choose(position, legal, random)];
        result.info = "fallback";
    }
    result.nodes = legal.size();
    result.depth = 1;
    return result;
}

void run_usi(std::istream& in, std::ostream& out, shogi::Engine& engine) {
    shogi::Position position = shogi::Position::startpos();
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream words(line);
        std::string command;
        words >> command;
        if (command == "usi") {
            out << "id name Kadoka Memo Notebook\nid author Tomiya\nusiok\n";
        } else if (command == "isready") {
            out << "readyok\n";
        } else if (command == "position") {
            std::string kind;
            std::string word;
            words >> kind;
            try {
                shogi::Position current = shogi::Position::startpos();
                if (kind == "sfen") {
                    std::string board, side, hand, ply;
                    words >> board >> side >> hand >> ply;
                    current = shogi::Position::from_sfen(board + ' ' + side + ' ' + hand + ' ' + ply);
                } else if (kind != "startpos") {
                    continue;
                }
                bool valid = true;
                while (valid && words >> word) {
                    if (word == "moves")
                        continue;
                    const auto move = shogi::move_from_usi(current, word);
                    valid = move.has_value();
                    if (valid)
                        current = current.after_move(*move);
                }
                // 不正なpositionは無視して直前の局面を保つ。
                if (valid)
                    position = current;
            } catch (const std::exception& error) {
                out << "info string " << error.what() << '\n';
            }
        } else if (command == "go") {
            const auto result = engine.search(position, {});
            out << "bestmove "
                << (result.action == shogi::EngineAction::Move ? shogi::move_to_usi(result.best_move) : "resign")
                << '\n';
        } else if (command == "quit") {
            return;
        }
        out.flush();
    }
}

} // namespace kadoka::memo
