#pragma once

/* {
  "責務": "内部表現に特定の性質（例えば駒の位置・玉の安全度）が線形に読み取れるかを診断する純粋部分を提供する。最小二乗の線形プローブで重みを求め、正答率と決定係数を返す。NN の内部表現の取得・学習・Core への接続は未実装（依存: 学習基盤 / Core。#289）",
  "依存": [
    "kadoka_shogi_minimax_regret（連立一次方程式の解法 solve_linear_system）"
  ]
} */

#include <cstddef>
#include <span>
#include <vector>

namespace kadoka::representation_probe {

/* {
  "責務": {
    "ProbeSample": "1件の診断データ（内部表現の特徴の列と、調べたい性質の正解ラベル）を保持する"
  },
  "フィールド": {
    "features": "内部表現の特徴の列（有限値）",
    "label": "正解ラベル（有限値。正答率は四捨五入した値の一致で測る）"
  }
} */
struct ProbeSample {
    std::vector<double> features;
    double label = 0.0;
};

/* {
  "責務": {
    "ProbeResult": "線形プローブの診断結果（重み・件ごとの予測・決定係数・正答率）を保持する"
  },
  "フィールド": {
    "weights": "切片と特徴の重み（先頭が切片）",
    "predictions": "学習データの各件の予測値（入力と同じ順）",
    "r_squared": "決定係数（1 が完全な一致、0 以下は平均以下の予測）",
    "accuracy": "正答率（0 以上 1 以下。予測と正解をそれぞれ四捨五入した値が一致した件数の割合）"
  }
} */
struct ProbeResult {
    std::vector<double> weights;
    std::vector<double> predictions;
    double r_squared = 0.0;
    double accuracy = 0.0;
};

/* {
  "責務": {
    "evaluate_linear_probe": "特徴と正解ラベルから最小二乗で重みを求め、学習データ上の決定係数と正答率を返す"
  },
  "処理": [
    "件数が1以上で、特徴の数が揃い、値が有限かを検証する",
    "切片の列を先頭に置いた正規方程式 X^T X w = X^T y を組む",
    "共通の連立一次方程式の解法で重みを求める",
    "各件の予測値を求め、決定係数と正答率を計算する"
  ],
  "引数": {
    "samples": "診断データの列"
  },
  "戻り値": {
    "result": "重み・予測値・決定係数・正答率"
  },
  "副作用": [],
  "エラー": [
    "件数0・特徴の数の不一致・非有限値は invalid_argument、解けない（特異。特徴が共線または件数が不足）場合は runtime_error"
  ],
  "補足": [
    "罰則（リッジ）は設けず、純粋な最小二乗とする。特異になる場合は診断の対象外として拒否する",
    "評価は学習データ上の値（学習と評価を分けた汎化の診断は後続。#289）",
    "決定係数の正解が全件同じ（分散0）の場合は、予測が正解と一致すれば 1、そうでなければ 0 とする"
  ]
} */
[[nodiscard]] ProbeResult evaluate_linear_probe(std::span<const ProbeSample> samples);

/* {
  "責務": {
    "verify_probe_result": "診断結果が入力の件数と一致し、すべての値が有限で範囲内かを検査する"
  },
  "処理": [
    "予測値の件数が入力の件数と一致するかを検証する",
    "重み・予測値・決定係数が有限かを検証する",
    "正答率が0以上1以下かを検証する"
  ],
  "引数": {
    "result": "検査する診断結果",
    "sample_count": "入力の件数"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "件数の不一致・非有限値・正答率の範囲外は invalid_argument"
  ]
} */
void verify_probe_result(const ProbeResult& result, std::size_t sample_count);

} // namespace kadoka::representation_probe
