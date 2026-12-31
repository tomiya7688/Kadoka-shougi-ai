#include "kadoka/datagen/pilot.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <cstdint>
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace {

using namespace kadoka::datagen;
namespace shogi = kadoka::shogi;

/* {
  "責務": "uniform_chooser: 合法手を一様に選ぶ対照の対局者を作る",
  "引数": "なし",
  "戻り値": "seed と手数から決まる再現可能な一様ランダムの対局者",
  "処理": "splitmix64 で攪拌した値を合法手数で割った余りを添字にする"
} */
MoveChooser uniform_chooser() {
    return [](const shogi::Position& position, std::uint64_t seed) -> std::optional<ChosenMove> {
        const auto moves = shogi::generate_legal_moves(position);
        if (moves.empty())
            return std::nullopt;
        std::uint64_t value = seed + 0x9e3779b97f4a7c15ULL * (static_cast<std::uint64_t>(position.ply()) + 1);
        value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
        value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
        value ^= value >> 31;
        ChosenMove chosen;
        chosen.move = moves[value % moves.size()];
        chosen.record.chosen_move = shogi::move_to_usi(chosen.move);
        chosen.record.candidate_count = moves.size();
        chosen.record.selection_probability = 1.0 / static_cast<double>(moves.size());
        return chosen;
    };
}

/* {
  "責務": "print_metrics: 1群の指標を1行の表にして出力する",
  "引数": "name: 群の名前 / m: 指標",
  "戻り値": "なし",
  "副作用": "標準出力へ書く"
} */
void print_metrics(const char* name, const PilotMetrics& m) {
    std::cout << "| " << name << " | " << m.games << " | " << m.moves << " | " << m.replayed_games << " | "
              << m.abnormal_games << " | " << m.budget_cutoff_games << " | " << m.duplicate_games << " | "
              << m.endgame_games << " | " << m.unique_positions << " | " << m.useful_positions << " | "
              << m.material_blunders << " | " << m.allowed_mates << " | " << m.cell_entropy << " | " << m.cpu_seconds
              << " |" << std::endl;
}

/* {
  "責務": "print_contributions: グループ別の寄与を表にして出力する",
  "引数": "title: 分け方の名前 / rows: 寄与の列",
  "戻り値": "なし",
  "副作用": "標準出力へ書く"
} */
void print_contributions(const char* title, const std::vector<GroupContribution>& rows) {
    std::cout << "| " << title
              << " | games | moves | material_blunder | allows_mate | useful | exclusive_useful | game_cpu_s |\n";
    for (const auto& row : rows)
        std::cout << "| " << row.group << " | " << row.games << " | " << row.moves << " | " << row.material_blunders
                  << " | " << row.allowed_mates << " | " << row.useful_positions << " | "
                  << row.exclusive_useful_positions << " | " << row.game_cpu_seconds << " |" << std::endl;
}

} // namespace

/* {
  "責務": "main: 60参加者のリーグ群と2つの対照を直列に対局し、指標と閾値判定を出力する",
  "引数": "argv[1]: 対照の局数（既定20） / argv[2]: 手数の予算（既定160） / argv[3]: root seed（既定1）",
  "戻り値": "全閾値に合格なら0、不合格があれば1",
  "処理": "指標と family 別・選択プリセット別の寄与も出力する。参加者 i を先手、i+1 を後手にした60局（各個体が先後1局ずつ）と、一様ランダム同士・balanced R0 同士の対照を指す",
  "補足": "定跡・頻度・訪問数の snapshot は未接続なので空で指す。RandomAvoid の対照は未接続（#207、#500）"
} */
int main(int argc, char** argv) {
    const std::size_t control_games = argc > 1 ? std::stoul(argv[1]) : 20;
    const auto max_plies = static_cast<std::uint32_t>(argc > 2 ? std::stoul(argv[2]) : 160);
    const std::uint64_t root_seed = argc > 3 ? std::stoull(argv[3]) : 1;

    const auto configs = league_configs();
    const DecisionContext context;
    std::vector<GeneratedGame> league;
    for (std::size_t index = 0; index < configs.size(); ++index) {
        const auto& black = configs[index];
        const auto& white = configs[(index + 1) % configs.size()];
        GameJob job;
        job.black_id = to_participant(black).id.value;
        job.white_id = to_participant(white).id.value;
        job.job_key = "pilot-league-" + std::to_string(index);
        job.seed = root_seed * 1000003 + index;
        league.push_back(play_generation_game(job, black, white, context, max_plies));
        std::cerr << "league " << index + 1 << "/" << configs.size() << '\n';
    }

    const LeagueParticipantConfig* greedy_config = nullptr;
    for (const auto& config : configs)
        if (config.name == "dg_balanced_r0")
            greedy_config = &config;
    std::vector<GeneratedGame> uniform;
    std::vector<GeneratedGame> greedy;
    for (std::size_t index = 0; index < control_games; ++index) {
        GameJob job;
        job.black_id = "control-uniform";
        job.white_id = "control-uniform";
        job.job_key = "pilot-uniform-" + std::to_string(index);
        job.seed = root_seed * 2000003 + index;
        uniform.push_back(play_chosen_game(job, uniform_chooser(), uniform_chooser(), "control", max_plies));
        job.black_id = to_participant(*greedy_config).id.value;
        job.white_id = job.black_id;
        job.job_key = "pilot-greedy-" + std::to_string(index);
        greedy.push_back(play_generation_game(job, *greedy_config, *greedy_config, context, max_plies));
        std::cerr << "control " << index + 1 << "/" << control_games << '\n';
    }

    const auto league_metrics = measure_pilot(league);
    const auto uniform_metrics = measure_pilot(uniform);
    const auto greedy_metrics = measure_pilot(greedy);
    std::cout << "| group | games | moves | replayed | abnormal | cutoff | duplicate | endgame | unique | useful | "
                 "material_blunder | allows_mate | entropy | cpu_s |\n";
    print_metrics("league", league_metrics);
    print_metrics("uniform", uniform_metrics);
    print_metrics("greedy", greedy_metrics);
    std::map<std::string, std::string> family_of;
    std::map<std::string, std::string> selector_of;
    for (const auto& config : configs) {
        const auto id = to_participant(config).id.value;
        family_of[id] = config.special ? std::string("special") : config.family;
        selector_of[id] =
            config.special ? std::string("special") : "r" + std::to_string(static_cast<int>(config.selector));
    }
    print_contributions("family", measure_contributions(league, family_of));
    print_contributions("selector", measure_contributions(league, selector_of));
    bool passed = true;
    for (const auto& check : judge_pilot(league_metrics, uniform_metrics, greedy_metrics, PilotThresholds{})) {
        std::cout << check.name << " value=" << check.value << " limit=" << check.limit << ' '
                  << (check.passed ? "pass" : "fail") << '\n';
        passed = passed && check.passed;
    }
    return passed ? 0 : 1;
}
