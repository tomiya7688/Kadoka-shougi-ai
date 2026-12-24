#include "kadoka/datagen/generation_quality.hpp"

#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::datagen {

namespace {

/* {
  "責務": "validate_game: 1局の要約が集計に使える形かを検査する",
  "引数": "game: 検査する対局要約 / config_count: league_configs の件数",
  "戻り値": "なし",
  "処理": "job_key と各 cell_key が空でないこと、config_index が範囲内であることを確かめる",
  "補足": "不正な入力は黙って捨てず std::invalid_argument を送出する（#500）"
} */
void validate_game(const GeneratedGameSummary& game, std::size_t config_count) {
    if (game.job_key.empty())
        throw std::invalid_argument("a generated game must have a job key");
    if (game.config_index >= config_count)
        throw std::invalid_argument("config_index must be below config_count");
    for (const auto& cell : game.cell_keys) {
        if (cell.empty())
            throw std::invalid_argument("a cell key must not be empty");
    }
}

/* {
  "責務": "ratio: 分子と分母から割合を作り、分母が0なら0を返す",
  "引数": "numerator: 分子 / denominator: 分母",
  "戻り値": "numerator / denominator。分母が0なら 0.0",
  "処理": "分母が0の時だけ特別扱いし、それ以外は除算する",
  "補足": "空入力のレポートを0で埋めるために使う（#500）"
} */
double ratio(double numerator, double denominator) {
    if (denominator == 0.0)
        return 0.0;
    return numerator / denominator;
}

} // namespace

/* {
  "責務": "compute_generation_quality: 生成済みの対局要約から品質・多様性・速度のレポートを作る",
  "引数": "games: 生成済みの対局要約（生成順） / config_count: league_configs の件数",
  "戻り値": "重複 job_key を除いた集計結果",
  "処理": "全件を検査してから、同じ job_key の2件目以降を除外して数える。cell の出現頻度から反復率とエントロピーを計算し、CPU 時間を新規 cell で割る",
  "補足": "空入力は全て0のレポート（games_per_config は config_count 個の0）。率と平均は分母0で0（#500）"
} */
GenerationQualityReport compute_generation_quality(const std::vector<GeneratedGameSummary>& games,
                                                   std::size_t config_count) {
    for (const auto& game : games)
        validate_game(game, config_count);

    GenerationQualityReport report;
    report.games_per_config.assign(config_count, 0);

    std::set<std::string> seen_jobs;
    std::map<std::string, std::size_t> cell_counts;
    for (const auto& game : games) {
        if (!seen_jobs.insert(game.job_key).second) {
            // 同じジョブの再実行は棋譜を二重に数えない
            ++report.duplicate_job_count;
            continue;
        }

        ++report.game_count;
        if (game.legal_replay)
            ++report.legal_game_count;
        switch (game.end) {
        case GameEnd::normal:
            ++report.normal_end_count;
            break;
        case GameEnd::budget_cut:
            ++report.budget_cut_count;
            break;
        case GameEnd::abnormal:
            ++report.abnormal_end_count;
            break;
        }
        ++report.games_per_config[game.config_index];
        report.total_cpu_micros += game.cpu_micros;
        for (const auto& cell : game.cell_keys) {
            ++cell_counts[cell];
            ++report.position_count;
        }
    }

    report.unique_cell_count = cell_counts.size();
    // 既出の cell に当たった局面の割合（同じ cell への再訪問の割合）
    report.repeated_cell_rate = ratio(static_cast<double>(report.position_count - report.unique_cell_count),
                                      static_cast<double>(report.position_count));

    // cell の出現頻度の Shannon エントロピー（bit）。局面が偏るほど小さくなる
    double entropy = 0.0;
    for (const auto& [cell, count] : cell_counts) {
        static_cast<void>(cell);
        const double probability = static_cast<double>(count) / static_cast<double>(report.position_count);
        entropy -= probability * std::log2(probability);
    }
    report.cell_entropy_bits = entropy;

    report.cpu_micros_per_unique_cell =
        ratio(static_cast<double>(report.total_cpu_micros), static_cast<double>(report.unique_cell_count));
    return report;
}

} // namespace kadoka::datagen
