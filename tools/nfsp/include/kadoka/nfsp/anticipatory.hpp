#pragma once

/* {
  "責務": "NFSP の anticipatory mixing を提供する。最良応答の方策と平均戦略を混合比 eta で混ぜた行動分布 sigma を作り、行動の供給元を1回ごとに選ぶ。#231",
  "依存": [
    "標準ライブラリのみ"
  ]
} */

#include <cstddef>
#include <vector>

namespace kadoka::nfsp {

/* {
  "責務": {
    "BehaviorSource": "1手ごとに行動を決める方策の供給元を表す"
  },
  "処理": [
    "kBestResponse は最良応答の方策から、kAverage は平均戦略から行動を取る"
  ],
  "フィールド": {
    "kBestResponse": "最良応答の方策",
    "kAverage": "平均戦略"
  },
  "副作用": [],
  "エラー": []
} */
enum class BehaviorSource {
    kBestResponse,
    kAverage,
};

/* {
  "責務": {
    "mix_policies": "最良応答の方策と平均戦略を混合比 eta で混ぜ、行動分布 sigma = eta * best + (1 - eta) * average を作る"
  },
  "処理": [
    "eta が [0,1] の有限値かを検査する",
    "両分布の長さが等しく、各要素が有限な非負値で合計が1かを検査する",
    "要素ごとに混合して返す"
  ],
  "引数": {
    "best_response": "最良応答の方策の確率分布",
    "average_policy": "平均戦略の確率分布",
    "eta": "最良応答側の混合比（0なら平均戦略のみ、1なら最良応答のみ）"
  },
  "戻り値": {
    "mixed": "混合後の確率分布（合計は1）"
  },
  "副作用": [],
  "エラー": [
    "eta が範囲外、分布の長さが不一致、または分布として不正な時は std::invalid_argument"
  ]
} */
std::vector<double> mix_policies(const std::vector<double>& best_response, const std::vector<double>& average_policy,
                                 double eta);

/* {
  "責務": {
    "choose_behavior_source": "1手ごとに、最良応答の方策と平均戦略のどちらから行動を取るかを決める"
  },
  "処理": [
    "一様乱数 u が eta より小さければ最良応答を選ぶ",
    "そうでなければ平均戦略を選ぶ",
    "乱数そのものは呼び出し側が引く（この関数は純粋に判定だけを行う）"
  ],
  "引数": {
    "eta": "最良応答を選ぶ確率（[0,1]）",
    "uniform_draw": "[0,1) の一様乱数"
  },
  "戻り値": {
    "source": "選ばれた供給元"
  },
  "副作用": [],
  "エラー": [
    "eta が範囲外、または uniform_draw が [0,1) 外の時は std::invalid_argument"
  ]
} */
BehaviorSource choose_behavior_source(double eta, double uniform_draw);

} /* namespace kadoka::nfsp */
