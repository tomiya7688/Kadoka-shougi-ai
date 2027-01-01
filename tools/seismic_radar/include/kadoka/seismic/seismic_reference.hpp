#pragma once

/* {
  "責務": "[震度レーダー（#390）の Pure / Reference 部品と、断層の検出を判定する純粋関数: 統合版の式を単独で書き直した参照式（pure_*_v1）と、予測した断層と実際の崩壊の一致率（benchmark）を提供する。Core と統合版の関数には依存しない]",
  "依存": "[標準ライブラリのみ]"
} */

#include <cstddef>
#include <cstdint>
#include <span>

namespace kadoka::seismic {

/* {
  "責務": "[FaultDetectionScore: 予測した断層の升と、実際に崩れた升の一致の集計（benchmark の fault precision・recall・false fault rate）]",
  "フィールド": "[predicted_count: 予測した升の数] [actual_count: 実際に崩れた升の数] [true_positive: 両方に含まれる升の数] [missed_count: 実際に崩れたが予測しなかった升の数] [precision: 予測のうち正しかった割合（予測が無ければ0）] [recall: 崩れた升のうち予測できた割合（崩れが無ければ0）] [false_rate: 予測のうち外れた割合（予測が無ければ0）]",
  "補足": "[false_rate は 1 - precision に等しい。予測が無い場合は precision と false_rate を 0 とする]"
} */
struct FaultDetectionScore {
    // 予測した升の数
    std::size_t predicted_count = 0;
    // 実際に崩れた升の数
    std::size_t actual_count = 0;
    // 両方に含まれる升の数
    std::size_t true_positive = 0;
    // 実際に崩れたが予測しなかった升の数
    std::size_t missed_count = 0;
    // 予測のうち正しかった割合
    double precision = 0.0;
    // 崩れた升のうち予測できた割合
    double recall = 0.0;
    // 予測のうち外れた割合
    double false_rate = 0.0;
};

/* {
  "責務": "[pure_structural_sensitivity_v1: 1つの節点への probe の局所の損傷を単独の式で求める（統合版の局所の損傷の参照式）]",
  "処理": "[1: magnitude と stability が範囲内か、有限かを確かめる] [2: magnitude * (1 - stability) を返す]",
  "引数": "[magnitude: 摂動の大きさ（[0,1]）] [stability: 安定度（[0,1]）]",
  "戻り値": "[damage: 局所の損傷（[0,1]）]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限の値は invalid_argument]",
  "補足": "[統合版の analyze_seismic と同じ式。試験で一致を確かめる]"
} */
[[nodiscard]] double pure_structural_sensitivity_v1(double magnitude, double stability);

/* {
  "責務": "[pure_seismic_probe_v1: 感度つきの probe（KeySquareOccupation・MobilityReduction など）の局所の損傷を単独の式で求める]",
  "処理": "[1: sensitivity・magnitude・stability が [0,1] の有限値かを確かめる] [2: sensitivity * magnitude * (1 - stability) を返す]",
  "引数": "[sensitivity: probe の感度（[0,1]。玉の周辺の占有数や合法手の減少量を8で割った値）] [magnitude: 摂動の大きさ（[0,1]）] [stability: 節点の安定度（[0,1]）]",
  "戻り値": "[damage: 局所の損傷（[0,1]）]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限の値は invalid_argument]",
  "補足": "[感度を1にすると pure_structural_sensitivity_v1 と同じ式になる。#390 の probe の定義を損傷の式へ写す参照式]"
} */
[[nodiscard]] double pure_seismic_probe_v1(double sensitivity, double magnitude, double stability);

/* {
  "責務": "[pure_attack_seismic_v1: 揺さぶった節点の強さの最大を単独の式で求める（統合版の AttackSeismicGain の参照式）]",
  "処理": "[1: 強さの列の各値が非負の有限値か確かめる] [2: 列の最大を返す。空の列は 0 を返す]",
  "引数": "[strengths: 揺さぶった各節点の強さ（震度と断層線スコアの大きい方）]",
  "戻り値": "[gain: 攻めの利得]",
  "副作用": "[なし]",
  "エラー": "[負または非有限の値は invalid_argument]",
  "補足": "[震源は利得が最大の節点に決まるため、この式は利得の値だけを返す]"
} */
[[nodiscard]] double pure_attack_seismic_v1(std::span<const double> strengths);

/* {
  "責務": "[pure_reinforcement_seismic_v1: 1つの補強する節点の利得を単独の式で求める（統合版の ReinforcementGain の1項の参照式）]",
  "処理": "[1: 各値の範囲と有限性を確かめる] [2: min(amount, 1 - stability) * intensity を返す]",
  "引数": "[amount: 補強の大きさ（[0,1]）] [stability: 節点の安定度（[0,1]）] [intensity: 節点の SeismicIntensity（0以上）]",
  "戻り値": "[gain: 節点の補強による利得]",
  "副作用": "[なし]",
  "エラー": "[範囲外または非有限の値は invalid_argument]",
  "補足": "[候補の守りの利得は、補強する節点ごとの値の合計になる]"
} */
[[nodiscard]] double pure_reinforcement_seismic_v1(double amount, double stability, double intensity);

/* {
  "責務": "[pure_fault_line_v1: 断層線の経路上の SeismicIntensity の平均を単独の式で求める（統合版の FaultLine のスコアの参照式）]",
  "処理": "[1: 経路が2節点以上か確かめる] [2: 各値が非負の有限値か確かめる] [3: 平均を返す]",
  "引数": "[intensities: 経路の節点の SeismicIntensity（支えから依存先の順）]",
  "戻り値": "[score: 断層線のスコア]",
  "副作用": "[なし]",
  "エラー": "[経路が2節点未満、または負・非有限の値は invalid_argument]",
  "補足": "[統合版の断層線は2節点以上の経路だけを作るため、同じ制約を課す]"
} */
[[nodiscard]] double pure_fault_line_v1(std::span<const double> intensities);

/* {
  "責務": "[evaluate_fault_detection: 予測した断層の升と実際に崩れた升を比べ、一致率と外れた割合を求める（benchmark の fault precision・recall・false fault rate）]",
  "処理": "[1: 両方の升が 0 以上 80 以下で、同じ列の中に重複が無いかを確かめる] [2: 両方に含まれる升の数を数える] [3: precision・recall・false_rate を求める（対象が空の割合は 0）] [4: 実際に崩れたが予測しなかった数を求める]",
  "引数": "[predicted: 予測した升の列] [actual: 実際に崩れた升の列]",
  "戻り値": "[score: 集計結果]",
  "副作用": "[なし]",
  "エラー": "[升が範囲外、または同じ列に重複がある場合は invalid_argument]",
  "補足": "[升は 9x9 盤の添字（0以上80以下）。断層の検出の良し悪しを、統合版の探索とは独立に数える]"
} */
[[nodiscard]] FaultDetectionScore evaluate_fault_detection(std::span<const int> predicted, std::span<const int> actual);

} // namespace kadoka::seismic
