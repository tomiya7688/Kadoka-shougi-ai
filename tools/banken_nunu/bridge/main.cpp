// {
//   責務: [kadoka_banken_nunu_bridge: 番犬ヌーヌーの定跡 TSV を読み、標準入力の局面ごとに定跡候補を標準出力へ返す。登録（dataset-add・model-add）も行う実行ファイル],
//   依存: [kadoka/banken_nunu/opening_bridge.hpp] [kadoka/banken_nunu/registry_bridge.hpp]
// }

#include "kadoka/banken_nunu/opening_bridge.hpp"
#include "kadoka/banken_nunu/registry_bridge.hpp"
#include "kadoka/dataset/dataset_registry.hpp"
#include "kadoka/model_registry/model_registry.hpp"

#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {

// {
//   責務: [print_usage: 使い方を標準エラーへ書く],
//   処理: [1: 使い方の 2 行を書く],
//   引数: [],
//   戻り値: [],
//   副作用: [標準エラーへ書く],
//   エラー: [なし]
// }
void print_usage() {
    std::cerr << "usage: kadoka_banken_nunu_bridge opening <book.tsv>\n"
              << "       kadoka_banken_nunu_bridge dataset-add <registry_dir>\n"
              << "       kadoka_banken_nunu_bridge model-add <registry_dir>\n";
}

// {
//   責務: [run_opening: opening 動作を実行する],
//   処理: [1: 定跡 TSV を開く] [2: 行を読み、USI を検査して供給源を作る] [3: 標準入力の局面ごとに候補を書く],
//   引数: [book_path: 定跡 TSV のパス],
//   戻り値: [exit_code: 0 は成功、1 は失敗],
//   副作用: [標準入力を読み、標準出力と標準エラーへ書く],
//   エラー: [定跡の不正・書込み失敗は 1 を返す（理由は標準エラーへ書く）]
// }
int run_opening(const std::string& book_path) {
    std::ifstream book(book_path);
    if (!book) {
        std::cerr << "kadoka_banken_nunu_bridge: 定跡を開けません: " << book_path << '\n';
        return 1;
    }
    try {
        const auto rows = kadoka::banken_nunu::read_book_rows(book);
        const auto provider = kadoka::banken_nunu::build_opening_provider(rows);
        kadoka::banken_nunu::run_opening_queries(provider, std::cin, std::cout);
        std::cout.flush();
        if (!std::cout) {
            std::cerr << "kadoka_banken_nunu_bridge: 標準出力への書込みに失敗しました\n";
            return 1;
        }
    } catch (const std::exception& error) {
        std::cerr << "kadoka_banken_nunu_bridge: " << error.what() << '\n';
        return 1;
    }
    return 0;
}

// {
//   責務: [run_dataset: dataset-add 動作を実行する],
//   処理: [1: 登録先の Dataset registry を開く] [2: 標準入力の 1 行を登録する] [3: 結果（added か exists）を書く],
//   引数: [registry_dir: Dataset registry の保存先],
//   戻り値: [exit_code: 0 は成功、1 は失敗],
//   副作用: [registry_dir へ書き込み、標準出力と標準エラーへ書く],
//   エラー: [行の誤り・登録の失敗は 1 を返す（理由は標準エラーへ書く）]
// }
int run_dataset(const std::string& registry_dir) {
    try {
        kadoka::dataset::DatasetRegistry registry{std::filesystem::path(registry_dir)};
        kadoka::banken_nunu::run_dataset_add(registry, std::cin, std::cout);
        std::cout.flush();
        if (!std::cout) {
            std::cerr << "kadoka_banken_nunu_bridge: 標準出力への書込みに失敗しました\n";
            return 1;
        }
    } catch (const std::exception& error) {
        std::cerr << "kadoka_banken_nunu_bridge: " << error.what() << '\n';
        return 1;
    }
    return 0;
}

// {
//   責務: [run_model: model-add 動作を実行する],
//   処理: [1: 登録先の Model registry を開く] [2: 標準入力の 1 行を登録する] [3: 結果（added か exists）を書く],
//   引数: [registry_dir: Model registry の保存先],
//   戻り値: [exit_code: 0 は成功、1 は失敗],
//   副作用: [registry_dir へ書き込み、標準出力と標準エラーへ書く],
//   エラー: [行の誤り・登録の失敗は 1 を返す（理由は標準エラーへ書く）]
// }
int run_model(const std::string& registry_dir) {
    try {
        kadoka::model_registry::LocalModelRegistry registry{std::filesystem::path(registry_dir)};
        kadoka::banken_nunu::run_model_add(registry, std::cin, std::cout);
        std::cout.flush();
        if (!std::cout) {
            std::cerr << "kadoka_banken_nunu_bridge: 標準出力への書込みに失敗しました\n";
            return 1;
        }
    } catch (const std::exception& error) {
        std::cerr << "kadoka_banken_nunu_bridge: " << error.what() << '\n';
        return 1;
    }
    return 0;
}

} // namespace

// {
//   責務: [main: 動作（opening・dataset-add・model-add）を実行し、成功なら 0、失敗なら 1 を返す],
//   処理: [1: 引数の個数と動作名を確かめる] [2: 動作に応じて run_opening・run_dataset・run_model を呼ぶ],
//   引数: [argc: 引数の数] [argv: 引数（動作名と、その引数）],
//   戻り値: [exit_code: 0 は成功、1 は失敗（標準エラーに 1 行の理由を書く）],
//   副作用: [標準入力を読み、標準出力と標準エラーへ書く。登録系は保存先へ書く],
//   エラー: [引数の誤り・不正な入力・登録の失敗は 1 を返す]
// }
int main(int argc, char* argv[]) {
    if (argc != 3) {
        print_usage();
        return 1;
    }
    const std::string command(argv[1]);
    if (command == "opening") {
        return run_opening(argv[2]);
    }
    if (command == "dataset-add") {
        return run_dataset(argv[2]);
    }
    if (command == "model-add") {
        return run_model(argv[2]);
    }
    print_usage();
    return 1;
}
