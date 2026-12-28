#include "kadoka/runtime/process_ai_backend.hpp"

#include "persistent_process.hpp"

#include <chrono>
#include <cstdint>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::runtime {
namespace {

std::string build_request(
    std::size_t request_id,
    const Position& position,
    const SearchLimits& limits) {
    std::ostringstream out;
    out << "request " << request_id << '\n';
    out << "sfen " << position.to_sfen() << '\n';
    out << "time_ms ";
    if (limits.time_limit.has_value()) {
        out << limits.time_limit->count();
    } else {
        out << -1;
    }
    out << '\n';

    out << "nodes ";
    if (limits.node_limit.has_value()) {
        out << *limits.node_limit;
    } else {
        out << -1;
    }
    out << '\n';

    out << "depth ";
    if (limits.depth_limit.has_value()) {
        out << *limits.depth_limit;
    } else {
        out << -1;
    }
    out << '\n';
    out << "end\n";
    return out.str();
}

std::string build_mutual_impasse_offer_request(
    std::size_t request_id,
    const Position& position) {
    std::ostringstream out;
    out << "request " << request_id << '\n';
    out << "interaction mutual_impasse_offer\n";
    out << "sfen " << position.to_sfen() << '\n';
    out << "end\n";
    return out.str();
}

Square checked_square(int file, int rank) {
    if (file < 1 || file > 9 || rank < 1 || rank > 9) {
        throw std::runtime_error("external AI response contains out-of-range square");
    }
    return Square{
        static_cast<std::uint8_t>(file),
        static_cast<std::uint8_t>(rank),
    };
}

PieceType parse_drop_piece(const std::string& code) {
    if (code == "P") return PieceType::Pawn;
    if (code == "L") return PieceType::Lance;
    if (code == "N") return PieceType::Knight;
    if (code == "S") return PieceType::Silver;
    if (code == "G") return PieceType::Gold;
    if (code == "B") return PieceType::Bishop;
    if (code == "R") return PieceType::Rook;
    throw std::runtime_error("external AI response contains invalid drop piece");
}

SearchResult parse_response(
    std::size_t expected_request_id,
    const std::vector<std::string>& lines) {
    if (lines.empty()) {
        throw std::runtime_error("external AI returned an empty response");
    }

    {
        std::istringstream first(lines.front());
        std::string kind;
        std::size_t request_id = 0;
        if (!(first >> kind >> request_id)
            || kind != "result"
            || request_id != expected_request_id) {
            throw std::runtime_error("external AI response has invalid request id");
        }
    }

    SearchResult result;
    bool has_decision = false;

    for (std::size_t index = 1; index < lines.size(); ++index) {
        std::istringstream parser(lines[index]);
        std::string kind;
        parser >> kind;
        if (kind.empty()) continue;

        if (kind == "move") {
            if (has_decision) {
                throw std::runtime_error("external AI response contains multiple decisions");
            }

            std::string move_kind;
            if (!(parser >> move_kind)) {
                throw std::runtime_error("external AI response contains malformed move");
            }

            if (move_kind == "normal") {
                int from_file = 0;
                int from_rank = 0;
                int to_file = 0;
                int to_rank = 0;
                int promote = 0;
                if (!(parser >> from_file >> from_rank >> to_file >> to_rank >> promote)
                    || (promote != 0 && promote != 1)) {
                    throw std::runtime_error("external AI response contains malformed normal move");
                }
                result.best_move.from = checked_square(from_file, from_rank);
                result.best_move.to = checked_square(to_file, to_rank);
                result.best_move.drop_piece = PieceType::None;
                result.best_move.promote = promote != 0;
            } else if (move_kind == "drop") {
                std::string piece;
                int to_file = 0;
                int to_rank = 0;
                if (!(parser >> piece >> to_file >> to_rank)) {
                    throw std::runtime_error("external AI response contains malformed drop move");
                }
                result.best_move.from.reset();
                result.best_move.to = checked_square(to_file, to_rank);
                result.best_move.drop_piece = parse_drop_piece(piece);
                result.best_move.promote = false;
            } else {
                throw std::runtime_error("external AI response contains unknown move kind");
            }
            result.action = EngineAction::Move;
            has_decision = true;
        } else if (kind == "action") {
            if (has_decision) {
                throw std::runtime_error("external AI response contains multiple decisions");
            }

            std::string action;
            if (!(parser >> action)) {
                throw std::runtime_error("external AI response contains malformed action");
            }
            if (action == "resign") {
                result.action = EngineAction::Resign;
            } else if (action == "declare_entering_king") {
                result.action = EngineAction::DeclareEnteringKing;
            } else if (action == "offer_mutual_impasse") {
                result.action = EngineAction::OfferMutualImpasse;
            } else {
                throw std::runtime_error("external AI response contains unknown action");
            }
            has_decision = true;
        } else if (kind == "score_cp") {
            long long value = 0;
            if (!(parser >> value)
                || value < std::numeric_limits<std::int32_t>::min()
                || value > std::numeric_limits<std::int32_t>::max()) {
                throw std::runtime_error("external AI response contains malformed score_cp");
            }
            result.score_cp = static_cast<std::int32_t>(value);
        } else if (kind == "nodes") {
            std::uint64_t value = 0;
            if (!(parser >> value)) {
                throw std::runtime_error("external AI response contains malformed nodes");
            }
            result.nodes = value;
        } else if (kind == "depth") {
            unsigned value = 0;
            if (!(parser >> value)) {
                throw std::runtime_error("external AI response contains malformed depth");
            }
            result.depth = value;
        } else if (kind == "info") {
            std::getline(parser, result.info);
            if (!result.info.empty() && result.info.front() == ' ') {
                result.info.erase(result.info.begin());
            }
        } else {
            throw std::runtime_error("external AI response contains unknown record: " + kind);
        }
    }

    if (!has_decision) {
        throw std::runtime_error("external AI response does not contain a decision");
    }
    return result;
}

MutualImpasseResponse parse_mutual_impasse_response(
    std::size_t expected_request_id,
    const std::vector<std::string>& lines) {
    if (lines.empty()) {
        throw std::runtime_error("external AI returned an empty agreement response");
    }

    {
        std::istringstream first(lines.front());
        std::string kind;
        std::size_t request_id = 0;
        if (!(first >> kind >> request_id)
            || kind != "result"
            || request_id != expected_request_id) {
            throw std::runtime_error("external AI agreement response has invalid request id");
        }
    }

    bool has_response = false;
    MutualImpasseResponse response = MutualImpasseResponse::Decline;
    for (std::size_t index = 1; index < lines.size(); ++index) {
        std::istringstream parser(lines[index]);
        std::string kind;
        parser >> kind;
        if (kind.empty()) continue;

        if (kind != "agreement" || has_response) {
            throw std::runtime_error(
                "external AI agreement response contains invalid record"
            );
        }

        std::string value;
        if (!(parser >> value)) {
            throw std::runtime_error("external AI agreement response is malformed");
        }
        if (value == "accept") {
            response = MutualImpasseResponse::Accept;
        } else if (value == "decline") {
            response = MutualImpasseResponse::Decline;
        } else {
            throw std::runtime_error("external AI agreement response has unknown value");
        }
        has_response = true;
    }

    if (!has_response) {
        throw std::runtime_error("external AI agreement response is missing");
    }
    return response;
}

} // namespace

// {
//   責務: [Impl: AIBackend の独自フレーム通信を常駐子プロセス上で行う],
//   処理: [1: 生成時に --kadoka-session を付けて起動する] [2: 要求を書き、result フレームを読んで解析する],
//   フィールド: [config_: 起動設定] [process_: 子プロセス]
// }
class PersistentProcessAIBackend::Impl {
public:
    explicit Impl(PersistentProcessBackendConfig config)
        : config_(std::move(config)) {
        if (config_.executable.empty()) {
            throw std::invalid_argument("process AI executable must not be empty");
        }
        if (config_.kind != AIBackendKind::ExternalProcess
            && config_.kind != AIBackendKind::Script) {
            throw std::invalid_argument(
                "PersistentProcessAIBackend kind must be external_process or script"
            );
        }
        config_.arguments.push_back("--kadoka-session");
        process_ = std::make_unique<internal_process::PersistentProcess>(config_.executable, config_.arguments);
    }

    SearchResult decide(
        std::size_t request_id,
        const Position& position,
        const SearchLimits& limits) {
        process_->write_all(build_request(request_id, position, limits));
        return parse_response(request_id, read_response(request_id));
    }

    MutualImpasseResponse respond_to_mutual_impasse_offer(
        std::size_t request_id,
        const Position& position) {
        process_->write_all(build_mutual_impasse_offer_request(request_id, position));
        return parse_mutual_impasse_response(
            request_id,
            read_response(request_id)
        );
    }

private:
    std::vector<std::string> read_response(std::size_t request_id) {
        std::vector<std::string> lines;
        const std::string expected = "result " + std::to_string(request_id);
        const std::string first = process_->read_line(config_.response_timeout);
        if (first != expected) {
            throw std::runtime_error(
                "external AI response does not begin with expected result frame"
            );
        }
        lines.push_back(first);

        while (true) {
            const std::string line = process_->read_line(config_.response_timeout);
            if (line == "end") break;
            lines.push_back(line);
        }
        return lines;
    }

    PersistentProcessBackendConfig config_;
    std::unique_ptr<internal_process::PersistentProcess> process_;
};

PersistentProcessAIBackend::PersistentProcessAIBackend(
    PersistentProcessBackendConfig config)
    : config_(std::move(config)),
      impl_(std::make_unique<Impl>(config_)) {}

PersistentProcessAIBackend::~PersistentProcessAIBackend() = default;
PersistentProcessAIBackend::PersistentProcessAIBackend(
    PersistentProcessAIBackend&&) noexcept = default;
PersistentProcessAIBackend& PersistentProcessAIBackend::operator=(
    PersistentProcessAIBackend&&) noexcept = default;

AIBackendKind PersistentProcessAIBackend::kind() const noexcept {
    return config_.kind;
}

std::string PersistentProcessAIBackend::name() const {
    return config_.name;
}

SearchResult PersistentProcessAIBackend::decide(
    const Position& position,
    const SearchLimits& limits) {
    return impl_->decide(next_request_id_++, position, limits);
}

MutualImpasseResponse PersistentProcessAIBackend::respond_to_mutual_impasse_offer(
    const Position& position) {
    return impl_->respond_to_mutual_impasse_offer(
        next_request_id_++,
        position
    );
}

} // namespace kadoka::shogi::runtime
