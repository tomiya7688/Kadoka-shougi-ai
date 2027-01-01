#pragma once

// {
//   責務: [怖い応手（perceived fear が閾値以上）の分岐だけ探索を延長する Fear Horizon v0 を提供する],
//   依存: [標準ライブラリのみ]
// }

#include <span>
#include <vector>

namespace kadoka::specialty {

// v0 の初期値。設計確認が必要（怖い応手の探索延長の手数。#376）
inline constexpr int kFearHorizonExtensionPlies = 2;

// {
//   責務: [fear_horizon_extensions: 応手ごとの恐れから、怖い応手だけに探索延長の手数を割り当てる],
//   処理: [1: perceived_fears が空なら検査せずに空の列を返す] [2: fear_threshold と各 perceived_fear が有限かを否定形で確かめる] [3: extension_plies が負なら拒否する] [4: 各応手について perceived_fear が閾値以上なら extension_plies、未満なら 0 を入れる] [5: 入力と同じ長さ・同じ順の列を返す],
//   引数: [perceived_fears: 相手の応手ごとの perceived fear の列] [fear_threshold: 怖い応手とみなす閾値（perceived fear がこの値以上なら延長する）] [extension_plies: 怖い応手に与える延長の手数（0 以上）],
//   戻り値: [extensions: 応手ごとの延長手数の列（perceived_fears と同じ長さ・同じ順）。perceived_fears が空なら空],
//   副作用: [なし],
//   エラー: [fear_threshold または perceived_fears の要素が非有限なら invalid_argument] [extension_plies が負なら invalid_argument]
// }
[[nodiscard]] std::vector<int> fear_horizon_extensions(std::span<const double> perceived_fears, double fear_threshold,
                                                       int extension_plies);

} // namespace kadoka::specialty
