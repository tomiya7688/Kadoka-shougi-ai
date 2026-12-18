#include "kadoka/episodic/shogi_ab.hpp"

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

// {
//   責務: [print_calibration: キャリブレーションの測定値と決めた値を表示する],
//   処理: [1: 閾値ごとの精度と被覆、延長ごとの一致、助言の時間、推奨締切を表示する],
//   引数: [report: キャリブレーションの結果],
//   戻り値: [なし],
//   副作用: [標準出力へ書く]
// }
void print_calibration(const kadoka::episodic::shogi::CalibrationReport& report) {
    std::cout << "memory_entries=" << report.memory_entries << " positions=" << report.positions
              << " top1_similarity_mean=" << report.top1_similarity_mean << '\n';
    for (const auto& point : report.thresholds) {
        std::cout << "threshold=" << point.threshold << " accepted=" << point.accepted_total
                  << " agree=" << point.agree_total << " precision=" << point.precision
                  << " coverage=" << point.coverage << '\n';
    }
    std::cout << "chosen_threshold=" << report.chosen_threshold << '\n';
    for (const auto& point : report.extensions) {
        std::cout << "extension=" << point.plies << " used=" << point.positions_used
                  << " agree_with_reference=" << point.agrees_reference << '\n';
    }
    std::cout << "chosen_extension=" << report.chosen_extension << '\n';
    std::cout << "advise_ms_mean=" << report.advise_ms_mean << " advise_ms_p99=" << report.advise_ms_p99
              << " search_ms_mean=" << report.search_ms_mean << '\n';
    std::cout << "recommended_deadline_ms=" << report.recommended_deadline_ms << '\n';
}

// {
//   責務: [main: 既定の条件（または引数）で同一計算量の A/B 検査、またはキャリブレーションを実行し、結果を表示する],
//   処理: [
//     1: 第1引数が calibrate ならキャリブレーション、それ以外は A/B とし、引数で条件を上書きする,
//     2: 対応する実行関数を呼ぶ,
//     3: 結果を表示する
//   ],
//   引数: [argc: 引数の数] [argv: A/B は train_games test_games node_limit、calibrate は calibrate と node_limit の順（省略可）],
//   戻り値: [成功なら0、設定不正なら1]
// }
int main(int argc, char** argv) {
    using kadoka::episodic::shogi::AbConfig;
    try {
        if (argc > 1 && std::string(argv[1]) == "calibrate") {
            kadoka::episodic::shogi::CalibrationConfig config;
            if (argc > 2)
                config.base.node_limit = std::stoll(argv[2]);
            print_calibration(kadoka::episodic::shogi::run_calibration(config));
            return 0;
        }
        AbConfig config;
        if (argc > 1)
            config.train_games = std::stoul(argv[1]);
        if (argc > 2)
            config.test_games = std::stoul(argv[2]);
        if (argc > 3)
            config.node_limit = std::stoll(argv[3]);
        const auto report = kadoka::episodic::shogi::run_shogi_ab(config);
        std::cout << "memory_entries=" << report.memory_entries << " merged=" << report.merged << '\n';
        std::cout << "games=" << report.games << " memory_wins=" << report.memory_wins
                  << " base_wins=" << report.base_wins << " draws=" << report.draws << '\n';
        std::cout << "memory_score=" << report.memory_score << " wilson95=[" << report.score_low << ", "
                  << report.score_high << "]\n";
        std::cout << "memory_nodes=" << report.memory_nodes << " base_nodes=" << report.base_nodes
                  << " memory_moves=" << report.memory_moves << " base_moves=" << report.base_moves << '\n';
        std::cout << "memory_decisions=" << report.memory_decisions << " games_with_memory=" << report.games_with_memory
                  << " losses_with_memory=" << report.losses_with_memory << '\n';
        std::cout << "hit_decisions=" << report.hit_decisions << " accepted_decisions=" << report.accepted_decisions
                  << " recorded_outcomes=" << report.recorded_outcomes << " harmful_rate=" << report.harmful_rate
                  << " flagged_entries=" << report.flagged_entries << '\n';
    } catch (const std::exception& error) {
        std::cerr << "kadoka_episodic_ab failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
