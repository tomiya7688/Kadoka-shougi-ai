#pragma once

/* {
  "責務": "Gaka の multi-ply ArtTrajectorySearch（自分と相手の着手を交互に読み、末端の絵の値で手を選ぶ）を提供する",
  "依存": "kadoka_shogi_core（Position・合法手生成）"
} */

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>

namespace kadoka::gaka {

/* {
  "責務": "TrajectorySearchConfig: 軌跡探索の設定（読む手数と節点上限）を保持する",
  "フィールド": ["depth: 読む手数（自分の手を含む。1 なら 1 手読み。1 以上）", "node_limit: 評価する節点の上限（概ねの上限。予算を使い切ったら末端の値で止める。1 以上）"],
  "副作用": "なし",
  "エラー": "search_art_trajectory で検査する"
} */
struct TrajectorySearchConfig {
    int depth{2};
    std::size_t node_limit{5000};
};

/* {
  "責務": "TrajectorySearchResult: 軌跡探索の結果（選んだ手・読んだ値・節点数・停止理由）を保持する",
  "フィールド": ["best: 選んだ手（合法手が無ければ nullopt）", "value: 選んだ手を指した後の読み値（相手は値を下げる側として読む）", "nodes: 評価した節点数", "stop_reason: depth_complete（読み切り）または node_limit（予算で打ち切り）または no_legal_moves"],
  "副作用": "なし",
  "エラー": "なし"
} */
struct TrajectorySearchResult {
    std::optional<shogi::Move> best{};
    double value{0.0};
    std::size_t nodes{0};
    std::string stop_reason{};
};

/* {
  "責務": "search_art_trajectory: 自分は値を最大化し、相手は値を最小化する（相手は絵を壊す側として読む）決定的な多手読みで手を選ぶ",
  "処理": ["1: 設定を検査する", "2: 根の合法手ごとに相手の応手を depth-1 手まで交互に読む", "3: 末端では value で値を求める", "4: 予算を超えたら末端の値で止める", "5: 最大の根の手を選ぶ（同点は先の手）"],
  "引数": ["root: 根の局面", "value: 局面の値を返す関数（大きいほど良い）", "config: 軌跡探索の設定"],
  "戻り値": "TrajectorySearchResult",
  "副作用": "なし",
  "エラー": "設定が不正なら std::invalid_argument"
} */
[[nodiscard]] TrajectorySearchResult search_art_trajectory(const shogi::Position& root,
                                                           const std::function<double(const shogi::Position&)>& value,
                                                           const TrajectorySearchConfig& config);

} // namespace kadoka::gaka
