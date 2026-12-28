#include "kadoka/linear_eval/league.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"

#include <algorithm>
#include <chrono>
#include <map>
#include <stdexcept>

namespace kadoka::linear_eval {

league::GameResult play_game(const LinearModel& black, const LinearModel& white, const std::string& start_sfen,
                             const MatchOptions& options) {
    const ModelEvaluator black_evaluator(black);
    const ModelEvaluator white_evaluator(white);
    alpha_beta::SearchOptions search;
    search.max_depth = options.max_depth;
    search.node_limit = options.node_limit;
    search.time_limit_ms = options.time_limit_ms;
    std::vector<shogi::Position> history{shogi::Position::from_sfen(start_sfen)};
    for (std::size_t ply = 0; ply < options.max_plies; ++ply) {
        const shogi::Position position = history.back();
        const bool black_turn = position.side_to_move() == shogi::Color::Black;
        const auto moves = shogi::generate_legal_moves(position);
        if (moves.empty())
            return black_turn ? league::GameResult::white_win : league::GameResult::black_win;
        const auto found =
            alpha_beta::AlphaBetaSearch(black_turn ? black_evaluator : white_evaluator).search(position, search);
        history.push_back(position.after_move(found.best_move.value_or(moves.front())));
        switch (shogi::adjudicate_repetition(history).status) {
        case shogi::RepetitionStatus::Draw:
            return league::GameResult::draw;
        case shogi::RepetitionStatus::BlackLosesPerpetualCheck:
            return league::GameResult::white_win;
        case shogi::RepetitionStatus::WhiteLosesPerpetualCheck:
            return league::GameResult::black_win;
        case shogi::RepetitionStatus::None:
            break;
        }
    }
    return league::GameResult::draw;
}

std::vector<best::MatchOutcome> play_paired_match(const LinearModel& candidate, const LinearModel& champion,
                                                  const std::vector<std::string>& openings,
                                                  const MatchOptions& options) {
    std::vector<best::MatchOutcome> outcomes;
    for (const std::string& opening : openings) {
        outcomes.push_back({true, play_game(candidate, champion, opening, options)});
        outcomes.push_back({false, play_game(champion, candidate, opening, options)});
    }
    return outcomes;
}

best::Participant make_participant(const LinearModel& model, const std::string& version, const MatchOptions& options) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = "kirikawa-minami";
    participant.layer = best::LayerType::raw;
    participant.model_id = "kirikawa-linear";
    participant.model_version = version;
    participant.search_config_hash = best::compute_config_hash({{"depth", std::to_string(options.max_depth)},
                                                                {"nodes", std::to_string(options.node_limit)},
                                                                {"feature_version", std::string(kFeatureVersion)},
                                                                {"parameters", std::to_string(model.keys().size())}});
    participant.orchestrator_config_hash = best::compute_config_hash({{"orchestrator", "none"}});
    participant.time_control_config_hash =
        best::compute_config_hash({{"time_limit_ms", std::to_string(options.time_limit_ms.value_or(0))},
                                   {"max_plies", std::to_string(options.max_plies)}});
    participant.id = best::participant_id(participant);
    return participant;
}

ChampionLineage::ChampionLineage(const std::string& version, const LinearModel& model)
    : stack_{{version, model.serialize()}} {}

const ChampionEntry& ChampionLineage::current() const noexcept {
    return stack_.back();
}

bool ChampionLineage::promote(const best::GateDecision& decision, const std::string& version,
                              const LinearModel& model) {
    if (decision.decision != best::GateDecisionKind::promote)
        return false;
    for (const ChampionEntry& entry : stack_) {
        if (entry.version == version)
            throw std::invalid_argument("Champion の版が重複しています");
    }
    stack_.push_back({version, model.serialize()});
    return true;
}

bool ChampionLineage::rollback() noexcept {
    if (stack_.size() < 2)
        return false;
    stack_.pop_back();
    return true;
}

PromotionOutcome evaluate_and_promote(ChampionLineage& lineage, best::ParticipantRegistry& registry,
                                      const LinearModel& candidate, const std::string& version,
                                      const std::vector<std::string>& openings, const MatchOptions& options,
                                      const best::GateThresholds& thresholds, const best::GatePolicy& policy) {
    const std::string champion_version = lineage.current().version;
    if (version == champion_version)
        throw std::invalid_argument("候補と Champion の版が同じです");
    const LinearModel champion = LinearModel::deserialize(lineage.current().model);
    // 登録済みの個体はそのまま使う。
    const auto enroll = [&registry, &options](const LinearModel& model, const std::string& model_version) {
        const best::Participant participant = make_participant(model, model_version, options);
        if (registry.find(participant.id) == nullptr)
            registry.register_participant(participant);
        return participant.id;
    };
    const best::ParticipantId champion_id = enroll(champion, champion_version);
    const best::ParticipantId candidate_id = enroll(candidate, version);

    const auto outcomes = play_paired_match(candidate, champion, openings, options);
    league::RatingStore ratings(std::vector<best::ParticipantId>{champion_id, candidate_id});
    std::vector<best::MatchOutcome> champion_outcomes;
    for (const best::MatchOutcome& outcome : outcomes) {
        ratings.record_result(outcome.model_played_black ? candidate_id : champion_id,
                              outcome.model_played_black ? champion_id : candidate_id, outcome.result);
        champion_outcomes.push_back({!outcome.model_played_black, outcome.result});
    }
    best::GateInput input;
    input.champion = best::tally_match_results({"kirikawa-linear-" + champion_version, champion_version},
                                               champion_outcomes, ratings.find(champion_id)->rating);
    input.candidate = best::tally_match_results({"kirikawa-linear-" + version, version}, outcomes,
                                                ratings.find(candidate_id)->rating);
    input.thresholds = thresholds;
    input.policy = policy;
    PromotionOutcome result{best::evaluate_champion_gate(input), false};
    if (result.evaluation.decision)
        result.promoted = lineage.promote(*result.evaluation.decision, version, candidate);
    return result;
}

SpeedReport measure_speed(const LinearModel& model, const std::vector<shogi::Position>& positions,
                          const std::size_t iterations) {
    if (positions.empty() || iterations == 0)
        throw std::invalid_argument("局面と繰り返し数が必要です");
    double sink = 0.0;
    const auto start = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < iterations; ++i) {
        for (const shogi::Position& position : positions)
            sink += model.evaluate(position);
    }
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
    // 結果を使って評価の呼び出しが省かれないようにする。
    static volatile double keep;
    keep = sink;
    SpeedReport report;
    report.evaluations_per_second =
        static_cast<double>(iterations * positions.size()) / std::max(elapsed.count(), 1e-9);
    report.parameters = model.keys().size();
    report.model_bytes = model.serialize().size();
    return report;
}

std::vector<AblationRow> run_ablation(const std::vector<FeatureGroups>& variants, const DataSplit& split,
                                      RunnerOptions options) {
    options.checkpoint_dir.clear();
    std::vector<shogi::Position> positions;
    for (const TeacherGame& game : split.training)
        positions.push_back(shogi::Position::from_sfen(game.start_sfen));
    if (positions.empty())
        positions.push_back(shogi::Position::startpos());
    std::vector<AblationRow> rows;
    for (const FeatureGroups& groups : variants) {
        LinearModel model = LinearModel::material_baseline(groups);
        const auto reports = run_training(model, split, options);
        rows.push_back({model.groups(), reports.empty() ? SampleMetrics{} : reports.back().validation,
                        measure_speed(model, positions, 100)});
    }
    return rows;
}

} /* namespace kadoka::linear_eval */
