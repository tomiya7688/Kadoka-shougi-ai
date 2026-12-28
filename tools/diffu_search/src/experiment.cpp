#include "kadoka/diffu_search/experiment.hpp"

#include "kadoka/best/manifest.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <sstream>
#include <stdexcept>

namespace kadoka::diffu_search {

using shogi::Position;

AblationRow evaluate(const Denoiser& model, const InferenceConfig& config, const std::vector<GameRecord>& records) {
    AblationRow row;
    row.horizon = model.config().spec.horizon;
    row.steps = config.steps;
    row.correction = config.correction;
    row.future = config.future;
    row.one_step = model.config().one_step;
    DiffuSearchEngine engine(model, config);
    double matched = 0.0, prefix = 0.0, futures = 0.0, passes = 0.0;
    std::size_t checked = 0, mismatched = 0;
    std::vector<double> latency;
    for (const GameRecord& record : records) {
        std::vector<Position> line{Position::from_sfen(record.sfen)};
        for (const std::string& text : record.moves) {
            const auto expected = shogi::move_from_usi(line.back(), text);
            if (!expected)
                throw std::invalid_argument("diffu_search: 合法でない手です: " + text);
            const auto start = std::chrono::steady_clock::now();
            const auto result = engine.search(shogi::SearchRequest{line.back(), {}, {line}});
            latency.push_back(
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            if (result.action == shogi::EngineAction::Move && shogi::move_to_usi(result.best_move) == text) {
                matched += 1.0;
            }
            const Trace& trace = engine.trace();
            for (const int value : trace.legal_prefix)
                prefix += static_cast<double>(value) / row.horizon;
            futures += static_cast<double>(trace.legal_prefix.size());
            checked += trace.state_tokens_checked;
            mismatched += trace.state_mismatches;
            passes += static_cast<double>(trace.forward_passes);
            line.push_back(line.back().after_move(*expected));
        }
    }
    row.positions = latency.size();
    if (row.positions == 0)
        return row;
    row.accuracy = matched / static_cast<double>(row.positions);
    row.replay_legality = futures > 0.0 ? prefix / futures : 0.0;
    row.state_consistency = checked ? 1.0 - static_cast<double>(mismatched) / static_cast<double>(checked) : 1.0;
    row.mean_forward_passes = passes / static_cast<double>(row.positions);
    std::sort(latency.begin(), latency.end());
    row.p95_latency_ms = latency[(latency.size() * 95 + 99) / 100 - 1];
    return row;
}

std::vector<AblationRow> run_ablation(const std::vector<Denoiser>& models, const std::vector<int>& steps,
                                      const InferenceConfig& base, const std::vector<GameRecord>& records) {
    std::vector<AblationRow> rows;
    for (const Denoiser& model : models) {
        for (const int step : steps) {
            for (const Correction correction : {Correction::none, Correction::replay, Correction::rerank}) {
                for (const FutureInfo future : {FutureInfo::normal, FutureInfo::blocked, FutureInfo::shuffled}) {
                    InferenceConfig config = base;
                    config.steps = step;
                    config.correction = correction;
                    config.future = future;
                    rows.push_back(evaluate(model, config, records));
                }
            }
        }
    }
    return rows;
}

GameRecord play_game(DiffuSearchEngine& black, DiffuSearchEngine& white, const std::string& id, const std::string& sfen,
                     int max_plies, const shogi::SearchLimits& limits) {
    GameRecord record;
    record.id = id;
    record.sfen = sfen;
    std::vector<Position> line{Position::from_sfen(sfen)};
    for (int ply = 0; ply < max_plies && !is_terminal(line); ++ply) {
        auto& engine = line.back().side_to_move() == shogi::Color::Black ? black : white;
        const auto result = engine.search(shogi::SearchRequest{line.back(), limits, {line}});
        const std::string text = shogi::move_to_usi(result.best_move);
        const auto move = shogi::move_from_usi(line.back(), text);
        if (result.action != shogi::EngineAction::Move || !move) {
            throw std::runtime_error("diffu_search: 対局中に合法手がありません");
        }
        record.moves.push_back(text);
        line.push_back(line.back().after_move(*move));
    }
    const auto terminal = shogi::adjudicate_terminal_position(line.back());
    if (terminal.winner) {
        record.result = *terminal.winner == shogi::Color::Black ? 1 : -1;
    } else {
        const auto repetition = shogi::adjudicate_repetition(line).status;
        if (repetition == shogi::RepetitionStatus::BlackLosesPerpetualCheck)
            record.result = -1;
        if (repetition == shogi::RepetitionStatus::WhiteLosesPerpetualCheck)
            record.result = 1;
    }
    return record;
}

std::vector<GameRecord> self_play(const Denoiser& model, InferenceConfig config, int games, const std::string& sfen,
                                  int max_plies) {
    std::vector<GameRecord> records;
    const std::uint64_t seed = config.seed;
    for (int game = 0; game < games; ++game) {
        config.seed = seed + static_cast<std::uint64_t>(game);
        DiffuSearchEngine engine(model, config);
        records.push_back(play_game(engine, engine, "self-" + std::to_string(config.seed), sfen, max_plies, {}));
        records.back().teacher = model_hash(model);
        records.back().budget = static_cast<std::uint64_t>(config.steps) * static_cast<std::uint64_t>(config.samples);
    }
    return records;
}

best::GateEvaluation champion_match(const Denoiser& champion, const Denoiser& candidate, InferenceConfig config,
                                    int games, const std::string& sfen, int max_plies,
                                    const best::GateThresholds& thresholds) {
    std::vector<best::MatchOutcome> champion_outcomes, candidate_outcomes;
    const std::uint64_t seed = config.seed;
    for (int game = 0; game < games; ++game) {
        config.seed = seed + static_cast<std::uint64_t>(game);
        DiffuSearchEngine old_engine(champion, config);
        DiffuSearchEngine new_engine(candidate, config);
        const bool candidate_black = game % 2 == 0;
        const GameRecord record =
            play_game(candidate_black ? new_engine : old_engine, candidate_black ? old_engine : new_engine,
                      "gate-" + std::to_string(game), sfen, max_plies, {});
        const auto result = record.result > 0   ? league::GameResult::black_win
                            : record.result < 0 ? league::GameResult::white_win
                                                : league::GameResult::draw;
        candidate_outcomes.push_back({candidate_black, result});
        champion_outcomes.push_back({!candidate_black, result});
    }
    best::GateInput input;
    input.champion = best::tally_match_results({"daremo_shiranai_sekai-" + model_hash(champion).substr(7, 16), "1"},
                                               champion_outcomes, 1500.0);
    input.candidate = best::tally_match_results({"daremo_shiranai_sekai-" + model_hash(candidate).substr(7, 16), "1"},
                                                candidate_outcomes, 1500.0);
    input.thresholds = thresholds;
    // この対局集合は rating を持たないので勝点率だけで判定する。
    input.policy.rule = best::PromotionRule::score_rate;
    return best::evaluate_champion_gate(input);
}

std::string model_hash(const Denoiser& model) {
    std::ostringstream text;
    model.save(text);
    return best::compute_config_hash({{"model", text.str()}});
}

best::ParticipantId register_participant(best::ParticipantRegistry& registry, const Denoiser& model,
                                         const InferenceConfig& config) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::experimental;
    participant.family = "daremo_shiranai_sekai";
    participant.layer = best::LayerType::raw;
    participant.model_id = "daremo_shiranai_sekai";
    participant.model_version = model_hash(model).substr(7, 16);
    participant.search_config_hash =
        best::compute_config_hash({{"steps", std::to_string(config.steps)},
                                   {"samples", std::to_string(config.samples)},
                                   {"seed", std::to_string(config.seed)},
                                   {"correction", std::to_string(static_cast<int>(config.correction))},
                                   {"future", std::to_string(static_cast<int>(config.future))}});
    participant.orchestrator_config_hash = best::compute_config_hash({{"orchestrator", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"time_control", "none"}});
    participant.id = best::participant_id(participant);
    const best::ParticipantId id = participant.id;
    registry.register_participant(std::move(participant));
    return id;
}

} // namespace kadoka::diffu_search
