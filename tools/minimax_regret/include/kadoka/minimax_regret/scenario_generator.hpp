#pragma once

/* {
  "責務": {
    "ScenarioGenerator": "評価器と相手方策の因子から、候補手の間で共有する場合（Scenario）の集合を決まった順序で作る（Scenario contract の生成）"
  },
  "依存": [
    "kadoka_shogi_minimax_regret（Scenario）"
  ]
} */

#include "kadoka/minimax_regret/minimax_regret.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::minimax_regret {

/* {
  "責務": {
    "ScenarioFactor": "場合を組み立てる評価器の因子（名前・重み・もっともらしさ）を保持する"
  },
  "処理": [
    "名前と重みともっともらしさを保持する"
  ],
  "フィールド": {
    "name": "因子の名前（同じ因子の中で一意）",
    "weight": "重み（0以上の有限値）",
    "plausible": "falseならこの因子を含む場合を計画から除く"
  }
} */
struct ScenarioFactor {
    std::string name;
    double weight = 1.0;
    bool plausible = true;
};

/* {
  "責務": {
    "OpponentPolicy": "相手方策の種類を表す。候補手の後に相手が指す応手の決め方を定める"
  },
  "処理": [
    "NoReply は相手の応手を考えず、自分の着手後の局面を評価する",
    "AdversarialReply は相手の合法応手のうち評価を最も下げる応手を選ぶ（最悪応手）"
  ]
} */
enum class OpponentPolicy : std::uint8_t {
    NoReply,
    AdversarialReply,
};

/* {
  "責務": {
    "opponent_policy_name": "相手方策の機械名を返す（場合の識別子に使う）"
  },
  "処理": [
    "方策に対応する固定の文字列を返す"
  ],
  "引数": {
    "policy": "相手方策"
  },
  "戻り値": {
    "name": "no_reply または adversarial_reply"
  },
  "副作用": [],
  "エラー": [
    "なし"
  ]
} */
[[nodiscard]] std::string opponent_policy_name(OpponentPolicy policy);

/* {
  "責務": {
    "OpponentFactor": "相手方策の因子（方策・重み・もっともらしさ）を保持する"
  },
  "処理": [
    "方策と重みともっともらしさを保持する"
  ],
  "フィールド": {
    "policy": "相手方策",
    "weight": "重み（0以上の有限値）",
    "plausible": "falseならこの方策を含む場合を計画から除く"
  }
} */
struct OpponentFactor {
    OpponentPolicy policy = OpponentPolicy::NoReply;
    double weight = 1.0;
    bool plausible = true;
};

/* {
  "責務": {
    "ScenarioCombo": "1つの場合と、その場合を決めた評価器・相手方策の添字を組にする"
  },
  "フィールド": {
    "scenario": "場合の本体（識別子・確率・もっともらしさ）",
    "evaluator_index": "評価器の添字（ScenarioFactor の並び）",
    "opponent": "相手方策"
  }
} */
struct ScenarioCombo {
    Scenario scenario;
    std::size_t evaluator_index = 0;
    OpponentPolicy opponent = OpponentPolicy::NoReply;
};

/* {
  "責務": {
    "ScenarioGenerator": "評価器の因子と相手方策の因子の直積から、場合の一覧を作る（Scenario contract の生成）"
  },
  "処理": [
    "因子の名前の一意性と重みを検証する",
    "評価器を外側、相手方策を内側にして組を作る",
    "組の重みの積を全体の合計で割って確率にする",
    "両方の因子が plausible の組だけを plausible とする"
  ],
  "フィールド": {
    "evaluators_": "評価器の因子の一覧",
    "opponents_": "相手方策の因子の一覧"
  }
} */
class ScenarioGenerator {
  public:
    /* {
      "責務": {
        "ScenarioGenerator": "評価器と相手方策の因子を指定して作る"
      },
      "処理": [
        "両方の一覧が空でないかを検証する",
        "重みが0以上の有限値かを検証する",
        "評価器の名前の重複と相手方策の重複を拒否する",
        "因子を保存する"
      ],
      "引数": {
        "evaluators": "評価器の因子の一覧",
        "opponents": "相手方策の因子の一覧"
      },
      "戻り値": {
        "generator": "作った生成器"
      },
      "副作用": [],
      "エラー": [
        "一覧が空、重みが負または非有限、名前の重複、方策の重複はinvalid_argument"
      ]
    } */
    ScenarioGenerator(std::vector<ScenarioFactor> evaluators, std::vector<OpponentFactor> opponents);

    /* {
      "責務": {
        "generate": "評価器と相手方策の直積の場合の一覧を返す"
      },
      "処理": [
        "重みの合計が正かを検証する",
        "評価器・相手方策の順に組を作る",
        "重みの積を合計で割って確率を付ける"
      ],
      "引数": [],
      "戻り値": {
        "combos": "場合の組の一覧（評価器を外側、相手方策を内側の順）"
      },
      "副作用": [],
      "エラー": [
        "全組の重みの合計が0ならinvalid_argument"
      ]
    } */
    [[nodiscard]] std::vector<ScenarioCombo> generate() const;

  private:
    std::vector<ScenarioFactor> evaluators_;
    std::vector<OpponentFactor> opponents_;
};

} // namespace kadoka::minimax_regret
