// {
//   責務: [kadoka_mine_fox: 一人ぼっちのキツネ コンの着手（AI Package 用）・学習・世代評価を行う実行ファイル],
//   使い方: [play --observation FILE [--checkpoint FILE] [--seed N]] [train --out FILE [--checkpoint FILE] [--games N] [--max-plies N]]
//           [experiment [--generations N] [--games N] [--eval-games N] [--max-plies N] [--seed N]]
// }

#include "kadoka/mine_fox/experiment.hpp"
#include "kadoka/mine_fox/player_adapter.hpp"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::shogi;
using namespace kadoka::shogi::mine_fox;

using Options = std::map<std::string, std::string>;

/*
{
  "責務": { "read_file": "ファイル全体を読む" },
  "引数": { "path": "読むファイル" },
  "戻り値": { "text": "内容" },
  "エラー": { "std::runtime_error": "開けない" }
}
*/
std::string read_file(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("cannot read " + path);
    }
    return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

/*
{
  "責務": { "number": "数値の option を読む" },
  "引数": { "options": "option 表", "name": "名前", "fallback": "省略時の値" },
  "戻り値": { "value": "0 以上の整数" },
  "エラー": { "std::invalid_argument": "数字以外を含む" }
}
*/
std::uint32_t number(const Options& options, const std::string& name, std::uint32_t fallback) {
    const auto found = options.find(name);
    if (found == options.end()) {
        return fallback;
    }
    if (found->second.empty() || found->second.find_first_not_of("0123456789") != std::string::npos) {
        throw std::invalid_argument(name + " must be a non-negative integer");
    }
    return static_cast<std::uint32_t>(std::stoul(found->second));
}

/*
{
  "責務": { "load_store": "checkpoint の指定があれば復元し、無ければ空の経験表を作る" },
  "引数": { "options": "option 表" },
  "戻り値": { "store": "経験表" }
}
*/
std::shared_ptr<ExperienceStore> load_store(const Options& options) {
    const auto found = options.find("--checkpoint");
    if (found == options.end()) {
        return std::make_shared<ExperienceStore>();
    }
    return std::make_shared<ExperienceStore>(deserialize_checkpoint(read_file(found->second)));
}

/*
{
  "責務": { "run": "サブコマンドを実行する" },
  "処理": [
    "play は観測 JSON に行動 JSON を標準出力で返し、固有 trace を標準エラーへ出す",
    "train は 1 コアの runner 経由で自己対局学習し checkpoint を書く",
    "experiment は一様ランダム相手との世代評価を TSV で出す"
  ],
  "引数": { "command": "サブコマンド", "options": "option 表" },
  "エラー": { "std::invalid_argument": "未知のサブコマンドや必須 option の欠落" }
}
*/
void run(const std::string& command, const Options& options) {
    const auto store = load_store(options);
    if (command == "play") {
        FoxEngineConfig config;
        config.seed = number(options, "--seed", 1);
        config.exploration.kind = ExplorationKind::Greedy;
        FoxEngine engine(store, config);
        std::cout << answer_player_observation(engine, read_file(options.at("--observation"))) << '\n';
        std::cerr << trace_to_json(engine.last_trace()) << '\n';
        return;
    }
    TrainingRunnerRequest request;
    request.self_play.games = number(options, "--games", 10);
    request.self_play.max_plies = number(options, "--max-plies", 256);
    request.self_play.seed = number(options, "--seed", 1);
    if (command == "train") {
        const std::string& out_path = options.at("--out");
        const TrainingRunnerResult result = run_training_via_runner(store, request, Position::startpos());
        std::ofstream out(out_path, std::ios::binary);
        out << result.checkpoint;
        out.close();
        if (!out) {
            throw std::runtime_error("cannot write " + out_path);
        }
        std::cout << "games=" << result.report.games << " plies=" << result.report.plies
                  << " positions=" << result.report.positions_after << '\n';
        return;
    }
    if (command == "experiment") {
        GenerationExperimentConfig config;
        config.generations = number(options, "--generations", 3);
        config.eval_games = number(options, "--eval-games", 10);
        config.training = request;
        config.eval_limits.max_plies = request.self_play.max_plies;
        // 相手は未学習・探索率 1 のコン（一様ランダム）。
        FoxEngineConfig random_config;
        random_config.exploration.kind = ExplorationKind::EpsilonGreedy;
        random_config.exploration.epsilon = 1.0;
        FoxEngine random(std::make_shared<ExperienceStore>(), random_config);
        std::cout << format_experiment_tsv(run_generation_experiment(store, random, config, Position::startpos()));
        return;
    }
    throw std::invalid_argument("unknown command: " + command);
}

} // namespace

/*
{
  "責務": { "main": "引数を option 表にして run を呼ぶ" },
  "引数": { "argc": "引数の数", "argv": "サブコマンドと --name value の組" },
  "戻り値": { "status": "成功 0、失敗 2" }
}
*/
int main(int argc, char** argv) {
    try {
        if (argc < 2 || argc % 2 != 0) {
            throw std::invalid_argument("usage: kadoka_mine_fox play|train|experiment [--name value]...");
        }
        Options options;
        for (int index = 2; index < argc; index += 2) {
            options[argv[index]] = argv[index + 1];
        }
        run(argv[1], options);
        return 0;
    } catch (const std::exception& error) {
        std::fputs(error.what(), stderr);
        std::fputc('\n', stderr);
        return 2;
    }
}
