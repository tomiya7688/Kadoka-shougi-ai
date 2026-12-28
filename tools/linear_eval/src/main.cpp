/* {
  "責務": ["kadoka_linear_eval_train: 教師棋譜から再探索学習を回し、世代ごとの checkpoint と指標を出す（Issue #439）"]
} */

#include "kadoka/linear_eval/training.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>

/* {
  "責務": ["main: 引数を読み、学習または ablation を実行する"],
  "処理": ["1: 教師棋譜を読む 2: --ablation なら3段階を比べる 3: それ以外は世代ごとに学習して保存する"],
  "引数": ["argc: 引数の数", "argv: --teacher 棋譜 --out 出力先 [--generations N] [--depth D] [--features 0..2] [--resume checkpoint] [--ablation 1]"],
  "戻り値": ["成功は0、失敗は1"],
  "副作用": ["出力先に checkpoint を新規作成する"]
} */
int main(const int argc, char** argv) {
    try {
        std::map<std::string, std::string> args;
        for (int i = 1; i + 1 < argc; i += 2) {
            args[argv[i]] = argv[i + 1];
        }
        std::ifstream input(args.at("--teacher"));
        if (!input) {
            throw std::runtime_error("教師棋譜を開けません");
        }
        const kadoka::linear_eval::TeacherLoad load = kadoka::linear_eval::load_teacher_games(input);
        for (const std::string& error : load.errors) {
            std::cerr << error << '\n';
        }
        kadoka::linear_eval::TrainerConfig config;
        const int generations = args.count("--generations") != 0 ? std::stoi(args.at("--generations")) : 1;
        if (args.count("--depth") != 0) {
            config.extraction.depth = std::stoi(args.at("--depth"));
        }
        /* 駒価値だけでは静かな手の特徴差が無く学習が進まないため、CLI の既定は KKP まで使う。 */
        config.spec.set = kadoka::linear_eval::FeatureSet::material_kkp;
        if (args.count("--features") != 0) {
            const int set = std::stoi(args.at("--features"));
            if (set < 0 || set > 2) {
                throw std::invalid_argument("--features は0から2です");
            }
            config.spec.set = static_cast<kadoka::linear_eval::FeatureSet>(set);
        }
        if (args.count("--ablation") != 0) {
            for (const auto& result : kadoka::linear_eval::run_ablation(load.games, config, generations)) {
                std::cout << result.version << " holdout_top1=" << result.holdout.top1_agreement
                          << " holdout_loss=" << result.holdout.mean_loss << " nonzero=" << result.nonzero_weights
                          << " us_per_eval=" << result.microseconds_per_eval << '\n';
            }
            return 0;
        }
        const std::filesystem::path out(args.at("--out"));
        std::filesystem::create_directories(out);
        kadoka::linear_eval::Trainer trainer(load.games, config);
        if (args.count("--resume") != 0) {
            trainer.load(args.at("--resume"));
        }
        for (int i = 0; i < generations; ++i) {
            const auto report = trainer.run_generation();
            trainer.save(out / ("generation-" + std::to_string(report.generation) + ".ckpt"));
            std::cout << "generation=" << report.generation << " train_top1=" << report.train.top1_agreement
                      << " validation_top1=" << report.validation.top1_agreement
                      << " train_loss=" << report.train.mean_loss << " rank_flip=" << report.rank_flip_rate << '\n';
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "kadoka_linear_eval_train: " << error.what() << '\n';
        return 1;
    }
}
