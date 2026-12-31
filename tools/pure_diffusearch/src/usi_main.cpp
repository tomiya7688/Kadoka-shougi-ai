#include "kadoka/diffusearch/usi_session.hpp"

#include <iostream>

/*
{
  "責務": { "main": "標準入出力で「誰も知らないせかい」の USI エンジンを動かす" },
  "戻り値": { "exit_code": "正常終了は 0" }
}
*/
int main() {
    return kadoka::shogi::diffusearch::run_usi_session(std::cin, std::cout);
}
