#include "kadoka/memo/policy.hpp"

#include <fstream>
#include <iostream>
#include <sstream>

/* {"責務": "固定方策を読み込んでUSIエンジンとして動く", "引数": {"argv[1]": "方策ファイル（省略時は空の方策）"}, "戻り値": "読み込み失敗は1、それ以外は0"} */
int main(int argc, char** argv) {
    try {
        kadoka::memo::MemoPolicy policy;
        if (argc > 1) {
            std::ifstream file(argv[1], std::ios::binary);
            if (!file)
                throw std::runtime_error("cannot open policy file");
            std::ostringstream data;
            data << file.rdbuf();
            policy = kadoka::memo::MemoPolicy::deserialize(data.str());
        }
        kadoka::memo::MemoEngine engine(std::move(policy));
        kadoka::memo::run_usi(std::cin, std::cout, engine);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
