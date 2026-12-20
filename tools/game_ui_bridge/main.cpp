#include "kadoka/game_ui/game_session.hpp"

#include <cstddef>
#include <iostream>
#include <string>

/*
{
  "責務": { "main": "標準入力の1行1要求を、1局の GameSession に渡し、1行1応答を標準出力へ書く" },
  "処理": [
    "標準入力から1行ずつ読む（空行は無視する）",
    "1行が上限を超えたら、その要求を拒否する応答を返す",
    "GameSession::handle_request の応答を1行で書き、毎回フラッシュする",
    "標準入力が閉じたら終了する"
  ],
  "引数": {},
  "戻り値": { "code": "終了コード（0 は正常終了）" },
  "副作用": ["標準入出力を使う"],
  "エラー": { "request_too_large": "1行が 65536 バイトを超える" },
  "補足": ["画面サーバー（tools/ui_server/serve.py）が子プロセスとして起動する"]
}
*/
int main() {
    // 1行の上限。JSON の要求としては十分に大きく、無制限の読み込みを防ぐ
    constexpr std::size_t kMaxLineBytes = 65536;
    kadoka::game_ui::GameSession session;
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) {
            continue;
        }
        if (line.size() > kMaxLineBytes) {
            std::cout << "{\"ok\":false,\"error\":\"request_too_large\",\"state\":null}\n" << std::flush;
            continue;
        }
        std::cout << session.handle_request(line) << '\n' << std::flush;
    }
    return 0;
}
