#pragma once

// {
//   責務: [かたいやつの安全閾値を、リーグ対局の集計から1ステップずつ自動調整する],
//   依存: [kadoka_shogi_bad_move_evaluator（SafetySelectionConfig）]
// }

#include "kadoka/bad_move/bad_move_evaluator.hpp"

#include <cstddef>

namespace kadoka::katai {

// {
//   責務: [KataiTuningPolicy: 閾値の1回の更新幅と、動かせる範囲、判定に使う率の上限を保持する],
//   フィールド: [step: 1回の更新で閾値を動かす幅（(0, 1]）] [min_unsafe_threshold: 閾値の下限（[0, 1]）]
//              [max_unsafe_threshold: 閾値の上限（[0, 1]、下限以上）] [max_loss_rate: 敗率の上限（[0, 1]）]
//              [max_least_bad_rate: least-bad 率の上限（[0, 1]）],
//   補足: [既定値は実測前の仮値。Issue #201 の防御性能の基準で実測してから定める]
// }
struct KataiTuningPolicy {
    double step = 0.02;
    double min_unsafe_threshold = 0.05;
    double max_unsafe_threshold = 0.95;
    double max_loss_rate = 0.5;
    double max_least_bad_rate = 0.2;
};

// {
//   責務: [LeagueTuningSummary: リーグ対局の集計。閾値の更新判定に使う],
//   フィールド: [games: 対局数] [losses: かたいやつの敗局数（games 以下）]
//              [decisions: かたいやつが手を選んだ回数] [least_bad_decisions: 全候補が危険だった判断数（decisions 以下）],
//   補足: [集計は play_katai_game の KataiGameRecord から作る]
// }
struct LeagueTuningSummary {
    std::size_t games = 0;
    std::size_t losses = 0;
    std::size_t decisions = 0;
    std::size_t least_bad_decisions = 0;
};

// {
//   責務: [update_katai_thresholds: 集計から安全閾値を1ステップだけ動かし、新しい設定を返す],
//   処理: [1: policy と summary の値を検査する] [2: 対局数または判断数が 0 なら設定を変えない]
//         [3: 敗率が上限を超えたら閾値を下げる（安全側を優先する）]
//         [4: 敗率が上限以下で least-bad 率が上限を超えたら閾値を上げる（安全手を増やす）]
//         [5: 結果を [min, max] に収める。信頼度の下限は変えない],
//   引数: [current: 現在の安全手選択の設定] [summary: リーグ対局の集計] [policy: 更新の方針],
//   戻り値: [config: 更新後の安全手選択の設定],
//   副作用: [なし],
//   エラー: [値が範囲外・非有限・件数の矛盾・閾値の範囲が逆転している場合 std::invalid_argument を送出する]
// }
[[nodiscard]] bad_move::SafetySelectionConfig update_katai_thresholds(const bad_move::SafetySelectionConfig& current,
                                                                      const LeagueTuningSummary& summary,
                                                                      const KataiTuningPolicy& policy);

} // namespace kadoka::katai
