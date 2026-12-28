#pragma once

#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/mining/mistake_collector.hpp"
#include "kadoka/training/bad_move_label.hpp"

#include <span>
#include <vector>

namespace kadoka::mining {

// {
//   責務: [JudgedMoveSample: 同じ着手に対する悪手評価の予測と後続の観測を組にする],
//   フィールド: [provenance: 元サンプルの出所] [predicted: 着手前の悪手評価] [observed: 着手後の後続評価の観測]
// }
struct JudgedMoveSample {
    SampleProvenance provenance;
    bad_move::BadMoveScore predicted;
    shogi::training::BadMoveCandidateInput observed;
};

// {
//   責務: [VerdictThresholds: 予測と観測を安全・危険の判定へ変える閾値を表す],
//   フィールド: [unsafe_badness: badness がこれ以上なら危険と予測した扱い（安全手選択の閾値と同じ既定値）]
//              [observed: 後続の観測を危険とする悪手ラベルの閾値]
// }
struct VerdictThresholds {
    double unsafe_badness = bad_move::SafetySelectionConfig{}.unsafe_threshold;
    shogi::training::BadMoveThresholds observed{};
};

// {
//   責務: [make_judgement_cases: 予測と観測の組から、収集器の判定入力を作る],
//   処理: [1: 閾値と badness の値域を検査する] [2: badness が閾値未満なら安全と予測した扱いにする]
//        [3: 悪手ラベルが付く観測を危険とし、観測の信頼度を引き継ぐ] [4: 入力順を保つ],
//   引数: [samples: 予測と観測の組の一覧] [thresholds: 判定の閾値],
//   戻り値: [cases: collect_mistakes に渡す判定入力],
//   エラー: [閾値・badness・観測値が非有限または範囲外なら invalid_argument（出所の検査は collect_mistakes が行う）]
// }
std::vector<JudgementCase> make_judgement_cases(std::span<const JudgedMoveSample> samples,
                                                const VerdictThresholds& thresholds);

} // namespace kadoka::mining
