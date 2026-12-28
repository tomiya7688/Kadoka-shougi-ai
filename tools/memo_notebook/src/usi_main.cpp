#include "kadoka/memo/memo_notebook.hpp"

#include <iostream>

/*
{
  "責務": { "main": "誰かのメモ帳の USI エンジンを標準入出力で動かす" },
  "戻り値": { "code": "0" }
}
*/
int main() {
    kadoka::memo::run_usi(std::cin, std::cout, std::cerr);
    return 0;
}
