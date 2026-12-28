#include "internal.hpp"

#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>

namespace kadoka::memo {

namespace {

/*
{
  "責務": { "policy_key": "手数を除いた局面の鍵" },
  "引数": { "position": "局面" },
  "戻り値": { "key": "盤面・手番・持ち駒の SFEN" }
}
*/
std::string policy_key(const shogi::Position& position) {
    const std::string sfen = position.to_sfen();
    return sfen.substr(0, sfen.find_last_of(' '));
}

/*
{
  "責務": { "play_game": "方策と相手の1局を進める" },
  "引数": {
    "policy": "方策", "opponent": "相手", "black": "方策が先手か", "rng": "乱数",
    "max_plies": "打ち切り手数", "used": "方策が指した局面と手の出力"
  },
  "戻り値": { "score": "勝ち1、負け-1、引き分けと打ち切り0" }
}
*/
int play_game(const MemoPolicy& policy, Opponent& opponent, bool black, std::mt19937_64& rng, unsigned max_plies,
              std::vector<std::pair<std::string, std::string>>* used) {
    const shogi::Color side = black ? shogi::Color::Black : shogi::Color::White;
    std::vector<shogi::Position> positions{shogi::Position::startpos()};
    for (unsigned ply = 0; ply < max_plies; ++ply) {
        if (const auto end = detail::game_end(positions)) {
            return !end->has_value() ? 0 : **end == side ? 1 : -1;
        }
        const shogi::Position& position = positions.back();
        shogi::Move move;
        if (position.side_to_move() == side) {
            move = policy.choose(position);
            if (used != nullptr) {
                used->emplace_back(policy_key(position), shogi::move_to_usi(move));
            }
        } else {
            move = opponent.reply(position, shogi::generate_legal_moves(position), rng);
        }
        positions.push_back(position.after_move(move));
    }
    return 0;
}

} // namespace

MemoPolicy MemoPolicy::clone_from(const MemoArchive& archive, bool include_external) {
    MemoPolicy policy;
    for (const auto& [key, cell] : archive.cells()) {
        for (const CellRecord& record : cell.representatives) {
            if (record.outcome == Outcome::loss || (!include_external && record.source == Source::external_seed)) {
                continue;
            }
            const double weight = (record.outcome == Outcome::win ? 1.0 : 0.1) * record.robustness; // 仮の値（#441）
            if (weight <= 0.0) {
                continue;
            }
            const Replay replay = restore_record(record);
            const shogi::Color side = record.explorer_black ? shogi::Color::Black : shogi::Color::White;
            for (std::size_t i = 0; i < record.moves_usi.size(); ++i) {
                if (replay.positions[i].side_to_move() == side) {
                    policy.weights_[policy_key(replay.positions[i])][record.moves_usi[i]] += weight;
                }
            }
        }
    }
    return policy;
}

shogi::Move MemoPolicy::choose(const shogi::Position& position) const {
    const auto legal = shogi::generate_legal_moves(position);
    if (legal.empty()) {
        return {};
    }
    const auto known = weights_.find(policy_key(position));
    std::size_t best = 0;
    double best_weight = -1.0;
    int best_gain = -1;
    for (std::size_t i = 0; i < legal.size(); ++i) {
        double weight = 0.0;
        if (known != weights_.end()) {
            const auto it = known->second.find(shogi::move_to_usi(legal[i]));
            weight = it == known->second.end() ? 0.0 : it->second;
        }
        const int gain = detail::move_gain(position, legal[i]);
        if (weight > best_weight || (weight == best_weight && gain > best_gain)) {
            best = i;
            best_weight = weight;
            best_gain = gain;
        }
    }
    return legal[best];
}

void MemoPolicy::finetune(Opponent& opponent, unsigned games, std::uint64_t seed, unsigned max_plies) {
    std::mt19937_64 rng(seed);
    for (unsigned game = 0; game < games; ++game) {
        std::vector<std::pair<std::string, std::string>> used;
        const int score = play_game(*this, opponent, game % 2 == 0, rng, max_plies, &used);
        for (const auto& [key, move] : used) {
            double& weight = weights_[key][move];
            weight = std::max(0.0, weight + 0.1 * score); // 仮の値（#441）
        }
    }
}

std::string MemoPolicy::serialize() const {
    std::string out;
    detail::put(out, "kadoka.memo_policy.v1");
    detail::put(out, std::to_string(weights_.size()));
    for (const auto& [key, moves] : weights_) {
        detail::put(out, key);
        detail::put(out, std::to_string(moves.size()));
        for (const auto& [move, weight] : moves) {
            detail::put(out, move);
            detail::put(out, detail::real_text(weight));
        }
    }
    return out;
}

MemoPolicy MemoPolicy::deserialize(std::string_view bytes) {
    detail::Reader in{bytes};
    if (in.text() != "kadoka.memo_policy.v1") {
        throw std::invalid_argument("memo: unsupported policy format");
    }
    MemoPolicy policy;
    const std::uint64_t positions = in.number();
    for (std::uint64_t p = 0; p < positions; ++p) {
        auto& moves = policy.weights_[in.text()];
        const std::uint64_t count = in.number();
        for (std::uint64_t i = 0; i < count; ++i) {
            const std::string move = in.text();
            moves[move] = in.real();
        }
    }
    if (!in.rest.empty()) {
        throw std::invalid_argument("memo: trailing data in policy");
    }
    return policy;
}

MatchTally play_match(const MemoPolicy& policy, Opponent& opponent, unsigned games, std::uint64_t seed,
                      unsigned max_plies) {
    std::mt19937_64 rng(seed);
    MatchTally tally;
    for (unsigned game = 0; game < games; ++game) {
        const int score = play_game(policy, opponent, game % 2 == 0, rng, max_plies, nullptr);
        ++tally.games;
        tally.wins += score > 0 ? 1 : 0;
        tally.losses += score < 0 ? 1 : 0;
        tally.draws += score == 0 ? 1 : 0;
    }
    return tally;
}

std::string MemoEngine::name() const {
    return "誰かのメモ帳";
}

shogi::SearchResult MemoEngine::search(const shogi::Position& position, const shogi::SearchLimits&) {
    shogi::SearchResult result;
    if (shogi::generate_legal_moves(position).empty()) {
        result.action = shogi::EngineAction::Resign;
        return result;
    }
    result.best_move = policy_.choose(position);
    result.info = "memo fixed policy";
    return result;
}

void run_usi(std::istream& in, std::ostream& out, std::ostream& error) {
    MemoPolicy policy;
    shogi::Position position = shogi::Position::startpos();
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream words(line);
        std::string command;
        words >> command;
        try {
            if (command == "usi") {
                out << "id name 誰かのメモ帳\nid author Tomiya\n"
                    << "option name PolicyFile type filename default <empty>\nusiok\n";
            } else if (command == "isready") {
                out << "readyok\n";
            } else if (command == "usinewgame") {
                position = shogi::Position::startpos();
            } else if (command == "setoption") {
                std::string name_word, name, value_word, path;
                words >> name_word >> name >> value_word;
                std::getline(words >> std::ws, path);
                if (name == "PolicyFile" && value_word == "value") {
                    std::ifstream file(path, std::ios::binary);
                    if (!file) {
                        throw std::invalid_argument("memo: cannot open policy file");
                    }
                    const std::string bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
                    policy = MemoPolicy::deserialize(bytes);
                }
            } else if (command == "position") {
                std::string kind, token, sfen;
                words >> kind;
                if (kind == "sfen") {
                    for (int i = 0; i < 4 && words >> token; ++i) {
                        sfen += (i == 0 ? "" : " ") + token;
                    }
                } else if (kind != "startpos") {
                    throw std::invalid_argument("memo: unknown position kind");
                }
                std::vector<std::string> moves;
                while (words >> token) {
                    if (token != "moves") {
                        moves.push_back(token);
                    }
                }
                position = replay_moves(sfen, moves).positions.back();
            } else if (command == "go") {
                const auto result = MemoEngine{policy}.search(position, {});
                out << "bestmove "
                    << (result.action == shogi::EngineAction::Resign ? "resign" : shogi::move_to_usi(result.best_move))
                    << '\n';
            } else if (command == "quit") {
                break;
            }
        } catch (const std::exception& problem) {
            error << problem.what() << '\n';
        }
        out.flush();
    }
}

best::ParticipantId register_memo_participant(best::ParticipantRegistry& registry, const std::string& model_version,
                                              const RunnerConfig& config) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = "memo_notebook";
    participant.layer = best::LayerType::raw;
    participant.model_id = "dareka-no-memo";
    participant.model_version = model_version;
    participant.search_config_hash = config.hash();
    participant.orchestrator_config_hash = best::compute_config_hash({{"orchestrator", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"time_control", "none"}});
    participant.id = best::participant_id(participant);
    registry.register_participant(participant);
    return participant.id;
}

model_registry::ModelManifest make_model_manifest(const std::string& model_version, const std::string& artifact_sha256,
                                                  const std::string& license, const std::string& source_reference) {
    model_registry::ModelManifest manifest;
    manifest.model_id = "kadoka.shogi.dareka-no-memo";
    manifest.model_version = model_version;
    manifest.model_type = "policy";
    manifest.artifact_format = "kadoka.memo_policy";
    manifest.artifact_sha256 = artifact_sha256;
    manifest.source_kind = "user_trained";
    manifest.source_reference = source_reference;
    manifest.license = license;
    manifest.runtime_id = "kadoka_shogi_runtime";
    manifest.min_memory_mb = 256; // 仮の値（#441）
    model_registry::validate_manifest(manifest);
    return manifest;
}

best::GateDecisionKind ChampionSlot::apply(const best::GateInput& input) {
    if (input.champion.model.id != current().id || input.champion.model.version != current().version) {
        throw std::invalid_argument("memo: champion in gate input is not the current champion");
    }
    const auto evaluation = best::evaluate_champion_gate(input);
    if (!evaluation.decision) {
        throw std::invalid_argument("memo: invalid champion gate input");
    }
    history_.append(*evaluation.decision);
    if (evaluation.decision->decision == best::GateDecisionKind::promote) {
        versions_.push_back(input.candidate.model);
    }
    return evaluation.decision->decision;
}

bool ChampionSlot::rollback() {
    if (versions_.size() < 2) {
        return false;
    }
    versions_.pop_back();
    return true;
}

} // namespace kadoka::memo
