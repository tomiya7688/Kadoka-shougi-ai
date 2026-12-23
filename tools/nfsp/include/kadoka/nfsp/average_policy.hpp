#pragma once

/* {
  "責務": "NFSP の平均戦略（average policy）を情報集合ごとに表形式で保持する。最良応答側が実際に選んだ行動の重み付き頻度を積み上げ、その比率を平均戦略とする。#231",
  "依存": [
    "標準ライブラリのみ"
  ]
} */

#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

namespace kadoka::nfsp {

/* {
  "責務": {
    "AveragePolicy": "情報集合ごとの行動の重み付き頻度を保持し、平均戦略の確率分布を返す"
  },
  "処理": [
    "観測のたびに、その情報集合の行動の重みを加算する",
    "確率は重みの比率で求める",
    "未観測の情報集合は一様分布を返す（NFSP の標準の初期値）"
  ],
  "フィールド": {
    "sums_": "情報集合のキーから、行動ごとの重みの累計への対応"
  },
  "副作用": "observe で内部の累計が増える",
  "エラー": [
    "行動数が0、行動番号が範囲外、重みが正の有限値でない、既存の行動数と食い違う時は std::invalid_argument"
  ]
} */
class AveragePolicy {
  public:
    /* {
      "責務": {
        "observe": "最良応答側が選んだ行動を、情報集合の平均戦略へ重み付きで積む"
      },
      "処理": [
        "引数を検証する",
        "情報集合の累計を、初回なら行動数の長さで作る",
        "選んだ行動の重みに weight を加算する"
      ],
      "引数": {
        "info_state": "情報集合のキー",
        "legal_count": "その局面の合法手数（1以上）",
        "action": "選ばれた行動の番号（0以上 legal_count 未満）",
        "weight": "加算する重み（正の有限値。1 なら頻度平均）"
      },
      "戻り値": [],
      "副作用": "内部の累計が変わる",
      "エラー": [
        "引数が範囲外、または既存の合法手数と食い違う時は std::invalid_argument"
      ]
    } */
    void observe(const std::string& info_state, std::size_t legal_count, std::size_t action, double weight);

    /* {
      "責務": {
        "probabilities": "情報集合の平均戦略の確率分布を返す"
      },
      "処理": [
        "情報集合が未観測、または累計が0なら一様分布を返す",
        "そうでなければ行動ごとの重みを合計で割る"
      ],
      "引数": {
        "info_state": "情報集合のキー",
        "legal_count": "その局面の合法手数（1以上）"
      },
      "戻り値": {
        "probabilities": "合法手数の長さの確率分布（合計は1）"
      },
      "副作用": [],
      "エラー": [
        "legal_count が0、または既存の合法手数と食い違う時は std::invalid_argument"
      ]
    } */
    std::vector<double> probabilities(const std::string& info_state, std::size_t legal_count) const;

    /* {
      "責務": {
        "contains": "情報集合が1回以上観測されているかを返す"
      },
      "処理": [
        "キーの有無を検索して返す"
      ],
      "引数": {
        "info_state": "情報集合のキー"
      },
      "戻り値": {
        "contains": "観測済みなら true"
      },
      "副作用": [],
      "エラー": []
    } */
    bool contains(const std::string& info_state) const;

    /* {
      "責務": {
        "state_count": "観測済みの情報集合の数を返す"
      },
      "処理": [
        "表の大きさを返す"
      ],
      "引数": [],
      "戻り値": {
        "state_count": "観測済み情報集合の数"
      },
      "副作用": [],
      "エラー": []
    } */
    std::size_t state_count() const noexcept;

  private:
    std::unordered_map<std::string, std::vector<double>> sums_;
};

} /* namespace kadoka::nfsp */
