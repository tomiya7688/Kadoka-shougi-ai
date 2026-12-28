#include "kadoka/mine_fox/experiment.hpp"
#include "kadoka/mine_fox/kifu_import.hpp"
#include "kadoka/mine_fox/training_runner.hpp"
#include "kadoka/usi.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::mine_fox;

namespace {

using Options = std::map<std::string, std::string>;

/*
{
  "責務": { "number": "任意の非負整数オプションを読む" },
  "引数": { "options": "オプション", "name": "名前", "fallback": "未指定時の値" },
  "戻り値": { "value": "値" },
  "エラー": { "std::invalid_argument": "数字以外を含む" }
}
*/
std::uint64_t number(const Options& options, const std::string& name, std::uint64_t fallback) {
    const auto found = options.find(name);
    if (found == options.end()) {
        return fallback;
    }
    if (found->second.empty() || found->second.find_first_not_of("0123456789") != std::string::npos) {
        throw std::invalid_argument("not a number: " + name);
    }
    return std::stoull(found->second);
}

/*
{
  "責務": { "open_store": "--checkpoint があれば復元し、無ければ空の store を作る" },
  "引数": { "options": "オプション", "required": "true ならファイルが存在しなければ拒否する" },
  "戻り値": { "store": "経験表" },
  "エラー": { "std::runtime_error": "必要なファイルが無い" }
}
*/
std::shared_ptr<ExperienceStore> open_store(const Options& options, bool required) {
    const auto found = options.find("checkpoint");
    if (found != options.end() && std::filesystem::exists(found->second)) {
        return std::make_shared<ExperienceStore>(load_checkpoint_file(found->second));
    }
    if (required && found != options.end()) {
        throw std::runtime_error("checkpoint not found: " + found->second);
    }
    return std::make_shared<ExperienceStore>();
}

/*
{
  "責務": { "self_play_config": "オプションから自己対局の設定を作る" },
  "引数": { "options": "--games --seed --max-plies" },
  "戻り値": { "config": "設定" }
}
*/
SelfPlayConfig self_play_config(const Options& options) {
    SelfPlayConfig config;
    config.games = static_cast<std::uint32_t>(number(options, "games", 1));
    config.seed = number(options, "seed", 1);
    config.max_plies = static_cast<std::uint32_t>(number(options, "max-plies", config.max_plies));
    return config;
}

/*
{
  "責務": { "move_record": "指し手を process backend の応答行にする" },
  "引数": { "move": "合法手" },
  "戻り値": { "line": "move normal ... か move drop ..." }
}
*/
std::string move_record(const Move& move) {
    const std::string to = std::to_string(move.to.file) + " " + std::to_string(move.to.rank);
    if (move.from) {
        return "move normal " + std::to_string(move.from->file) + " " + std::to_string(move.from->rank) + " " + to +
               (move.promote ? " 1" : " 0");
    }
    return std::string("move drop ") + move_to_usi(move).substr(0, 1) + " " + to;
}

/*
{
  "責務": { "play": "PersistentProcessAIBackend の行プロトコルで着手を返し続ける" },
  "処理": [
    "request ブロックを読み、sfen の局面を FoxEngine に渡す",
    "相互入玉の提案は辞退する。合法手が無ければ投了する",
    "--trace があれば固有 trace を1行ずつ追記する。対局中は学習しない"
  ],
  "引数": { "options": "--checkpoint --seed --trace" },
  "戻り値": "なし",
  "副作用": { "標準入出力": "プロトコル", "trace ファイル": "追記" },
  "エラー": { "std::invalid_argument": "要求が不正" }
}
*/
void play(const Options& options) {
    FoxEngineConfig config;
    config.seed = number(options, "seed", 1);
    FoxEngine engine(open_store(options, true), config);
    std::ofstream trace;
    if (const auto found = options.find("trace"); found != options.end()) {
        trace.open(found->second, std::ios::app);
        if (!trace) {
            throw std::runtime_error("cannot open trace: " + found->second);
        }
    }
    for (std::string line; std::getline(std::cin, line);) {
        if (line.rfind("request ", 0) != 0) {
            continue;
        }
        const std::string id = line.substr(8);
        std::string sfen;
        bool impasse_offer = false;
        while (std::getline(std::cin, line) && line != "end") {
            if (line.rfind("sfen ", 0) == 0) {
                sfen = line.substr(5);
            } else if (line == "interaction mutual_impasse_offer") {
                impasse_offer = true;
            }
        }
        std::cout << "result " << id << '\n';
        if (impasse_offer) {
            std::cout << "agreement decline\nend\n" << std::flush;
            continue;
        }
        const SearchResult result = engine.search(Position::from_sfen(sfen), SearchLimits{});
        if (result.nodes == 0) {
            std::cout << "action resign\n";
        } else {
            std::cout << move_record(result.best_move) << "\nscore_cp " << result.score_cp << "\nnodes " << result.nodes
                      << "\ndepth " << result.depth << "\ninfo " << result.info << '\n';
            if (trace.is_open()) {
                trace << trace_to_json(engine.last_trace()) << std::endl;
            }
        }
        std::cout << "end\n" << std::flush;
    }
}

/*
{
  "責務": { "run": "サブコマンド train・import・play・experiment を実行する" },
  "引数": { "command": "サブコマンド", "options": "--name value の組" },
  "戻り値": "なし",
  "副作用": { "ファイル": "train と import は --checkpoint を更新する" },
  "エラー": { "std::invalid_argument": "未知のコマンド、必要なオプションの欠落" }
}
*/
void run(const std::string& command, const Options& options) {
    if (command == "play") {
        play(options);
        return;
    }
    if (command == "experiment") {
        ExperimentConfig config;
        config.generations = static_cast<std::uint32_t>(number(options, "generations", 3));
        config.self_play = self_play_config(options);
        config.evaluation_games = static_cast<std::uint32_t>(number(options, "eval-games", 2));
        config.evaluation_limits.max_plies = config.self_play.max_plies;
        UniformLegalEngine opponent(config.self_play.seed);
        std::cout << "generation\tpositions\taggregation\treuse\tbytes\tposition_keys\tpath_keys\twins\tlosses\t"
                     "draws\tunknown_rate\n";
        for (const GenerationRow& row :
             run_experiment(open_store(options, false), opponent, config, Position::startpos())) {
            std::cout << row.generation << '\t' << row.store.positions << '\t' << row.store.aggregation_ratio << '\t'
                      << row.store.reuse_ratio << '\t' << row.store.approx_bytes << '\t' << row.visited_position_keys
                      << '\t' << row.visited_path_keys << '\t' << row.evaluation.fox_wins << '\t'
                      << row.evaluation.opponent_wins << '\t' << row.evaluation.draws << '\t'
                      << row.unknown_position_rate << '\n';
        }
        return;
    }
    const auto checkpoint = options.find("checkpoint");
    if (checkpoint == options.end()) {
        throw std::invalid_argument("--checkpoint is required");
    }
    const std::shared_ptr<ExperienceStore> store = open_store(options, false);
    if (command == "train") {
        TrainingRunnerRequest request;
        request.cores = static_cast<std::uint32_t>(number(options, "cores", 1));
        request.self_play = self_play_config(options);
        const TrainingRunnerResult result = run_training_via_runner(store, request, Position::startpos());
        std::cout << "games " << result.report.games << " positions " << result.report.positions_after << '\n';
    } else if (command == "import") {
        const auto kifu = options.find("kifu");
        std::ifstream in(kifu == options.end() ? std::string() : kifu->second, std::ios::binary);
        if (!in) {
            throw std::invalid_argument("--kifu must be a readable file");
        }
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        TabularReturnLearner learner;
        const ImportReport report = import_external_games(*store, learner, text);
        std::cout << "games " << report.games << " experiences " << report.experiences << '\n';
    } else {
        throw std::invalid_argument("unknown command: " + command);
    }
    save_checkpoint_file(*store, checkpoint->second);
}

} // namespace

/*
{
  "責務": { "main": "引数を分解して run を呼ぶ" },
  "引数": { "argc": "引数の数", "argv": "command [--name value]...。値なしの --kadoka-session は無視する" },
  "戻り値": { "code": "成功 0、失敗 1" }
}
*/
int main(int argc, char** argv) {
    try {
        std::vector<std::string> args;
        for (int index = 1; index < argc; ++index) {
            // PersistentProcessAIBackend が末尾に足す値なしの目印は読み飛ばす
            if (std::string(argv[index]) != "--kadoka-session") {
                args.emplace_back(argv[index]);
            }
        }
        if (args.empty() || args.size() % 2 != 1) {
            throw std::invalid_argument("usage: kadoka_mine_fox train|import|play|experiment [--name value]...");
        }
        Options options;
        for (std::size_t index = 1; index < args.size(); index += 2) {
            const std::string& name = args[index];
            if (name.rfind("--", 0) != 0) {
                throw std::invalid_argument("option must start with --: " + name);
            }
            options[name.substr(2)] = args[index + 1];
        }
        run(args[0], options);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
