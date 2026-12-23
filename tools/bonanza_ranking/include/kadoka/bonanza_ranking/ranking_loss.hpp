#pragma once

/* {
  "責務": "桐川南（#439）の探索連動型学習で使う、教師手と代替手の順位損失と線形評価の勾配を純粋関数で提供する",
  "依存": "標準ライブラリのみ（Core・探索・棋譜には依存しない）"
} */

#include <span>
#include <vector>

namespace kadoka::bonanza_ranking {

/* {
  "責務": "既定の温度（tau）。評価値の単位は未確定のため、単位を1とする。校正は学習の実測で行う（#439）",
  "単位": "評価値と同じ単位"
} */
inline constexpr double kDefaultTau = 1.0;

/* {
  "責務": "既定のL2係数（lambda）。既存の学習レシピの weight_decay 既定値 1e-4 に合わせる（tools/training_recipe/src/training_template_registry.cpp。#439）",
  "単位": "無次元"
} */
inline constexpr double kDefaultL2 = 1e-4;

/* {
  "責務": "実数のsoftplus（log(1+exp(x))）を、大きい値・小さい値のどちらでも溢れないように計算する",
  "処理": ["1: xが有限かを確かめる", "2: x>0なら x+log1p(exp(-x))、それ以外は log1p(exp(x)) を返す"],
  "引数": {"x": "実数（有限）"},
  "戻り値": "softplus(x)（常に正）",
  "副作用": "なし",
  "エラー": "xが有限でなければ std::invalid_argument"
} */
[[nodiscard]] double softplus(double x);

/* {
  "責務": "実数のシグモイド 1/(1+exp(-x)) を、符号に応じて溢れない式で計算する",
  "処理": ["1: xが有限かを確かめる", "2: xの符号で式を分けて返す"],
  "引数": {"x": "実数（有限）"},
  "戻り値": "sigmoid(x)（0以上1以下）",
  "副作用": "なし",
  "エラー": "xが有限でなければ std::invalid_argument"
} */
[[nodiscard]] double sigmoid(double x);

/* {
  "責務": "教師手の根側評価と代替手の根側評価から、教師手が代替手より高く評価されるための順位損失 softplus((V(a)-V(a*))/tau) を求める",
  "処理": ["1: tauが有限かつ正かを確かめる", "2: 差を tau で割る", "3: softplus を返す"],
  "引数": {
    "teacher_value": "教師手 a* の根側評価 V(a*)（有限）",
    "alternative_value": "代替手 a の根側評価 V(a)（有限）",
    "tau": "温度（有限かつ正）"
  },
  "戻り値": "順位損失（0以上）。教師手が高いほど小さい",
  "副作用": "なし",
  "エラー": "評価値が非有限、またはtauが非有限・0以下なら std::invalid_argument"
} */
[[nodiscard]] double pairwise_ranking_loss(double teacher_value, double alternative_value, double tau);

/* {
  "責務": "順位損失を代替手の評価 V(a) で微分した値 sigmoid((V(a)-V(a*))/tau)/tau を求める。教師手の評価に対しては符号を反転して使う",
  "処理": ["1: 入力を検証する", "2: 差を tau で割り、シグモイドを掛けて tau で割る"],
  "引数": {
    "teacher_value": "教師手 a* の根側評価 V(a*)（有限）",
    "alternative_value": "代替手 a の根側評価 V(a)（有限）",
    "tau": "温度（有限かつ正）"
  },
  "戻り値": "代替手側の勾配係数（0以上）。教師手側の勾配係数はこの値の負数",
  "副作用": "なし",
  "エラー": "評価値が非有限、またはtauが非有限・0以下なら std::invalid_argument"
} */
[[nodiscard]] double pairwise_slope(double teacher_value, double alternative_value, double tau);

/* {
  "責務": "線形評価 E(w, phi) = w・phi を計算する",
  "処理": ["1: 重みと特徴の長さが同じかを確かめる", "2: 要素ごとの積を和として返す"],
  "引数": {
    "weights": "重みw（有限）",
    "features": "特徴phi（有限。重みと同じ長さ）"
  },
  "戻り値": "線形評価の値",
  "副作用": "なし",
  "エラー": "長さが違う、または値が非有限なら std::invalid_argument"
} */
[[nodiscard]] double linear_evaluate(std::span<const double> weights, std::span<const double> features);

/* {
  "責務": "教師手と代替手の葉特徴差に対する、線形評価の順位目的関数 L(w) = softplus((w・(phi_a - phi_t))/tau) + (l2/2)|w|^2 を求める",
  "処理": ["1: 入力を検証する", "2: V(a)とV(a*)を線形評価で求める", "3: 順位損失と L2 項を足す"],
  "引数": {
    "weights": "重みw（有限）",
    "teacher_features": "教師手 a* の葉の特徴 phi_t（有限。重みと同じ長さ）",
    "alternative_features": "代替手 a の葉の特徴 phi_a（有限。重みと同じ長さ）",
    "tau": "温度（有限かつ正）",
    "l2": "L2係数（有限かつ0以上）"
  },
  "戻り値": "目的関数の値（0以上）",
  "副作用": "なし",
  "エラー": "入力が不正なら std::invalid_argument"
} */
[[nodiscard]] double pairwise_objective(std::span<const double> weights, std::span<const double> teacher_features,
                                        std::span<const double> alternative_features, double tau, double l2);

/* {
  "責務": "pairwise_objective の重みに対する勾配 sigmoid(z)/tau * (phi_a - phi_t) + l2 * w を求める。PV固定区間の末端特徴差による近似勾配として使う",
  "処理": ["1: 入力を検証する", "2: 代替手側の勾配係数を求める", "3: 特徴差に係数を掛け、L2 項を足す"],
  "引数": {
    "weights": "重みw（有限）",
    "teacher_features": "教師手 a* の葉の特徴 phi_t（有限。重みと同じ長さ）",
    "alternative_features": "代替手 a の葉の特徴 phi_a（有限。重みと同じ長さ）",
    "tau": "温度（有限かつ正）",
    "l2": "L2係数（有限かつ0以上）"
  },
  "戻り値": "重みと同じ長さの勾配",
  "副作用": "なし",
  "エラー": "入力が不正なら std::invalid_argument"
} */
[[nodiscard]] std::vector<double> pairwise_weight_gradient(std::span<const double> weights,
                                                           std::span<const double> teacher_features,
                                                           std::span<const double> alternative_features, double tau,
                                                           double l2);

} // namespace kadoka::bonanza_ranking
