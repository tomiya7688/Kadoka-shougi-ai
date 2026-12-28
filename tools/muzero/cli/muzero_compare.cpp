#include "kadoka/muzero/search.hpp"

#include <chrono>
#include <iostream>
#include <map>
#include <memory>
#include <string>

/*
{
  "責務": { "main": "参照 Raw Model を自己対局で学習し、潜在探索と既知ルール探索を対局させて JSON を出力する" },
  "処理": [
    "--名前 値 の引数を読む。既定値は Preset の軽量 config（仮の値 #221）",
    "同じ representation と prediction を両方の探索で使い、違いを dynamics だけにする"
  ],
  "引数": { "argc": "引数の数", "argv": "games, simulations, latent, unroll, train-games, epochs, max-ply, seed" },
  "戻り値": { "code": "成功は 0、引数の誤りや実行失敗は 1" }
}
*/
int main(int argc, char** argv) {
    using namespace kadoka::shogi;
    try {
        std::map<std::string, std::uint64_t> options{{"--games", 4},       {"--simulations", 50}, // 仮の値 #221
                                                     {"--latent", 64},     {"--unroll", 3},       // 仮の値 #221
                                                     {"--train-games", 4}, {"--epochs", 2},       // 仮の値 #221
                                                     {"--max-ply", 160},   {"--seed", 1}};        // 仮の値 #221
        for (int i = 1; i < argc; i += 2) {
            if (i + 1 >= argc || !options.contains(argv[i])) {
                std::cerr << "usage: muzero_compare [--name value]...\n";
                return 1;
            }
            options[argv[i]] = std::stoull(argv[i + 1]);
        }
        auto model = std::make_shared<muzero::ReferenceModel>(options["--latent"], options["--seed"]);
        muzero::SearchConfig config;
        config.simulations = options["--simulations"];
        const muzero::PlanningEngine actor(model, nullptr, model, config);
        std::uint64_t samples = 0;
        float loss = 0.0F;
        for (std::uint64_t game = 0; game < options["--train-games"]; ++game) {
            const auto data = muzero::self_play_samples(
                actor, options["--unroll"], static_cast<std::uint32_t>(options["--max-ply"]), options["--seed"] + game);
            for (std::uint64_t epoch = 0; epoch < options["--epochs"]; ++epoch) {
                loss = 0.0F;
                for (const auto& sample : data) {
                    loss += model->train(sample, 0.01F); // 仮の学習率 #221
                }
                loss /= static_cast<float>(data.empty() ? 1 : data.size());
            }
            samples += data.size();
        }
        muzero::PlanningEngine latent(model, model, model, config);
        muzero::PlanningEngine rules(model, nullptr, model, config);
        const auto report = muzero::play_match(latent, rules, static_cast<std::uint32_t>(options["--games"]), 4,
                                               static_cast<std::uint32_t>(options["--max-ply"]), options["--seed"], {});
        /*
        {
          "責務": { "side": "片側の集計を JSON にする" },
          "引数": { "s": "集計" },
          "戻り値": { "json": "勝ち数、手数、1手あたりの nodes と秒" }
        }
        */
        const auto side = [](const muzero::SideStats& s) {
            const double moves = s.moves == 0 ? 1.0 : static_cast<double>(s.moves);
            return "{\"wins\":" + std::to_string(s.wins) + ",\"moves\":" + std::to_string(s.moves) +
                   ",\"nodes_per_move\":" + std::to_string(static_cast<double>(s.nodes) / moves) +
                   ",\"seconds_per_move\":" + std::to_string(std::chrono::duration<double>(s.elapsed).count() / moves) +
                   "}";
        };
        std::cout << "{\"train_samples\":" << samples << ",\"last_loss\":" << loss
                  << ",\"latent\":" << side(report.first) << ",\"known_rules\":" << side(report.second)
                  << ",\"draws\":" << report.draws << "}\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
