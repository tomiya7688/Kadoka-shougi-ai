#include "kadoka/mine_fox/fox_package.hpp"

#include <exception>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>

using namespace kadoka::shogi::mine_fox;

/*
{
  "責務": { "main": "一人ぼっちのキツネ コンの AI Package 実行口。標準入出力の行プロトコルで着手する" },
  "処理": [
    "--checkpoint があれば経験表を復元し、無ければ空の表を使う",
    "--seed で乱数の種、--trace で trace の追記先を指定する",
    "backend が付ける --kadoka-session は読み飛ばす",
    "入力の終端まで依頼へ応答する"
  ],
  "引数": { "argc": "引数の数", "argv": "--checkpoint・--seed・--trace とその値、--kadoka-session" },
  "戻り値": { "exit_code": "正常終了は 0、失敗は 1、使い方の誤りは 2" }
}
*/
int main(int argc, char** argv) {
    std::string checkpoint;
    std::string trace_path;
    FoxEngineConfig config;
    try {
        for (int index = 1; index < argc; ++index) {
            const std::string option = argv[index];
            if (option == "--kadoka-session") {
                continue; // Runtime の backend が末尾に付ける目印。値は無い
            }
            if (index + 1 >= argc || (option != "--checkpoint" && option != "--seed" && option != "--trace")) {
                std::cerr << "usage: kadoka_mine_fox_ai [--checkpoint path] [--seed n] [--trace path]\n";
                return 2;
            }
            const std::string value = argv[++index];
            if (option == "--checkpoint") {
                checkpoint = value;
            } else if (option == "--trace") {
                trace_path = value;
            } else {
                config.seed = std::stoull(value);
            }
        }
        auto store = std::make_shared<ExperienceStore>(checkpoint.empty() ? ExperienceStore{}
                                                                          : load_checkpoint_file(checkpoint));
        FoxEngine engine(store, config);
        std::ofstream trace;
        if (!trace_path.empty()) {
            trace.open(trace_path, std::ios::app);
            if (!trace) {
                std::cerr << "trace を開けません\n";
                return 1;
            }
        }
        serve_process_protocol(std::cin, std::cout, engine, trace_path.empty() ? nullptr : &trace);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
