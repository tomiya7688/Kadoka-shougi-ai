#include "kadoka/best/participant_registry.hpp"

#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

// {
//   責務: [main: 手法 manifest から変換した登録情報（#209）を ParticipantRegistry が読み込めることを確認する]
//   引数: [argv[1]: technique_manifest.py の出力と一致する fixture のパス]
//   戻り値: [ID の再計算を含めて読み込めて、再保存が一致すれば0]
//   処理: [1: fixture を deserialize_registry で検証し、3件と再保存の一致を確かめる]
// }
int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "fixture path is required\n";
        return 2;
    }
    std::ifstream input(argv[1], std::ios::binary);
    const std::string document{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    try {
        const auto registry = kadoka::best::deserialize_registry(document);
        if (registry.participants().size() != 3 || kadoka::best::serialize_registry(registry) != document) {
            std::cerr << "converted participants must round-trip\n";
            return 1;
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
