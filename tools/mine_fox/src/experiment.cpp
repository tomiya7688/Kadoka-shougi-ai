#include "kadoka/mine_fox/experiment.hpp"

#include <stdexcept>

namespace kadoka::shogi::mine_fox {

/*
{
  "責務": { "run_generation_experiment": "世代ごとに学習と対局評価を繰り返す" },
  "引数": { "store": "経験表", "opponent": "相手", "config": "設定", "opening": "開始局面" },
  "戻り値": { "rows": "世代ごとの測定" },
  "副作用": { "store": "学習される" },
  "エラー": { "std::invalid_argument": "設定が不正" }
}
*/
std::vector<GenerationRow> run_generation_experiment(const std::shared_ptr<ExperienceStore>& store, Engine& opponent,
                                                     const GenerationExperimentConfig& config,
                                                     const Position& opening) {
    if (!store || config.eval_games == 0) {
        throw std::invalid_argument("invalid generation experiment config");
    }
    std::vector<GenerationRow> rows;
    for (std::uint32_t index = 0; index <= config.generations; ++index) {
        if (index > 0) {
            static_cast<void>(run_training_via_runner(store, config.training, opening));
        }
        FoxEngineConfig eval_config = config.training.self_play.engine;
        eval_config.seed = config.eval_seed;
        eval_config.exploration.kind = ExplorationKind::Greedy;
        FoxEngine fox(store, eval_config);
        GenerationRow row;
        row.generation = store->generation();
        row.metrics = store->metrics();
        row.comparison = run_comparison(fox, opponent, config.eval_games, opening, config.eval_limits);
        rows.push_back(row);
    }
    return rows;
}

/*
{
  "責務": { "format_experiment_tsv": "測定行を TSV にする" },
  "引数": { "rows": "測定行" },
  "戻り値": { "tsv": "表" }
}
*/
std::string format_experiment_tsv(const std::vector<GenerationRow>& rows) {
    std::string out = "generation\tpositions\texperiences\taggregation\treuse\tbytes\twins\tlosses\tdraws\t"
                      "fox_illegal\tplies\n";
    for (const GenerationRow& row : rows) {
        out += std::to_string(row.generation) + '\t' + std::to_string(row.metrics.positions) + '\t' +
               std::to_string(row.metrics.experiences) + '\t' + std::to_string(row.metrics.aggregation_ratio) + '\t' +
               std::to_string(row.metrics.reuse_ratio) + '\t' + std::to_string(row.metrics.approx_bytes) + '\t' +
               std::to_string(row.comparison.fox_wins) + '\t' + std::to_string(row.comparison.opponent_wins) + '\t' +
               std::to_string(row.comparison.draws) + '\t' + std::to_string(row.comparison.fox_illegal) + '\t' +
               std::to_string(row.comparison.total_plies) + '\n';
    }
    return out;
}

} // namespace kadoka::shogi::mine_fox
