#pragma once

// {
//   責務: [USI の go コマンドの語から、1 手の思考時間（ミリ秒）を決める関数を提供する],
//   依存: [kadoka_shogi_core（Color）]
// }

#include "kadoka/types.hpp"

#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace kadoka::usi_engine {

// 残り時間を 1 手に配分する時の割る数。
inline constexpr std::int64_t kTimeDivisor = 30;

// {
//   責務: [read_go_value: go の語から、指定した語の直後の 0 以上の整数を読む],
//   処理: [1: 語を探す] [2: 直後の語を 10 進整数として読む] [3: 読めない・負の値は無いものとして扱う],
//   引数: [tokens: go コマンドの語の列] [key: 探す語（例: wtime）],
//   戻り値: [value: 読めた値。語が無い、または読めない時は nullopt],
//   副作用: [なし],
//   エラー: [なし]
// }
inline std::optional<std::int64_t> read_go_value(const std::vector<std::string>& tokens, const std::string& key) {
    for (std::size_t i = 1; i + 1 < tokens.size(); ++i) {
        if (tokens[i] != key) {
            continue;
        }
        std::int64_t value = 0;
        const std::string& text = tokens[i + 1];
        const char* last = text.data() + text.size();
        const auto [ptr, ec] = std::from_chars(text.data(), last, value);
        if (ec != std::errc{} || ptr != last || value < 0) {
            return std::nullopt;
        }
        return value;
    }
    return std::nullopt;
}

// {
//   責務: [compute_time_limit_ms: go の時間指定から、手番側の 1 手の思考時間を決める],
//   処理: [1: movetime があればそれを使う] [2: 無ければ手番側の残り時間（先手 btime・後手 wtime）を 30 で割る]
//   [3: byoyomi があれば加える] [4: どれも無ければ時間制限なし] [5: 結果は最低 1 ミリ秒にする],
//   引数: [tokens: go コマンドの語の列（先頭は go）] [side: 手番側の色],
//   戻り値: [limit_ms: 思考時間（1 以上）。時間の指定が無ければ nullopt],
//   副作用: [なし],
//   エラー: [なし],
//   補足: [winc・binc は配分に使わない]
// }
inline std::optional<std::int64_t> compute_time_limit_ms(const std::vector<std::string>& tokens,
                                                         const shogi::Color side) {
    std::optional<std::int64_t> limit;
    if (const auto movetime = read_go_value(tokens, "movetime")) {
        limit = *movetime;
    } else {
        const auto remaining = read_go_value(tokens, side == shogi::Color::Black ? "btime" : "wtime");
        const auto byoyomi = read_go_value(tokens, "byoyomi");
        if (remaining || byoyomi) {
            limit = (remaining ? *remaining / kTimeDivisor : 0) + (byoyomi ? *byoyomi : 0);
        }
    }
    if (limit && *limit < 1) {
        limit = 1;
    }
    return limit;
}

} // namespace kadoka::usi_engine
