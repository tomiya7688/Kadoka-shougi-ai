#pragma once

/* {
  "責務": "Issue #287（Robust MDP / Distribution Shift）の純粋部分を提供する。学習時と違う分布の集合に対して、候補手ごとの期待損失を求め、集合全体の最悪損失と重み付き平均で集計し、最悪損失が最小の候補手を選ぶ",
  "依存": [
    "標準ライブラリのみ"
  ],
  "補足": [
    "学習・Core・対局への接続は未実装（依存: 学習基盤 / 対局評価。Issue #287）",
    "後悔（regret）の集約は kadoka::minimax_regret を参照。本モジュールは損失そのものを集計する別の目的関数である"
  ]
} */

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::distribution_shift {

/* {
  "責務": {
    "Distribution": "結果の区分（outcome）上の確率分布を1つ表す。学習時とは違う分布の候補の1つ"
  },
  "処理": [
    "識別子・重み・区分ごとの確率を保持する"
  ],
  "フィールド": {
    "id": "表示と追跡に使う識別子",
    "weight": "平均を取るときの重み（有限で0以上）。最悪損失の計算では無視し、集合の全員を見る",
    "probabilities": "区分ごとの確率（有限で0以上、合計は1）"
  },
  "補足": [
    "確率の合計の許容誤差は 1e-9（minimax_regret の件数の許容誤差と同じ桁。Issue #287）"
  ]
} */
struct Distribution {
    std::string id;
    double weight = 1.0;
    std::vector<double> probabilities;
};

/* {
  "責務": {
    "LossTable": "候補手ごと・区分ごとの損失を保持する。損失は小さいほど良い。未設定はゼロ補完せず、使う時に例外にする"
  },
  "処理": [
    "候補手数と区分数を指定して、全セル未設定の表を作る",
    "損失を有限値として設定する",
    "未設定のセルを使おうとしたら例外にする"
  ],
  "フィールド": {
    "candidate_count_": "候補手の数",
    "outcome_count_": "区分の数",
    "values_": "候補手優先の損失（未設定は nullopt）"
  }
} */
class LossTable {
  public:
    /* {
      "責務": {
        "LossTable": "候補手数と区分数を指定して、損失が全て未設定の表を作る"
      },
      "処理": [
        "両方の件数を保持し、全セルを未設定にする"
      ],
      "引数": {
        "candidate_count": "候補手の数",
        "outcome_count": "区分の数"
      },
      "戻り値": {
        "table": "作った表"
      },
      "副作用": [],
      "エラー": [
        "区分数が0ならinvalid_argument（候補手が0件の表は許し、選択は nullopt を返す）"
      ]
    } */
    LossTable(std::size_t candidate_count, std::size_t outcome_count);

    /* {
      "責務": {
        "set_loss": "候補手と区分の損失を設定する"
      },
      "処理": [
        "添字の範囲と損失の有限性を検証する",
        "該当セルに値を入れる"
      ],
      "引数": {
        "candidate": "候補手の添字",
        "outcome": "区分の添字",
        "loss": "損失（有限値）"
      },
      "戻り値": [],
      "副作用": [
        "表の該当セルを書き換える"
      ],
      "エラー": [
        "添字が範囲外、または損失が非有限ならinvalid_argument"
      ]
    } */
    void set_loss(std::size_t candidate, std::size_t outcome, double loss);

    /* {
      "責務": {
        "loss": "候補手と区分の損失を返す"
      },
      "処理": [
        "添字の範囲と設定済みかを検証する",
        "設定値を返す"
      ],
      "引数": {
        "candidate": "候補手の添字",
        "outcome": "区分の添字"
      },
      "戻り値": {
        "loss": "設定された損失"
      },
      "副作用": [],
      "エラー": [
        "添字が範囲外、または未設定ならinvalid_argument"
      ]
    } */
    [[nodiscard]] double loss(std::size_t candidate, std::size_t outcome) const;

    /* {
      "責務": {
        "candidate_count": "候補手の数を返す"
      },
      "処理": [
        "保持している件数を返す"
      ],
      "引数": [],
      "戻り値": {
        "count": "候補手の数"
      },
      "副作用": [],
      "エラー": []
    } */
    [[nodiscard]] std::size_t candidate_count() const;

    /* {
      "責務": {
        "outcome_count": "区分の数を返す"
      },
      "処理": [
        "保持している件数を返す"
      ],
      "引数": [],
      "戻り値": {
        "count": "区分の数"
      },
      "副作用": [],
      "エラー": []
    } */
    [[nodiscard]] std::size_t outcome_count() const;

  private:
    std::size_t candidate_count_;
    std::size_t outcome_count_;
    std::vector<std::optional<double>> values_;
};

/* {
  "責務": {
    "Aggregate": "分布の集合から候補手ごとの値を求める集計方式"
  },
  "処理": [
    "kMean は重み付き平均、kWorst は集合内の最大（最悪）を表す"
  ],
  "フィールド": {
    "kMean": "重み付き平均（重みの合計が0なら例外）",
    "kWorst": "集合内の期待損失の最大"
  }
} */
enum class Aggregate {
    kMean,
    kWorst,
};

/* {
  "責務": {
    "expected_losses": "1つの分布について、候補手ごとの期待損失を求める"
  },
  "処理": [
    "分布と表の区分数が一致し、確率が有効であることを検証する",
    "候補手ごとに区分の損失と確率の内積を取る"
  ],
  "引数": {
    "table": "損失の表",
    "distribution": "分布"
  },
  "戻り値": {
    "losses": "候補手ごとの期待損失"
  },
  "副作用": [],
  "エラー": [
    "確率の数が区分数と違う、確率が負・非有限、合計が1から1e-9を超えて外れる、未設定の損失を使う場合はinvalid_argument"
  ],
  "補足": [
    "重みは見ない（重みは平均の集計でだけ使う）"
  ]
} */
std::vector<double> expected_losses(const LossTable& table, const Distribution& distribution);

/* {
  "責務": {
    "aggregate_losses": "分布の集合から候補手ごとの損失を集計する（平均または最悪）"
  },
  "処理": [
    "集合が空でないことと、各分布の重みの有効性を検証する",
    "各分布の期待損失を求める",
    "kWorst は候補手ごとの最大、kMean は重みで割った加重平均を返す"
  ],
  "引数": {
    "table": "損失の表",
    "set": "分布の集合",
    "aggregate": "集計方式"
  },
  "戻り値": {
    "losses": "候補手ごとの集計値"
  },
  "副作用": [],
  "エラー": [
    "集合が空、重みが負・非有限、kMean で重みの合計が0、その他 expected_losses と同じ入力不備はinvalid_argument"
  ],
  "補足": [
    "kWorst は重み0の分布も含めて集合の全員を見る（ロバスト性は集合を取りこぼさないことで保つ）"
  ]
} */
std::vector<double> aggregate_losses(const LossTable& table, std::span<const Distribution> set, Aggregate aggregate);

/* {
  "責務": {
    "select_robust": "分布の集合に対して、集計値が最小の候補手を選ぶ（既定はロバスト目的の最悪損失）"
  },
  "処理": [
    "aggregate_losses で候補手ごとの値を求める",
    "値が最小の候補手を選ぶ。同点は添字の小さい候補手を選ぶ"
  ],
  "引数": {
    "table": "損失の表",
    "set": "分布の集合",
    "aggregate": "集計方式（既定は kWorst）"
  },
  "戻り値": {
    "index": "選んだ候補手の添字。候補手が0件なら nullopt"
  },
  "副作用": [],
  "エラー": [
    "aggregate_losses と同じ入力不備はinvalid_argument"
  ],
  "補足": [
    "分布の集合が1つの点分布だけなら、最悪損失は通常の最小損失の選択と一致する"
  ]
} */
std::optional<std::size_t> select_robust(const LossTable& table, std::span<const Distribution> set,
                                         Aggregate aggregate = Aggregate::kWorst);

} // namespace kadoka::distribution_shift
