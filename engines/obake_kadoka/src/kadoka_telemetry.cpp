#include "kadoka/obake_kadoka/kadoka_telemetry.hpp"

#include "kadoka/obake_kadoka/kadoka_move_util.hpp"

#include <string>

namespace kadoka::shogi::obake_kadoka {

std::string serialize_rejected_jsonl(const std::vector<KadokaRejectedRecord>& records) {
    std::string out;
    for (const KadokaRejectedRecord& record : records) {
        out +=
            "{\"schema\":\"kadoka.obake_rejected\",\"version\":1,\"game_index\":" + std::to_string(record.game_index) +
            ",\"decision_cycle\":" + std::to_string(record.decision_cycle) +
            ",\"retry_index\":" + std::to_string(record.retry_index) + ",\"ply\":" + std::to_string(record.ply) +
            ",\"usi\":\"" + record.usi + "\"}\n";
    }
    return out;
}

std::string serialize_legal_game_jsonl(const std::vector<Move>& accepted, std::uint64_t game_index) {
    std::string out;
    for (std::size_t index = 0; index < accepted.size(); ++index) {
        out += "{\"schema\":\"kadoka.obake_legal_move\",\"version\":1,\"game_index\":" + std::to_string(game_index) +
               ",\"ply_index\":" + std::to_string(index) + ",\"usi\":\"" + move_usi(accepted[index]) + "\"}\n";
    }
    return out;
}

} // namespace kadoka::shogi::obake_kadoka
