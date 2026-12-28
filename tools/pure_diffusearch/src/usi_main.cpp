#include "kadoka/diffusearch/lifecycle.hpp"
#include "kadoka/diffusearch/usi_session.hpp"

#include <exception>
#include <iostream>
#include <string>

/*
{
  "責務": { "main": "USI エンジン（引数なし）と ablation の表の出力（引数 --sweep）の入口" },
  "引数": { "argc・argv": "--sweep なら教師データを作って ablation を実行し TSV を出す" },
  "戻り値": { "exit_code": "成功は 0、失敗は 1" }
}
*/
int main(int argc, char** argv) {
    try {
        if (argc > 1 && std::string(argv[1]) == "--sweep") {
            using namespace kadoka::shogi::diffusearch;
            const MaterialTeacher teacher(1, 500);
            SweepConfig config;
            config.teacher.games = 10;
            std::cout << format_sweep(run_ablation_sweep(teacher, config));
        } else {
            kadoka::shogi::diffusearch::run_usi_session(std::cin, std::cout);
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
