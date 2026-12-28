#include "kadoka/mine_fox/fox_league.hpp"

#include <sstream>
#include <stdexcept>

namespace kadoka::shogi::mine_fox {

namespace {

/*
{
  "責務": { "kind_name": "探索戦略を設定 hash 用の名前にする" },
  "引数": { "kind": "探索戦略" },
  "戻り値": { "name": "固定名" }
}
*/
const char* kind_name(ExplorationKind kind) {
    switch (kind) {
    case ExplorationKind::Greedy:
        return "greedy";
    case ExplorationKind::EpsilonGreedy:
        return "epsilon_greedy";
    case ExplorationKind::Ucb:
        return "ucb";
    case ExplorationKind::UncertaintyBonus:
        return "uncertainty_bonus";
    case ExplorationKind::Softmax:
        return "softmax";
    case ExplorationKind::Mixed:
        return "mixed";
    }
    return "unknown";
}

} // namespace

/*
{
  "責務": { "make_fox_participant": "設定とモデル版から競技個体を作る" },
  "引数": { "config": "プレイ設定", "model_version": "モデル版名" },
  "戻り値": { "participant": "個体" }
}
*/
best::Participant make_fox_participant(const FoxEngineConfig& config, const std::string& model_version) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::experimental;
    participant.family = std::string(kFoxRegistryId);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(kFoxRegistryId);
    participant.model_version = model_version;
    participant.search_config_hash = best::compute_config_hash({
        {"seed", std::to_string(config.seed)},
        {"exploration", kind_name(config.exploration.kind)},
        {"epsilon", std::to_string(config.exploration.epsilon)},
        {"ucb_c", std::to_string(config.exploration.ucb_c)},
        {"bonus_c", std::to_string(config.exploration.bonus_c)},
        {"temperature", std::to_string(config.exploration.temperature)},
        {"weight_self_play", std::to_string(config.weights.self_play)},
        {"weight_external", std::to_string(config.weights.external)},
        {"confidence_k", std::to_string(config.confidence_k)},
        {"score_scale_cp", std::to_string(config.score_scale_cp)},
        {"input", "position_key_only"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "none"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_fox_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先", "config": "プレイ設定", "model_version": "モデル版名" },
  "戻り値": { "participant": "登録した個体" }
}
*/
best::Participant register_fox_participant(best::ParticipantRegistry& registry, const FoxEngineConfig& config,
                                           const std::string& model_version) {
    best::Participant participant = make_fox_participant(config, model_version);
    registry.register_participant(participant);
    return participant;
}

/*
{
  "責務": { "run_comparison": "コンと相手 Engine を先後交互に対局させて集計する" },
  "引数": { "fox": "コン", "opponent": "相手", "games": "対局数", "opening": "開始局面", "limits": "対局上限" },
  "戻り値": { "report": "集計" },
  "エラー": { "std::invalid_argument": "games が 0" }
}
*/
ComparisonReport run_comparison(Engine& fox, Engine& opponent, std::uint32_t games, const Position& opening,
                                const runtime::MatchLimits& limits) {
    if (games == 0) {
        throw std::invalid_argument("games must be positive");
    }
    ComparisonReport report;
    for (std::uint32_t game = 0; game < games; ++game) {
        const bool fox_black = game % 2 == 0;
        const runtime::MatchResult played = fox_black ? runtime::run_headless_match(fox, opponent, opening, limits)
                                                      : runtime::run_headless_match(opponent, fox, opening, limits);
        ++report.games;
        report.total_plies += played.accepted_moves.size();
        report.fox_illegal += fox_black ? played.black_illegal_outputs : played.white_illegal_outputs;
        report.opponent_illegal += fox_black ? played.white_illegal_outputs : played.black_illegal_outputs;
        const runtime::GameResult result = played.outcome.result;
        const bool black_won = result == runtime::GameResult::BlackWin;
        const bool white_won = result == runtime::GameResult::WhiteWin;
        if (black_won || white_won) {
            if (black_won == fox_black) {
                ++report.fox_wins;
            } else {
                ++report.opponent_wins;
            }
        } else {
            ++report.draws;
        }
    }
    return report;
}

/*
{
  "責務": { "run_generation_experiment": "世代ごとに学習してから比較する" },
  "引数": { "store": "経験表", "opponent": "相手", "config": "設定", "opening": "開始局面" },
  "戻り値": { "records": "世代順の記録" },
  "エラー": { "std::invalid_argument": "引数が不正" }
}
*/
std::vector<GenerationRecord> run_generation_experiment(const std::shared_ptr<ExperienceStore>& store, Engine& opponent,
                                                        const ExperimentConfig& config, const Position& opening) {
    if (!store || config.generations == 0 || config.evaluation_games == 0) {
        throw std::invalid_argument("invalid experiment config");
    }
    std::vector<GenerationRecord> records;
    for (std::uint32_t index = 0; index < config.generations; ++index) {
        GenerationRecord record;
        record.self_play = run_self_play(store, config.self_play, opening);
        record.generation = store->generation();
        record.metrics = store->metrics();
        FoxEngineConfig play = config.self_play.engine;
        play.exploration.kind = ExplorationKind::Greedy;
        FoxEngine fox(store, play);
        record.comparison = run_comparison(fox, opponent, config.evaluation_games, opening, config.limits);
        records.push_back(record);
    }
    return records;
}

/*
{
  "責務": { "experiment_to_tsv": "記録を TSV にする" },
  "引数": { "records": "記録" },
  "戻り値": { "tsv": "見出し行と世代ごとの行" }
}
*/
std::string experiment_to_tsv(const std::vector<GenerationRecord>& records) {
    std::ostringstream out;
    out << "generation\tpositions\texperiences\taggregation_ratio\treuse_ratio\tapprox_bytes\t"
           "fox_wins\topponent_wins\tdraws\tevaluation_plies\n";
    for (const GenerationRecord& r : records) {
        out << r.generation << '\t' << r.metrics.positions << '\t' << r.metrics.experiences << '\t'
            << r.metrics.aggregation_ratio << '\t' << r.metrics.reuse_ratio << '\t' << r.metrics.approx_bytes << '\t'
            << r.comparison.fox_wins << '\t' << r.comparison.opponent_wins << '\t' << r.comparison.draws << '\t'
            << r.comparison.total_plies << '\n';
    }
    return out.str();
}

} // namespace kadoka::shogi::mine_fox
