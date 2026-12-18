/* {
  "責務": { "kadoka_tsumeru_usi（#196）": "つめるやつを USI エンジンとして標準入出力で動かす実行ファイル" },
  "依存": ["kadoka/tsumeru/tsumeru_usi.hpp（run_tsumeru_usi）"],
  "補足": ["既定の設定（seed 1・版 tsumeru-v1・N=3・ノード上限 2000）で動く"]
} */

#include "kadoka/tsumeru/tsumeru_usi.hpp"

#include <iostream>

/* {
  "責務": { "main": "標準入力の USI コマンドを run_tsumeru_usi に渡す" },
  "戻り値": { "exit_code": "run_tsumeru_usi の結果" },
  "副作用": "標準入出力を使う",
  "エラー": "なし"
} */
int main() {
    return kadoka::tsumeru::run_tsumeru_usi(std::cin, std::cout);
}
