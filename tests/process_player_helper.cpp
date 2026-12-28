#include <chrono>
#include <csignal>
#include <iostream>
#include <string>
#include <thread>
#ifndef _WIN32
#include <unistd.h>
#endif

namespace {

// {
//   責務: [option_value: --key=value 形式の引数を取り出す],
//   処理: [1: 前方一致する引数の残りを返す],
//   引数: [argc: 個数] [argv: 引数] [prefix: --key=],
//   戻り値: [value: 値。無ければ空]
// }
std::string option_value(int argc, char** argv, const std::string& prefix) {
    for (int index = 1; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument.rfind(prefix, 0) == 0)
            return argument.substr(prefix.size());
    }
    return {};
}

// {
//   責務: [send_move: 指し手の行動 JSON を1行返す],
//   処理: [1: USI の指し手を埋めて出力する],
//   引数: [usi: 指し手],
//   戻り値: [なし]
// }
void send_move(const std::string& usi) {
    std::cout << "{\"schema\":\"kadoka.player_action\",\"version\":1,\"type\":\"move\",\"move\":\"" << usi << "\"}"
              << std::endl;
}

} // namespace

// {
//   責務: [main: Player 通信の試験相手になる],
//   処理: [1: 起動引数を確かめる] [2: 観測行ごとに mode に応じて応答する] [3: ActionResult の受信内容を覚える],
//   引数: [argc: 個数] [argv: --mode= と --expect=],
//   戻り値: [code: 終了コード]
// }
int main(int argc, char** argv) {
    const std::string mode = option_value(argc, argv, "--mode=");
    const std::string expected = option_value(argc, argv, "--expect=");
    if (std::string(argv[argc - 1]) != "--kadoka-player-session")
        return 2;
    if (mode == "ignore_sigterm")
        std::signal(SIGTERM, SIG_IGN);

    const std::string illegal =
        "{\"schema\":\"kadoka.action_result\",\"version\":1,\"status\":\"illegal\",\"reason\":\"illegal_move\"}";
    const std::string accepted = "{\"schema\":\"kadoka.action_result\",\"version\":1,\"status\":\"accepted\"}";
    std::string line;
    std::string last_result;
    int requests = 0;

    while (std::getline(std::cin, line)) {
        if (line.find("\"kadoka.action_result\"") != std::string::npos) {
            last_result = line;
            continue;
        }
        ++requests;
#ifndef _WIN32
        if (mode == "close_stdin") {
            ::close(0);
            std::cout << "{\"schema\":\"kadoka.player_action\",\"version\":1,\"type\":\"resign\"}" << std::endl;
            return 0;
        }
#endif
        if (mode == "exit")
            return 7;
        if (mode == "timeout" || mode == "ignore_sigterm") {
            std::this_thread::sleep_for(std::chrono::seconds(2));
            return 0;
        }
        if (mode == "malformed") {
            std::cout << "not json" << std::endl;
        } else if (mode == "schema") {
            std::cout << "{\"schema\":\"other\",\"version\":1,\"type\":\"resign\"}" << std::endl;
        } else if (mode == "long") {
            std::cout << std::string(4096, 'x') << std::flush;
        } else if (mode == "double") {
            std::cout << "{\"schema\":\"kadoka.player_action\",\"version\":1,\"type\":\"resign\"}\n"
                         "{\"schema\":\"kadoka.player_action\",\"version\":1,\"type\":\"resign\"}"
                      << std::endl;
        } else if (mode == "resign") {
            std::cout << "{\"schema\":\"kadoka.player_action\",\"version\":1,\"type\":\"resign\"}" << std::endl;
        } else if (mode == "expect") {
            send_move(line == expected ? "7g7f" : "1a1a");
        } else {
            // 1回目は違法手、2回目は違法通知の受信後だけ合法手、3回目は受理通知の受信後だけ合法手を返す。
            if (requests == 1) {
                send_move("7g7e");
            } else if (requests == 2) {
                send_move(last_result == illegal ? "7g7f" : "1a1a");
            } else {
                send_move(last_result == accepted ? "3c3d" : "1a1a");
            }
        }
    }
    return 0;
}
