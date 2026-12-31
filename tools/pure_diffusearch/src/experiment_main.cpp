#include "kadoka/diffusearch/experiment.hpp"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace kadoka::shogi::diffusearch;

namespace {

/*
{
  "責務": { "train_small": "教師 PV の小規模系列で 1 モデルを学習し、系列と分割を返す" },
  "引数": { "horizon": "未来の手数", "games": "教師の局数", "records": "系列の出力先", "split": "分割の出力先" },
  "戻り値": { "model": "学習済みモデル" }
}
*/
DiffusionModel train_small(std::uint32_t horizon, std::uint32_t games, std::vector<SequenceRecord>& records,
                           DatasetSplit& split) {
    TeacherDatasetOptions options;
    options.games = games;
    options.plies_per_game = 24;
    options.layout.horizon = horizon;
    records = generate_teacher_dataset(MaterialTeacher{}, options);
    split = split_by_game(records, 10, 20, 1);
    DiffusionModelConfig config;
    config.layout = options.layout;
    DiffusionModel model(config);
    TrainConfig train;
    train.compute = ComputeRequest::Auto;
    static_cast<void>(train_model(model, records, split.train, train));
    return model;
}

} // namespace

/*
{
  "責務": { "main": "小規模実験を実行する。sweep は horizon と推論条件の比較、train はモデルの保存、champion は自己対局 1 世代" },
  "引数": { "argv": "sweep [局数] / train <保存先> [局数] / champion [局数]" },
  "戻り値": { "exit_code": "成功は 0、使い方の誤りは 2、実行の失敗は 1" }
}
*/
int main(int argc, char** argv) {
    const std::string command = argc > 1 ? argv[1] : "";
    const int games_at = command == "train" ? 3 : 2;
    try {
        const std::uint32_t games = argc > games_at ? static_cast<std::uint32_t>(std::stoul(argv[games_at])) : 20U;
        std::vector<SequenceRecord> records;
        DatasetSplit split;
        if (command == "sweep") {
            std::cout << "horizon\tpasses\tcondition\ttop1\tlegal_prefix\tfull_replay\tp95_us\n";
            const std::uint32_t passes[] = {1, 2, 4};
            for (const std::uint32_t horizon : {2U, 4U, 8U}) {
                const DiffusionModel model = train_small(horizon, games, records, split);
                // 保留が空だと指標がすべて 0 になるため、失敗にする
                if (split.holdout.empty()) {
                    std::cerr << "holdout is empty; increase games\n";
                    return 1;
                }
                for (const AblationRow& row : run_ablation_sweep(model, records, split.holdout, passes, 1)) {
                    std::cout << horizon << '\t' << row.config.passes << '\t' << row.name << '\t'
                              << row.metrics.root_top1 << '\t' << row.metrics.mean_legal_prefix_ratio << '\t'
                              << row.metrics.full_replay_rate << '\t' << row.metrics.p95_latency_us << '\n';
                }
            }
            return 0;
        }
        if (command == "train" && argc > 2) {
            const std::string bytes = train_small(2, games, records, split).serialize();
            std::ofstream file(argv[2], std::ios::binary);
            file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            return file ? 0 : 1;
        }
        if (command == "champion") {
            const DiffusionModel champion = train_small(2, games, records, split);
            ChampionRunOptions options;
            options.thresholds.min_games_candidate = 8;
            options.thresholds.min_games_champion = 8;
            options.thresholds.min_score_rate = 0.55;
            const ChampionRunResult result = run_champion_generation(champion, {}, options);
            std::cout << "records=" << result.self_play_records << " games=" << result.games
                      << " promoted=" << (result.promoted ? 1 : 0) << '\n';
            if (result.gate.decision) {
                std::cout << kadoka::best::serialize_champion_gate_decision(*result.gate.decision) << '\n';
            }
            return 0;
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cerr << "usage: kadoka_diffusearch_experiment sweep [games] | train <path> [games] | champion [games]\n";
    return 2;
}
