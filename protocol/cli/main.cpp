#include "kadoka/position.hpp"

#include <cstring>
#include <iostream>

// 使い方を指定の出力先に書く。
// {
//   責務: ["使い方の1行を出力先へ書く"],
//   引数: [
//     "out: 書き出す出力ストリーム（標準出力または標準エラー）"
//   ],
//   戻り値: ["なし"]
// }
void print_usage(std::ostream& out) {
    out << "usage: kadoka_shogi [--help]\n";
}

// CLI の入口。引数の契約は次のとおり。
// 引数なしは従来どおり起動の文言と startpos の SFEN を出して 0 で終わる。
// --help（引数がちょうど 1 個で --help）は使い方を標準出力に出して 0 で終わる。
// それ以外の引数は使い方を標準エラーに出して 2 で終わる。
// {
//   責務: ["引数を判定し、起動・使い方の表示・使い方の誤りのいずれかに分ける"],
//   引数: [
//     "argc: 引数の個数（プログラム名を含む）",
//     "argv: 引数の文字列の配列。argv[0] はプログラム名"
//   ],
//   戻り値: [
//     "0: 起動、または --help の表示が成功した時",
//     "2: 未知のオプションや余分な引数など、使い方が誤っている時"
//   ]
// }
int main(int argc, char** argv) {
    if (argc == 1) {
        const auto position = kadoka::shogi::Position::startpos();
        std::cout << "Kadoka Shougi AI bootstrap\n";
        std::cout << position.to_sfen() << '\n';
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "--help") == 0) {
        print_usage(std::cout);
        return 0;
    }
    print_usage(std::cerr);
    return 2;
}
