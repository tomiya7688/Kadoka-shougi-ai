#pragma once

// {
//   責務: [合法手ごとの特徴量から、負けにくさ・勝ち切り・相手への判断要求の順に優先順位を壊さず候補を絞る辞書順の目的関数を提供する],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <optional>
#include <span>

namespace kadoka::lexicographic {

// {
//   責務: [CandidateFeatures: 1つの合法手に対する3段階の特徴量（すべて [0, 1] の有限値）],
//   処理: [1: loss_risk は高いほど危険（負けにくさの段で最小を選ぶ）] [2: win_conversion と opponent_pressure は高いほど良い],
//   フィールド: [loss_risk: 負けに直結する危険の度合い（0 は危険なし、1 は破滅的）]
//              [win_conversion: 勝ちへ進める度合い（高いほど良い）]
//              [opponent_pressure: 相手に難しい判断を要求する度合い（高いほど良い）]
//              [secondary: 最後の同点処理に使う副次的な有用度（高いほど良い。有限値であればよい）],
//   補足: [特徴量の算出は呼び出し側が担当する。この型は値を受け取るだけで、局面は扱わない]
// }
struct CandidateFeatures {
    double loss_risk = 0.0;
    double win_conversion = 0.0;
    double opponent_pressure = 0.0;
    double secondary = 0.0;
};

// {
//   責務: [ObjectiveConfig: 危険の閾値と、各段で「同程度」とみなす許容差を保持する],
//   処理: [1: catastrophic_threshold 以上の loss_risk を危険とみなす] [2: 各 epsilon 以内の差は同程度として次の段へ送る],
//   フィールド: [catastrophic_threshold: 危険とみなす loss_risk の下限（[0, 1] の有限値。仮の値 #379）]
//              [loss_epsilon: 最も負けにくい手からこの差以内の loss_risk を同程度とする（[0, 1] の有限値。仮の値 #379）]
//              [win_epsilon: 勝ち切りで最良からこの差以内を同程度とする（[0, 1] の有限値。仮の値 #379）]
//              [pressure_epsilon: 相手への判断要求で最良からこの差以内を同程度とする（[0, 1] の有限値。仮の値 #379）],
//   補足: [既定値は実測前の仮の値。実測後に決めるため、既定値に依存する結論は出さない（#379）]
// }
struct ObjectiveConfig {
    double catastrophic_threshold = 0.5; // 仮の値 #379
    double loss_epsilon = 0.05;          // 仮の値 #379
    double win_epsilon = 0.05;           // 仮の値 #379
    double pressure_epsilon = 0.05;      // 仮の値 #379
};

// {
//   責務: [ObjectiveChoice: 辞書順の目的関数が選んだ候補と、全候補危険による least-bad への接続の有無],
//   フィールド: [index: 入力の特徴量の列で選ばれた位置（0 始まり）]
//              [least_bad_fallback: 全候補が危険で least-bad（負けにくさ最小）を選んだ場合に true]
// }
struct ObjectiveChoice {
    std::size_t index = 0;
    bool least_bad_fallback = false;
};

// {
//   責務: [LexicographicObjective: 合法手ごとの特徴量の列から、優先順位つきの辞書順で1手を選ぶ決定的な目的関数],
//   処理: [1: 各特徴量の値域を検査する] [2: 危険でない候補のうち loss_risk が最小から loss_epsilon 以内の候補を残す]
//         [3: 残りから win_conversion が最良から win_epsilon 以内の候補を残す]
//         [4: 残りから opponent_pressure が最良から pressure_epsilon 以内の候補を残す]
//         [5: 残りの候補で secondary が最大のものを選び、同点は入力順で先の候補を選ぶ]
//         [6: 危険でない候補が無ければ loss_risk 最小（同点は入力順で先）を least-bad として選ぶ],
//   補足: [重み付き和を使わないため、勝ちの利得が負けにくさの差を覆すことはない。同じ入力なら同じ結果を返す]
// }
class LexicographicObjective {
  public:
    // {
    //   責務: [LexicographicObjective: 閾値と許容差を指定して目的関数を作る],
    //   処理: [1: 閾値と許容差が [0, 1] の有限値か確かめる],
    //   引数: [config: 危険の閾値と各段の許容差],
    //   戻り値: [objective: 作った目的関数],
    //   副作用: [なし],
    //   エラー: [std::invalid_argument: 値が非有限または [0, 1] の範囲外の場合]
    // }
    explicit LexicographicObjective(ObjectiveConfig config = {});

    // {
    //   責務: [choose: 合法手ごとの特徴量から辞書順で1手を選ぶ],
    //   処理: [1: 特徴量の値域を検査する] [2: 優先順位の段ごとに候補を絞る] [3: 最後に入力順で同点を決める],
    //   引数: [candidates: 合法手と1対1に対応する特徴量の列（順序が同点処理の基準になる）],
    //   戻り値: [choice: 選ばれた位置と least-bad 接続の有無。候補が空なら nullopt],
    //   副作用: [なし],
    //   エラー: [std::invalid_argument: 特徴量が非有限または範囲外の場合]
    // }
    [[nodiscard]] std::optional<ObjectiveChoice> choose(std::span<const CandidateFeatures> candidates) const;

  private:
    ObjectiveConfig config_{};
};

} // namespace kadoka::lexicographic
