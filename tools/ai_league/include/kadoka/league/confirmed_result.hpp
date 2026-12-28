#pragma once

#include "kadoka/league/rating_store.hpp"
#include "kadoka/runtime/game_outcome.hpp"

#include <optional>

namespace kadoka::league {

// {
//   責務: [confirmed_result: ランタイムの対局結果からratingに反映できる確定結果だけを取り出す]
//   引数: [result: ランタイムが返した対局結果]
//   戻り値: [先手勝ち・引分け・後手勝ち。指し直し（ReplayRequired）と未決着（Unresolved）はnullopt]
// }
[[nodiscard]] constexpr std::optional<GameResult> confirmed_result(shogi::runtime::GameResult result) noexcept {
    switch (result) {
    case shogi::runtime::GameResult::BlackWin:
        return GameResult::black_win;
    case shogi::runtime::GameResult::WhiteWin:
        return GameResult::white_win;
    case shogi::runtime::GameResult::Draw:
        return GameResult::draw;
    case shogi::runtime::GameResult::ReplayRequired:
    case shogi::runtime::GameResult::Unresolved:
        return std::nullopt;
    }
    return std::nullopt;
}

} // namespace kadoka::league
