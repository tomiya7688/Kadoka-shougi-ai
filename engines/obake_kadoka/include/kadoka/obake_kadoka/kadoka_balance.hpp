#pragma once

#include "kadoka/obake_kadoka/kadoka_config.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::obake_kadoka {

/* {
  "責務": { "BalanceOutcome": "1 局の結果を、かどかの側から見た分類で表す（League の釣り合い指標の入力）" },
  "値": {
    "KadokaWin": "かどかの勝ち",
    "KadokaLoss": "かどかの負け",
    "Draw": "引き分け（千日手などの同率）",
    "Replay": "再対局（ReplayRequired。千日手や 500 手の持将棋の自動裁定。勝敗に数えない）",
    "PlyLimit": "最大手数で未決着",
    "KadokaStop": "かどかが試行上限で停止（合法手を出せなかった）",
    "OpponentStop": "相手が試行上限で停止（相手の負けとは扱わず、別に数える）"
  },
  "補足": ["勝敗を 1 つの enum にまとめず、理由（停止、再対局）は別の値として保つ（GAME_OUTCOME の方針）"]
} */
enum class BalanceOutcome : std::uint8_t {
    KadokaWin,
    KadokaLoss,
    Draw,
    Replay,
    PlyLimit,
    KadokaStop,
    OpponentStop,
};

/* {
  "責務": { "BalanceGame": "1 局分の入力（seed、先後、結果）を保持する" },
  "フィールド": {
    "seed": "かどかの seed（局ごとに変える値の基点。同じ seed の局を数えるために使う）",
    "kadoka_black": "かどかが先手（黒）なら true",
    "outcome": "局の結果"
  },
  "補足": ["対局の実行は別の場所（tests/obake_kadoka_vs_maru.cpp など）の担当。ここは集計だけを行う"]
} */
struct BalanceGame {
    std::uint64_t seed{0};
    bool kadoka_black{true};
    BalanceOutcome outcome{BalanceOutcome::Draw};
};

/* {
  "責務": { "BalanceReport": "釣り合いの指標（件数、決着の勝率、Wilson 95% 下限、先後別の勝率、識別値）をまとめる" },
  "フィールド": {
    "games": "入力の局数",
    "kadoka_wins": "かどかの勝ち数",
    "kadoka_losses": "かどかの負け数",
    "draws": "引き分け数",
    "replays": "再対局の数（勝敗に数えない）",
    "ply_limits": "最大手数で未決着の数",
    "kadoka_stops": "かどかの試行上限停止数",
    "opponent_stops": "相手の試行上限停止数",
    "decided": "決着局（勝ち + 負け）の数",
    "win_rate_decided": "決着局の勝率（決着が 0 件なら 0）",
    "wilson_lower_decided": "決着局の勝率の 95% Wilson 下限",
    "wilson_upper_decided": "決着局の勝率の 95% Wilson 上限",
    "black_decided": "かどかが先手の決着局数",
    "black_win_rate": "かどかが先手の決着局の勝率（先後の偏りの確認。0 件なら 0）",
    "white_win_rate": "かどかが後手の決着局の勝率（0 件なら 0）",
    "distinct_seeds": "入力に現れた相異なる seed の数",
    "config_hash": "かどかの設定の識別値（kadoka_config_hash）"
  }
} */
struct BalanceReport {
    std::size_t games{0};
    std::size_t kadoka_wins{0};
    std::size_t kadoka_losses{0};
    std::size_t draws{0};
    std::size_t replays{0};
    std::size_t ply_limits{0};
    std::size_t kadoka_stops{0};
    std::size_t opponent_stops{0};
    std::size_t decided{0};
    double win_rate_decided{0.0};
    double wilson_lower_decided{0.0};
    double wilson_upper_decided{0.0};
    std::size_t black_decided{0};
    double black_win_rate{0.0};
    double white_win_rate{0.0};
    std::size_t distinct_seeds{0};
    std::string config_hash{};
};

/* {
  "責務": { "wilson_bounds": "成功数と試行数から、勝率の 95% Wilson 区間の下限と上限を返す" },
  "処理": [
    "trials が 0 なら下限と上限を 0 とする",
    "z = 1.96 として Wilson の式で下限と上限を計算し、0 から 1 の範囲に収める"
  ],
  "引数": { "wins": "成功数", "trials": "試行数（wins 以上であること）" },
  "戻り値": { "lower": "95% 下限", "upper": "95% 上限" },
  "補足": ["決着局の勝率の判定（0.5 を超えるか）に使う"]
} */
struct WilsonBounds {
    double lower{0.0};
    double upper{0.0};
};

[[nodiscard]] WilsonBounds wilson_bounds(std::size_t wins, std::size_t trials);

/* {
  "責務": { "compute_balance_report": "局ごとの結果から釣り合いの指標をまとめ、設定の識別値を付ける" },
  "処理": [
    "結果ごとに件数を数え、決着（勝ち + 負け）の勝率と Wilson 区間を求める",
    "先後別に、かどかが先手の決着局と後手の決着局の勝率を求める",
    "相異なる seed の数を数える",
    "kadoka_config_hash で設定の識別値を付ける"
  ],
  "引数": {
    "games": "局ごとの入力",
    "config": "かどかの設定（識別値の作成に使う）"
  },
  "戻り値": { "report": "指標の集計" },
  "エラー": { "std::invalid_argument": "games が空のとき" },
  "補足": ["入力の局は、先後を交互にし、seed を変えて集める前提。偏りの確認は black_win_rate と white_win_rate で行う"]
} */
[[nodiscard]] BalanceReport compute_balance_report(const std::vector<BalanceGame>& games, const KadokaConfig& config);

} // namespace kadoka::shogi::obake_kadoka
