#include "kadoka/trend_machine/trend_machine.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::trend_machine {

namespace {

/*
{
  "責務": { "random_index": "seed から決まる乱数列で、[0, count) の一様な添字を返す" },
  "処理": [
    "std::mt19937_64 の生成値を使う",
    "剰余の偏りを避けるため、割り切れない端の値は棄却して引き直す（std::uniform_int_distribution は処理系依存のため使わない）"
  ],
  "引数": {
    "engine": "乱数列の状態",
    "count": "添字の個数。1 以上であること"
  },
  "戻り値": { "index": "0 以上 count 未満の添字" },
  "副作用": { "engine": "乱数列を進める" }
}
*/
std::size_t random_index(std::mt19937_64& engine, std::size_t count) {
    const std::uint64_t range = static_cast<std::uint64_t>(count);
    const std::uint64_t threshold = (0ULL - range) % range;
    while (true) {
        const std::uint64_t value = engine();
        if (value >= threshold) {
            return static_cast<std::size_t>(value % range);
        }
    }
}

} // namespace

std::string canonical_position_key(const Position& position) {
    std::string key;
    key.reserve(512);
    for (const Piece& piece : position.board()) {
        if (piece.empty()) {
            key += "0,";
            continue;
        }
        key += std::to_string(static_cast<unsigned>(piece.type));
        key += piece.color == Color::Black ? 'b' : 'w';
        key += ',';
    }
    key += '|';
    key += position.side_to_move() == Color::Black ? 'b' : 'w';
    key += '|';
    for (const std::uint8_t count : position.hands().black) {
        key += std::to_string(count);
        key += ',';
    }
    key += '|';
    for (const std::uint8_t count : position.hands().white) {
        key += std::to_string(count);
        key += ',';
    }
    return key;
}

bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

std::uint64_t TrendMemory::observe(const Position& position, const Move& move, std::string_view opponent_id,
                                   std::string_view source_game_id) {
    const std::vector<Move> legal = generate_legal_moves(position);
    const auto found =
        std::find_if(legal.begin(), legal.end(), [&move](const Move& candidate) { return same_move(candidate, move); });
    if (found == legal.end()) {
        throw std::invalid_argument("観測された指し手が局面の合法手に無い");
    }

    TrendObservation observation{};
    observation.position_key = canonical_position_key(position);
    observation.move = *found;
    observation.sequence_id = next_sequence_;
    observation.opponent_id = std::string(opponent_id);
    observation.source_game_id = std::string(source_game_id);

    log_.push_back(observation);
    index_observation(log_.back());
    ++next_sequence_;
    return observation.sequence_id;
}

std::optional<TrendObservation> TrendMemory::latest(const Position& position, TrendScope scope,
                                                    std::string_view opponent_id) const {
    const std::string key = canonical_position_key(position);
    if (scope == TrendScope::Global) {
        const auto found = global_latest_.find(key);
        if (found == global_latest_.end()) {
            return std::nullopt;
        }
        return found->second;
    }
    const auto found = opponent_latest_.find(std::make_pair(key, std::string(opponent_id)));
    if (found == opponent_latest_.end()) {
        return std::nullopt;
    }
    return found->second;
}

std::size_t TrendMemory::observation_count() const noexcept {
    return log_.size();
}

std::size_t TrendMemory::position_count() const noexcept {
    return global_latest_.size();
}

std::uint64_t TrendMemory::max_sequence_id() const noexcept {
    return next_sequence_ - 1;
}

const std::vector<TrendObservation>& TrendMemory::log() const noexcept {
    return log_;
}

TrendMemory TrendMemory::replay(std::vector<TrendObservation> observations) {
    std::stable_sort(
        observations.begin(), observations.end(),
        [](const TrendObservation& lhs, const TrendObservation& rhs) { return lhs.sequence_id < rhs.sequence_id; });

    TrendMemory memory;
    for (std::size_t index = 0; index < observations.size(); ++index) {
        const std::uint64_t sequence = observations[index].sequence_id;
        if (sequence == 0) {
            throw std::invalid_argument("sequence_id は 1 以上である必要がある");
        }
        if (index > 0 && observations[index - 1].sequence_id == sequence) {
            throw std::invalid_argument("sequence_id が重複している");
        }
        memory.index_observation(observations[index]);
        memory.log_.push_back(observations[index]);
    }
    if (!observations.empty()) {
        memory.next_sequence_ = observations.back().sequence_id + 1;
    }
    return memory;
}

/*
{
  "責務": { "snapshot_upto": "指定の sequence_id 以下の観測だけを持つ DB を作る。過去時点の再現で、未来の観測を混ぜないために使う（Issue #415）" },
  "処理": [
    "log_ のうち sequence_id が max_sequence_id 以下のものを、追記順を保ったまま集める",
    "集めた観測を replay して索引を作り直す"
  ],
  "引数": { "max_sequence_id": "含める最大の sequence_id。0 なら観測を含まない空の DB" },
  "戻り値": { "memory": "過去時点の観測だけを持つ新しい DB" },
  "副作用": { "なし": "元の DB は変更しない" }
}
*/
TrendMemory TrendMemory::snapshot_upto(std::uint64_t max_sequence_id) const {
    std::vector<TrendObservation> prefix;
    for (const TrendObservation& observation : log_) {
        if (observation.sequence_id <= max_sequence_id) {
            prefix.push_back(observation);
        }
    }
    return replay(std::move(prefix));
}

void TrendMemory::index_observation(const TrendObservation& observation) {
    global_latest_[observation.position_key] = observation;
    opponent_latest_[std::make_pair(observation.position_key, observation.opponent_id)] = observation;
}

TrendSelection select_trend_move(const Position& position, const TrendMemory& memory, TrendScope scope,
                                 std::string_view opponent_id, std::uint64_t seed) {
    const std::vector<Move> legal = generate_legal_moves(position);
    if (legal.empty()) {
        throw std::invalid_argument("合法手が無い局面では指し手を選べない");
    }

    TrendSelection selection{};
    const std::optional<TrendObservation> latest = memory.latest(position, scope, opponent_id);
    if (latest.has_value()) {
        selection.trend_age_sequence = memory.max_sequence_id() - latest->sequence_id;
        const auto found = std::find_if(legal.begin(), legal.end(), [&latest](const Move& candidate) {
            return same_move(candidate, latest->move);
        });
        if (found != legal.end()) {
            selection.move = *found;
            selection.reason = "trend_hit";
            return selection;
        }
        selection.reason = "random_illegal_latest";
    } else {
        selection.reason = "random_unobserved";
    }

    std::mt19937_64 engine(seed);
    selection.move = legal[random_index(engine, legal.size())];
    return selection;
}

TrendMachineEngine::TrendMachineEngine(TrendMemory memory, TrendMachineConfig config)
    : memory_(std::move(memory)), config_(std::move(config)) {}

std::string TrendMachineEngine::name() const {
    return std::string(kPureLatestOpponentMoveName);
}

SearchResult TrendMachineEngine::search(const Position& position, const SearchLimits& limits) {
    (void)limits;
    const TrendSelection selection =
        select_trend_move(position, memory_, config_.scope, config_.opponent_id, config_.seed);
    SearchResult result{};
    result.best_move = selection.move;
    result.info = selection.reason;
    return result;
}

TrendMemory& TrendMachineEngine::memory() noexcept {
    return memory_;
}

const TrendMemory& TrendMachineEngine::memory() const noexcept {
    return memory_;
}

void TrendGameCommitBuffer::stage(std::string_view game_id, const Position& position, const Move& move,
                                  std::string_view opponent_id) {
    const std::vector<Move> legal = generate_legal_moves(position);
    const auto found =
        std::find_if(legal.begin(), legal.end(), [&move](const Move& candidate) { return same_move(candidate, move); });
    if (found == legal.end()) {
        throw std::invalid_argument("保留する指し手が局面の合法手に無い");
    }

    auto& queue = pending_[std::string(game_id)];
    queue.push_back(PendingObservation{position, *found, std::string(opponent_id)});
}

std::size_t TrendGameCommitBuffer::commit_game(TrendMemory& memory, std::string_view game_id) {
    const auto found = pending_.find(game_id);
    if (found == pending_.end()) {
        return 0;
    }

    const std::string game(game_id);
    const std::size_t committed = found->second.size();
    for (const PendingObservation& pending : found->second) {
        // 処理: 合法性は stage で照合済みのため、observe の拒否は起きない。
        memory.observe(pending.position, pending.move, pending.opponent_id, game);
    }
    pending_.erase(game);
    return committed;
}

std::size_t TrendGameCommitBuffer::pending_count(std::string_view game_id) const {
    const auto found = pending_.find(game_id);
    if (found == pending_.end()) {
        return 0;
    }
    return found->second.size();
}

// 処理: Registry 登録用の個体を、設定 hash と個体 ID つきで作る（Issue #415 の Pure/Reference 登録）。
kadoka::best::Participant make_trend_machine_participant(const TrendMachineConfig& config) {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = std::string(kPureLatestOpponentMoveName);
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = "trend_machine";
    participant.model_version = "v1";
    const std::string scope = config.scope == TrendScope::Global ? "global" : "per_opponent";
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"scope", scope},
        {"opponent_id", config.opponent_id},
        {"seed", std::to_string(config.seed)},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "not_used"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::shogi::trend_machine
