// {
//   責務: [kadoka_banken_nunu_bridge: 番犬ヌーヌーの接続（定跡候補・Dataset 登録・Model 登録）を Python から呼ぶ実行ファイル],
//   処理: [1: 第 1 引数で動作を選ぶ] [2: 標準入力と引数を読む] [3: 結果を標準出力へ書く] [4: 失敗は標準エラーに書き終了コード 1 にする],
//   引数: [opening <book.tsv>: 定跡の行を読み、標準入力の局面識別子へ候補を返す] [dataset-add <registry_dir>: 標準入力 1 行を Dataset Registry へ登録する] [model-add <registry_dir>: 標準入力 1 行を Model Registry へ登録する],
//   戻り値: [0: 成功] [1: 失敗] [2: 使い方の誤り]
// }

#include "kadoka/banken_nunu/bridge.hpp"

#include <exception>
#include <fstream>
#include <iostream>
#include <string>

namespace {

// {
//   責務: [print_usage: 使い方を標準エラーへ書く],
//   処理: [1: 3 つの動作を書く],
//   引数: [],
//   戻り値: [],
//   副作用: [標準エラーへ書く]
// }
void print_usage() {
    std::cerr << "usage: kadoka_banken_nunu_bridge opening <book.tsv> | dataset-add <registry_dir> | model-add "
                 "<registry_dir>\n";
}

// {
//   責務: [run_opening: 定跡の行を読んで OpeningProvider を作り、標準入力の問い合わせに答える],
//   処理: [1: 定跡ファイルを開く] [2: 行を読む] [3: provider を作る] [4: 問い合わせに答える],
//   引数: [book_path: 定跡ファイル],
//   戻り値: [0 または 1],
//   副作用: [標準出力へ候補を書く]
// }
int run_opening(const std::string& book_path) {
    std::ifstream book(book_path);
    if (!book) {
        std::cerr << "定跡ファイルを開けません\n";
        return 1;
    }
    std::vector<kadoka::banken_nunu::BookRow> rows;
    std::string line;
    while (std::getline(book, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            continue;
        }
        rows.push_back(kadoka::banken_nunu::parse_book_row(line));
    }
    const auto provider = kadoka::banken_nunu::build_opening_provider(rows);
    kadoka::banken_nunu::answer_opening_queries(provider, std::cin, std::cout);
    return 0;
}

// {
//   責務: [run_registry_line: 標準入力の 1 行を読み、登録の関数へ渡す],
//   処理: [1: 標準入力から 1 行読む] [2: 登録関数を呼ぶ],
//   引数: [registry_dir: registry の保存先] [add: 登録関数（行・保存先・出力を受ける）]
//   戻り値: [0 または 1],
//   副作用: [registry_dir へ書く]
// }
template <typename AddFunction> int run_registry_line(const std::string& registry_dir, AddFunction add) {
    std::string line;
    if (!std::getline(std::cin, line)) {
        std::cerr << "標準入力に行がありません\n";
        return 1;
    }
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    add(registry_dir, line, std::cout);
    return 0;
}

} // namespace

// {
//   責務: [main: 動作を選び、例外を標準エラーと終了コードへ変換する],
//   処理: [1: 引数を確かめる] [2: 動作を実行する] [3: 例外を 1 に変換する],
//   引数: [argc: 引数の数] [argv: 引数],
//   戻り値: [終了コード]
// }
int main(int argc, char** argv) {
    if (argc != 3) {
        print_usage();
        return 2;
    }
    const std::string command = argv[1];
    const std::string target = argv[2];
    try {
        if (command == "opening") {
            return run_opening(target);
        }
        if (command == "dataset-add") {
            return run_registry_line(target, [](const std::string& dir, const std::string& line, std::ostream& out) {
                kadoka::banken_nunu::add_dataset(dir, line, out);
            });
        }
        if (command == "model-add") {
            return run_registry_line(target, [](const std::string& dir, const std::string& line, std::ostream& out) {
                kadoka::banken_nunu::add_model(dir, line, out);
            });
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    print_usage();
    return 2;
}
