#include "kadoka/katai/katai_usi.hpp"

#include <iostream>

// {
//   責務: [main: かたいやつの USI エンジンを標準入力と標準出力で動かす],
//   処理: [1: 既定の選択設定で USI セッションを走らせる] [2: セッションの戻り値を終了コードにする],
//   引数: [なし],
//   戻り値: [status: セッションの終了コード（正常なら0）],
//   副作用: [標準入力を読み、標準出力へ書く],
//   エラー: [不正なコマンドは USI の info string で報告する]
// }
int main() {
    return kadoka::katai::run_usi_session(std::cin, std::cout, kadoka::katai::KataiConfig{});
}
