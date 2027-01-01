#pragma once

#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace kadoka::shogi {

// 1 局の結果を AI の立場から見たもの。
/*
{
  "責務": { "GameResult": "1 局の結果（AI の立場）を表す" },
  "補足": [
    "Win と Loss は AI の勝ち・負け",
    "RepetitionDraw は千日手による引き分け、OtherDraw はそれ以外の引き分け（#356 の Sente/Gote 別集計）"
  ]
}
*/
enum class GameResult : std::uint8_t {
    Win,
    Loss,
    RepetitionDraw,
    OtherDraw,
};

// 1 局の記録。side は AI が指した手番。
/*
{
  "責務": { "GameRecord": "先後別集計に使う 1 局の記録を保持する" },
  "フィールド": {
    "side": "AI が指した手番（Black が先手、White が後手）",
    "result": "AI の立場から見た結果"
  }
}
*/
struct GameRecord {
    Color side{Color::Black};
    GameResult result{GameResult::OtherDraw};
};

// 手番ごとの集計結果。率の分母が 0 のときは 0 とする。
/*
{
  "責務": { "SideMetrics": "1 つの手番の勝率・千日手率・敗率を保持する" },
  "フィールド": {
    "games": "局数",
    "wins": "勝ち数",
    "losses": "負け数",
    "repetition_draws": "千日手の引き分け数",
    "other_draws": "その他の引き分け数",
    "win_rate": "勝率（wins / games）",
    "loss_rate": "敗率（losses / games）",
    "repetition_draw_rate": "千日手率（repetition_draws / games）"
  },
  "補足": ["games = wins + losses + repetition_draws + other_draws が常に成り立つ"]
}
*/
struct SideMetrics {
    std::size_t games{0};
    std::size_t wins{0};
    std::size_t losses{0};
    std::size_t repetition_draws{0};
    std::size_t other_draws{0};
    double win_rate{0.0};
    double loss_rate{0.0};
    double repetition_draw_rate{0.0};
};

// 先手と後手の集計を分けて持つ。勝率と千日手率は別々に評価する（#356 の Primary KPI）。
/*
{
  "責務": { "SplitMetrics": "先手と後手の集計を分けて保持する" },
  "フィールド": {
    "sente": "AI が先手だった局の集計（SenteWinRate を含む）",
    "gote": "AI が後手だった局の集計（GoteSennichiteRate を含む）"
  }
}
*/
struct SplitMetrics {
    SideMetrics sente{};
    SideMetrics gote{};
};

// 指定した手番の局だけを集計する。
/*
{
  "責務": { "summarize_side": "指定した手番の局の勝率・千日手率・敗率を集計する" },
  "処理": [
    "side が一致する記録だけを数える",
    "各率を該当数 / 局数で求め、局数が 0 のときは 0 とする"
  ],
  "引数": {
    "records": "局の記録の列",
    "side": "集計する手番"
  },
  "戻り値": { "metrics": "その手番の集計結果" }
}
*/
[[nodiscard]] SideMetrics summarize_side(std::span<const GameRecord> records, Color side);

// 先手と後手を分けて集計する。
/*
{
  "責務": { "split_metrics": "記録を先手と後手に分けて集計する" },
  "処理": ["summarize_side を Black と White にそれぞれ適用する"],
  "引数": { "records": "局の記録の列" },
  "戻り値": { "metrics": "先後別の集計結果" }
}
*/
[[nodiscard]] SplitMetrics split_metrics(std::span<const GameRecord> records);

} // namespace kadoka::shogi
