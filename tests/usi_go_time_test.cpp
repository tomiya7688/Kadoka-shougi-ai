#include "go_time.hpp"

#include <cstdint>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::Color;
using kadoka::usi_engine::compute_time_limit_ms;

// {
//   責務: [split: 空白区切りの文字列を語の列にする],
//   処理: [1: 空白で区切る],
//   引数: [line: go コマンドの文字列],
//   戻り値: [tokens: 語の列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<std::string> split(const std::string& line) {
    std::istringstream stream(line);
    std::vector<std::string> tokens;
    for (std::string token; stream >> token;) {
        tokens.push_back(token);
    }
    return tokens;
}

// {
//   責務: [require: 条件が偽なら失敗理由つきで例外を送出する],
//   処理: [1: 条件を確かめる],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [expect: go の文字列と手番から求めた思考時間が期待値と一致することを確かめる],
//   処理: [1: 語に分ける] [2: 時間を求める] [3: 期待値と比べる],
//   引数: [line: go コマンド] [side: 手番] [expected: 期待する思考時間（空なら時間制限なし）],
//   戻り値: [],
//   エラー: [不一致ならruntime_error]
// }
void expect(const std::string& line, const Color side, const std::optional<std::int64_t> expected) {
    const auto actual = compute_time_limit_ms(split(line), side);
    require(actual == expected, "unexpected time limit for: " + line);
}

} // namespace

int main() {
    try {
        // 時間の指定が無ければ時間制限なし。nodes だけでも同じ。
        expect("go", Color::Black, std::nullopt);
        expect("go nodes 5000", Color::Black, std::nullopt);
        // movetime は他の指定より優先する。
        expect("go movetime 700 btime 60000 wtime 60000 byoyomi 1000", Color::Black, 700);
        // 手番側の残り時間を 30 で割る（先手は btime、後手は wtime）。
        expect("go btime 60000 wtime 3000", Color::Black, 2000);
        expect("go btime 60000 wtime 3000", Color::White, 100);
        // byoyomi は加える。byoyomi だけでもよい。
        expect("go btime 60000 wtime 60000 byoyomi 1000", Color::Black, 3000);
        expect("go byoyomi 2000", Color::White, 2000);
        // 加算は配分に使わない。
        expect("go btime 30000 wtime 30000 binc 5000 winc 5000", Color::Black, 1000);
        // 0 や読めない値でも 1 ミリ秒以上にする／無視する。
        expect("go btime 0 wtime 0", Color::Black, 1);
        expect("go movetime abc", Color::Black, std::nullopt);
        expect("go nodes 100 movetime 300", Color::Black, 300);
    } catch (const std::exception& error) {
        std::cerr << "usi_go_time_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
