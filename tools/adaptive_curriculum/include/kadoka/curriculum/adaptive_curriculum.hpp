#pragma once

/* {
  "責務": "[Adaptive Dataset Curriculum: 学習データの分布（source）ごとの効き目（改善量）を集計し、次に学ぶ割合を効きの良い分布へ多く、下限を保って配分する純粋な関数を提供する（#263）]",
  "依存": "[標準ライブラリのみ]",
  "補足": "[学習の実行と対局評価への接続は未実装（依存: 学習基盤 / 対局評価）。本モジュールは数値の集計と配分だけを行う]"
} */

#include <cstddef>
#include <span>
#include <vector>

namespace kadoka::curriculum {

/* {
  "責務": "[GainObservation: 1回の学習で、ある分布を使った前後の改善量（検証指標の after - before。大きいほど良い）を表す]",
  "フィールド": {
    "source": "分布の添字（0 以上 source_count 未満）",
    "improvement": "改善量（有限値。負もありうる）"
  }
} */
struct GainObservation {
    std::size_t source = 0;
    double improvement = 0.0;
};

/* {
  "責務": "[SourceGain: 1つの分布の改善量の集計結果を表す]",
  "フィールド": {
    "mean_improvement": "観測の平均改善量。観測が無ければ 0",
    "observations": "集計に使った観測の数"
  }
} */
struct SourceGain {
    double mean_improvement = 0.0;
    std::size_t observations = 0;
};

/* {
  "責務": "[CurriculumPolicy: 配分の下限と、前回配分との慣性（急な偏りを抑える比率）を設定する]",
  "フィールド": {
    "min_share": "各分布の下限の割合（0 以上。分布数を掛けた値が 1 以下であること）。下限はランダム監査の役割も兼ねる。既定値は実測で決める（#263）",
    "inertia": "前回配分の混ぜ率（0 以上 1 以下）。0 なら今回の集計だけで決め、1 なら前回配分をそのまま返す。既定値は実測で決める（#263）"
  }
} */
struct CurriculumPolicy {
    double min_share = 0.05;
    double inertia = 0.5;
};

/* {
  "責務": "[aggregate_gains: 観測の改善量を分布ごとに平均し、観測数と合わせて返す]",
  "処理": [
    "1: source_count を 1 以上と確認し、各観測の添字と改善量を検証する",
    "2: 分布ごとに改善量の合計と観測数を数える",
    "3: 観測がある分布は平均を、無い分布は 0 を返す"
  ],
  "引数": {
    "observations": "観測の列（空でよい）",
    "source_count": "分布の数"
  },
  "戻り値": {"gains": "分布の添字順の集計結果（要素数は source_count）"},
  "副作用": "なし",
  "エラー": "source_count が 0、添字が範囲外、改善量が有限でない場合は std::invalid_argument",
  "補足": "同じ入力なら同じ結果を返す。観測が無い分布は改善量 0 と数えるため、効きが確認できていない分布は改善量の正の分布より多く配分されない"
} */
std::vector<SourceGain> aggregate_gains(std::span<const GainObservation> observations, std::size_t source_count);

/* {
  "責務": "[allocate_shares: 分布ごとの集計結果から、次に学ぶ割合（合計 1）を下限付きで配分する]",
  "処理": [
    "1: 方針と集計結果を検証する（分布数 1 以上、下限×分布数 が 1 以下、慣性が 0 から 1）",
    "2: 各分布の効きとして平均改善量の正の部分を使う（観測が無い分布は 0）",
    "3: 全分布へ下限を配り、残りを効きの比例で配る（効きの合計が 0 なら均等に配る）",
    "4: 前回配分が与えられていれば、前回配分と慣性で混ぜる（下限は保たれる）"
  ],
  "引数": {
    "gains": "aggregate_gains の結果（分布の添字順）",
    "policy": "配分の下限と慣性",
    "previous_shares": "前回の配分（空なら慣性を使わない。与える場合は gains と同じ要素数で、各要素が下限以上の有限値）"
  },
  "戻り値": {"shares": "分布の添字順の割合。各要素は下限以上で、合計は 1"},
  "副作用": "なし",
  "エラー": "分布数が 0、方針が範囲外、集計や前回配分が不正（要素数違い・有限でない・下限未満）の場合は std::invalid_argument",
  "補足": "下限により、一時的に効いた分布へ全量を振ることはない。配分の判断は学習の実行結果に依存せず、同じ入力なら同じ配分を返す"
} */
std::vector<double> allocate_shares(std::span<const SourceGain> gains, const CurriculumPolicy& policy,
                                    std::span<const double> previous_shares = {});

} // namespace kadoka::curriculum
