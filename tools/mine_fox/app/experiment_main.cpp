#include "kadoka/mine_fox/fox_league.hpp"
#include "kadoka/mine_fox/fox_package.hpp"

#include <exception>
#include <iostream>
#include <memory>
#include <string>

using namespace kadoka::shogi;
using namespace kadoka::shogi::mine_fox;

/*
{
  "責務": { "main": "未学習のコンを相手に、世代ごとの学習効果を測る実験を実行する" },
  "処理": [
    "世代数・1世代の対局数・打ち切り手数・seed を引数から読む",
    "実験を実行して TSV を標準出力へ書き、--checkpoint があれば学習結果を保存する",
    "湯のみコウモリ（#57・#58）は未実装のため、相手は未学習のコンに固定する"
  ],
  "引数": { "argc": "引数の数", "argv": "--generations・--games・--max-plies・--seed・--checkpoint と値" },
  "戻り値": { "exit_code": "成功は 0、失敗は 1、使い方の誤りは 2" }
}
*/
int main(int argc, char** argv) {
    // 既定値は暫定 preset（#504）
    ExperimentConfig config;
    config.self_play.games = 10;
    config.self_play.max_plies = 256;
    std::string checkpoint;
    try {
        for (int index = 1; index < argc; index += 2) {
            const std::string option = argv[index];
            if (index + 1 >= argc) {
                std::cerr << "値がありません: " << option << '\n';
                return 2;
            }
            const std::string value = argv[index + 1];
            if (option == "--generations") {
                config.generations = static_cast<std::uint32_t>(std::stoul(value));
            } else if (option == "--games") {
                config.self_play.games = static_cast<std::uint32_t>(std::stoul(value));
            } else if (option == "--max-plies") {
                config.self_play.max_plies = static_cast<std::uint32_t>(std::stoul(value));
            } else if (option == "--seed") {
                config.self_play.seed = std::stoull(value);
            } else if (option == "--checkpoint") {
                checkpoint = value;
            } else {
                std::cerr << "未知の指定です: " << option << '\n';
                return 2;
            }
        }
        config.limits.max_plies = config.self_play.max_plies;
        auto store = std::make_shared<ExperienceStore>();
        FoxEngine baseline(std::make_shared<ExperienceStore>(), config.self_play.engine);
        std::cout << experiment_to_tsv(run_generation_experiment(store, baseline, config, Position::startpos()));
        if (!checkpoint.empty()) {
            save_checkpoint_file(*store, checkpoint);
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
