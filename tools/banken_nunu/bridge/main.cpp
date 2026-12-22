// {
//   責務: [kadoka_banken_nunu_bridge: 番犬ヌーヌーの定跡 TSV を読み、標準入力の局面ごとに定跡候補を標準出力へ返す実行ファイル],
//   依存: [kadoka/banken_nunu/opening_bridge.hpp]
// }

#include "kadoka/banken_nunu/opening_bridge.hpp"

#include <exception>
#include <fstream>
#include <iostream>
#include <string>

namespace {

// {
//   責務: [print_usage: 使い方を標準エラーへ書く],
//   処理: [1: 使い方の 1 行を書く],
//   引数: [],
//   戻り値: [],
//   副作用: [標準エラーへ書く],
//   エラー: [なし]
// }
void print_usage() {
    std::cerr << "usage: kadoka_banken_nunu_bridge opening <book.tsv>\n";
}

} // namespace

// {
//   責務: [main: opening 動作を実行し、成功なら 0、失敗なら 1 を返す],
//   処理: [1: 引数を確かめる] [2: 定跡 TSV を開き、USI を検査して供給源を作る] [3: 標準入力の局面ごとに候補を書く],
//   引数: [argc: 引数の数] [argv: 引数（opening と定跡 TSV のパス）],
//   戻り値: [exit_code: 0 は成功、1 は失敗（標準エラーに 1 行の理由を書く）],
//   副作用: [標準入力を読み、標準出力と標準エラーへ書く],
//   エラー: [引数の誤り・定跡の不正・合法でない USI・書込み失敗は 1 を返す]
// }
int main(int argc, char* argv[]) {
    if (argc != 3 || std::string(argv[1]) != "opening") {
        print_usage();
        return 1;
    }
    std::ifstream book(argv[2]);
    if (!book) {
        std::cerr << "kadoka_banken_nunu_bridge: 定跡を開けません: " << argv[2] << '\n';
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
