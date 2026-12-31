#pragma once

/* {
  "責務": "若者よ、前だけ向いて歩け（#374）の中核である後悔（regret）の計算を提供する。未来の場合（scenario）ごとの後知恵最善との差を行列にし、後悔の集約方式で候補手を選ぶ",
  "依存": [
    "標準ライブラリのみ"
  ]
} */

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::minimax_regret {

/* {
  "責務": {
    "Scenario": "未来の不確実性の1つの場合を表す（Scenario contract）"
  },
  "処理": [
    "識別子と確率、もっともらしさを保持する"
  ],
  "フィールド": {
    "id": "表示と追跡に使う識別子",
    "probability": "0以上の有限な確率（期待後悔の重み）",
    "plausible": "falseなら計画から除く"
  }
} */
struct Scenario {
    std::string id;
    double probability = 1.0;
    bool plausible = true;
};

/* {
  "責務": {
    "RegretMatrix": "候補手ごと・場合ごとの評価値を保持する。評価値は手番側から見て高いほど良い。欠損はゼロ補完せず未設定として扱う"
  },
  "処理": [
    "候補手数と場合の一覧を検証して作る",
    "評価値を有限値として設定する",
    "欠損を nullopt で返す"
  ],
  "フィールド": {
    "candidate_count_": "候補手の数",
    "scenarios_": "場合の一覧",
    "values_": "候補手優先の評価値（未設定は nullopt）"
  }
} */
class RegretMatrix {
  public:
    /* {
      "責務": {
        "RegretMatrix": "候補手数と場合の一覧を指定して、評価値が全て未設定の行列を作る"
      },
      "処理": [
        "各場合の確率が0以上の有限値かを検証する",
        "全セルを未設定にする"
      ],
      "引数": {
        "candidate_count": "候補手の数",
        "scenarios": "場合の一覧"
      },
      "戻り値": {
        "matrix": "作った行列"
      },
      "副作用": [],
      "エラー": [
        "確率が負または非有限ならinvalid_argument"
      ]
    } */
    RegretMatrix(std::size_t candidate_count, std::vector<Scenario> scenarios);

    /* {
      "責務": {
        "set_value": "候補手と場合の評価値を設定する"
      },
      "処理": [
        "添字が範囲内かを検証する",
        "評価値が有限かを検証する",
        "セルへ保存する"
      ],
      "引数": {
        "candidate": "候補手の添字",
        "scenario": "場合の添字",
        "value": "評価値"
      },
      "戻り値": [],
      "副作用": [
        "該当セルの評価値を書き換える"
      ],
      "エラー": [
        "添字が範囲外ならout_of_range、評価値が非有限ならinvalid_argument"
      ]
    } */
    void set_value(std::size_t candidate, std::size_t scenario, double value);

    /* {
      "責務": {
        "candidate_count": "候補手の数を返す"
      },
      "戻り値": {
        "count": "候補手の数"
      }
    } */
    [[nodiscard]] std::size_t candidate_count() const noexcept;

    /* {
      "責務": {
        "scenario_count": "場合の数を返す"
      },
      "戻り値": {
        "count": "場合の数"
      }
    } */
    [[nodiscard]] std::size_t scenario_count() const noexcept;

    /* {
      "責務": {
        "scenarios": "場合の一覧を返す"
      },
      "戻り値": {
        "scenarios": "場合の一覧への参照"
      }
    } */
    [[nodiscard]] const std::vector<Scenario>& scenarios() const noexcept;

    /* {
      "責務": {
        "value": "候補手と場合の評価値を取り出す"
      },
      "処理": [
        "添字が範囲内かを検証する",
        "設定済みなら値を、未設定なら nullopt を返す"
      ],
      "引数": {
        "candidate": "候補手の添字",
        "scenario": "場合の添字"
      },
      "戻り値": {
        "value": "評価値。未設定なら nullopt"
      },
      "エラー": [
        "添字が範囲外ならout_of_range"
      ]
    } */
    [[nodiscard]] std::optional<double> value(std::size_t candidate, std::size_t scenario) const;

  private:
    std::size_t candidate_count_;
    std::vector<Scenario> scenarios_;
    std::vector<std::optional<double>> values_;
};

/* {
  "責務": {
    "plausible_only": "もっともらしい場合だけを残した行列を作る（plausibility filter）"
  },
  "処理": [
    "plausible が true かつ確率が最低値以上の場合だけを残す",
    "残した場合の評価値を写す"
  ],
  "引数": {
    "matrix": "元の行列",
    "min_probability": "残す確率の下限（0以上の有限値）"
  },
  "戻り値": {
    "filtered": "絞り込んだ行列"
  },
  "副作用": [],
  "エラー": [
    "min_probability が負または非有限ならinvalid_argument"
  ]
} */
RegretMatrix plausible_only(const RegretMatrix& matrix, double min_probability);

/* {
  "責務": {
    "hindsight_best": "場合ごとの後知恵最善（その場合に分かっていれば選べた最善の評価値）を求める（HindsightOracle）"
  },
  "処理": [
    "列に欠損が1つでもあれば nullopt を返す",
    "全候補の評価値の最大を求める",
    "候補が無ければ nullopt"
  ],
  "引数": {
    "matrix": "行列",
    "scenario": "場合の添字"
  },
  "戻り値": {
    "best": "後知恵最善の評価値。列に欠損がある、または候補が無ければ nullopt"
  },
  "エラー": [
    "添字が範囲外ならout_of_range"
  ],
  "補足": [
    "欠損を除いて最大を取ると、欠けた真の最善の代わりに欠損の無い候補が後悔0になるため、列ごと未定にする（#374）"
  ]
} */
std::optional<double> hindsight_best(const RegretMatrix& matrix, std::size_t scenario);

/* {
  "責務": {
    "regret": "候補手の場合ごとの後悔（後知恵最善との差）を求める（Regret Matrix のセル）"
  },
  "処理": [
    "後知恵最善を求める",
    "候補手の評価値との差を返す"
  ],
  "引数": {
    "matrix": "行列",
    "candidate": "候補手の添字",
    "scenario": "場合の添字"
  },
  "戻り値": {
    "regret": "後悔（0以上）。評価値または後知恵最善が無ければ nullopt"
  },
  "エラー": [
    "添字が範囲外ならout_of_range"
  ]
} */
std::optional<double> regret(const RegretMatrix& matrix, std::size_t candidate, std::size_t scenario);

/* {
  "責務": {
    "RegretCriterion": "候補手の場合ごとの後悔の列を1つの値へまとめる共通インターフェース（小さいほど良い）"
  },
  "処理": [
    "後悔と確率の列を検証する",
    "方式に従って集約する"
  ]
} */
class RegretCriterion {
  public:
    /* {
      "責務": {
        "~RegretCriterion": "派生クラスを基底ポインタ経由で安全に破棄する"
      },
      "副作用": []
    } */
    virtual ~RegretCriterion() = default;

    /* {
      "責務": {
        "name": "方式の表示名を返す"
      },
      "戻り値": {
        "name": "方式の名前"
      }
    } */
    [[nodiscard]] virtual std::string name() const = 0;

    /* {
      "責務": {
        "aggregate": "場合ごとの後悔と確率から集約値を求める"
      },
      "処理": [
        "有限性と件数を検証する",
        "方式に従って集約する"
      ],
      "引数": {
        "regrets": "場合ごとの後悔（有限値）",
        "weights": "場合ごとの確率（0以上の有限値、regrets と同じ件数）"
      },
      "戻り値": {
        "value": "集約値（小さいほど良い）"
      },
      "エラー": [
        "件数の不一致・非有限・空の入力はinvalid_argument"
      ]
    } */
    [[nodiscard]] virtual double aggregate(std::span<const double> regrets, std::span<const double> weights) const = 0;

    /* {
      "責務": {
        "defined_for": "この確率の列で集約値を定義できるかを返す（既定では常に定義できる）"
      },
      "処理": [
        "既定では true を返す"
      ],
      "引数": {
        "weights": "場合ごとの確率"
      },
      "戻り値": {
        "defined": "定義できれば true。false なら select_regret は候補手を選ばない"
      },
      "副作用": [],
      "エラー": [
        "なし"
      ],
      "補足": [
        "期待後悔のように確率の合計が0で定義できない方式は、この関数で判定し、select_regret で nullopt にする（例外で中断しない）"
      ]
    } */
    [[nodiscard]] virtual bool defined_for(std::span<const double> weights) const {
        static_cast<void>(weights);
        return true;
    }
};

/* {
  "責務": {
    "MinimaxRegretCriterion": "場合ごとの後悔の最大を返す（Minimax Regret の中心）"
  },
  "処理": [
    "有限性を検証する",
    "最大を返す"
  ],
  "フィールド": [
    "なし（状態を持たない）"
  ]
} */
class MinimaxRegretCriterion final : public RegretCriterion {
  public:
    /* {
      "責務": {
        "name": "方式の表示名を返す"
      },
      "戻り値": {
        "name": "minimax_regret"
      }
    } */
    [[nodiscard]] std::string name() const override;

    /* {
      "責務": {
        "aggregate": "後悔の最大を返す"
      },
      "引数": {
        "regrets": "場合ごとの後悔",
        "weights": "確率（最大の計算には使わない）"
      },
      "戻り値": {
        "value": "後悔の最大"
      },
      "エラー": [
        "件数の不一致・非有限・空の入力はinvalid_argument"
      ]
    } */
    [[nodiscard]] double aggregate(std::span<const double> regrets, std::span<const double> weights) const override;
};

/* {
  "責務": {
    "ExpectedRegretCriterion": "場合の確率で重み付けした後悔の平均を返す（Expected Regret）"
  },
  "処理": [
    "確率の合計が正かを検証する",
    "重み付き平均を返す"
  ],
  "フィールド": [
    "なし（状態を持たない）"
  ]
} */
class ExpectedRegretCriterion final : public RegretCriterion {
  public:
    /* {
      "責務": {
        "name": "方式の表示名を返す"
      },
      "戻り値": {
        "name": "expected_regret"
      }
    } */
    [[nodiscard]] std::string name() const override;

    /* {
      "責務": {
        "defined_for": "確率の合計が正のときだけ期待後悔を定義できると返す"
      },
      "引数": {
        "weights": "場合ごとの確率"
      },
      "戻り値": {
        "defined": "確率の合計が正なら true"
      }
    } */
    [[nodiscard]] bool defined_for(std::span<const double> weights) const override;

    /* {
      "責務": {
        "aggregate": "確率で重み付けした後悔の平均を返す"
      },
      "引数": {
        "regrets": "場合ごとの後悔",
        "weights": "場合ごとの確率"
      },
      "戻り値": {
        "value": "重み付き平均"
      },
      "エラー": [
        "確率の合計が0以下、または入力が不正ならinvalid_argument"
      ]
    } */
    [[nodiscard]] double aggregate(std::span<const double> regrets, std::span<const double> weights) const override;
};

/* {
  "責務": {
    "CvarRegretCriterion": "後悔が大きい側の alpha の割合の平均を返す（CVaR Regret）"
  },
  "処理": [
    "後悔を降順に並べる",
    "件数に alpha を掛けて切り上げた数（1以上）を数える",
    "その数だけの平均を返す"
  ],
  "フィールド": {
    "alpha_": "後悔の大きい側の割合（0より大きく1以下の有限値。1は全体の平均）"
  }
} */
class CvarRegretCriterion final : public RegretCriterion {
  public:
    /* {
      "責務": {
        "CvarRegretCriterion": "割合 alpha を指定して作る"
      },
      "引数": {
        "alpha": "後悔の大きい側の割合（0より大きく1以下の有限値）"
      },
      "戻り値": {
        "criterion": "作った方式"
      },
      "エラー": [
        "alpha が範囲外または非有限ならinvalid_argument"
      ]
    } */
    explicit CvarRegretCriterion(double alpha);

    /* {
      "責務": {
        "name": "方式の表示名を返す"
      },
      "戻り値": {
        "name": "cvar_regret"
      }
    } */
    [[nodiscard]] std::string name() const override;

    /* {
      "責務": {
        "aggregate": "後悔の大きい側 alpha の割合の平均を返す"
      },
      "引数": {
        "regrets": "場合ごとの後悔",
        "weights": "確率（件数の計算には使わない）"
      },
      "戻り値": {
        "value": "上側の平均"
      },
      "エラー": [
        "件数の不一致・非有限・空の入力はinvalid_argument"
      ]
    } */
    [[nodiscard]] double aggregate(std::span<const double> regrets, std::span<const double> weights) const override;

  private:
    double alpha_;
};

/* {
  "責務": {
    "RobustRegretCriterion": "後悔の平均に、後悔のばらつき（標準偏差）を lambda 倍して加えた値を返す（Uncertainty-aware Regret）"
  },
  "処理": [
    "後悔の平均と母標準偏差を求める",
    "平均 + lambda × 標準偏差を返す"
  ],
  "フィールド": {
    "lambda_": "ばらつきを重視する係数（0以上の有限値。0は平均と同じ）"
  }
} */
class RobustRegretCriterion final : public RegretCriterion {
  public:
    /* {
      "責務": {
        "RobustRegretCriterion": "係数 lambda を指定して作る"
      },
      "引数": {
        "lambda": "ばらつきを重視する係数（0以上の有限値）"
      },
      "戻り値": {
        "criterion": "作った方式"
      },
      "エラー": [
        "lambda が負または非有限ならinvalid_argument"
      ]
    } */
    explicit RobustRegretCriterion(double lambda);

    /* {
      "責務": {
        "name": "方式の表示名を返す"
      },
      "戻り値": {
        "name": "robust_regret"
      }
    } */
    [[nodiscard]] std::string name() const override;

    /* {
      "責務": {
        "aggregate": "平均 + lambda × 母標準偏差を返す"
      },
      "引数": {
        "regrets": "場合ごとの後悔",
        "weights": "確率（使わない）"
      },
      "戻り値": {
        "value": "頑健な後悔の値"
      },
      "エラー": [
        "件数の不一致・非有限・空の入力はinvalid_argument"
      ]
    } */
    [[nodiscard]] double aggregate(std::span<const double> regrets, std::span<const double> weights) const override;

  private:
    double lambda_;
};

/* {
  "責務": {
    "select_regret": "方式で各候補手の後悔を集約し、最も小さい候補手の添字を返す（Minimax Regret selector の共通形）"
  },
  "処理": [
    "場合が無い行列は選ばない",
    "場合ごとの後知恵最善と確率を求める",
    "方式が確率の列で定義できなければ選ばない（nullopt）",
    "候補手ごとに後悔の列を作る",
    "欠損がある場合の列、または欠損がある候補手は除く",
    "集約値が最小の候補手を選ぶ（同点は先）"
  ],
  "引数": {
    "criterion": "後悔の集約方式",
    "matrix": "行列"
  },
  "戻り値": {
    "index": "選んだ候補手の添字。使える候補が無ければ nullopt"
  },
  "エラー": [
    "方式が不正な入力を拒否した場合はinvalid_argument（期待後悔で確率の合計が0の場合は nullopt になり、例外にしない）"
  ]
} */
std::optional<std::size_t> select_regret(const RegretCriterion& criterion, const RegretMatrix& matrix);

/* {
  "責務": {
    "RegretInterval": "後悔の下限と上限の区間（anytime の不確かな後悔）"
  },
  "フィールド": {
    "lower": "後悔の下限",
    "upper": "後悔の上限"
  }
} */
struct RegretInterval {
    double lower;
    double upper;
};

/* {
  "責務": {
    "AnytimeSelection": "途中打ち切りの選択結果（最良の既知候補、残った候補、確定したかどうか）"
  },
  "フィールド": {
    "best": "上限が最も小さい候補手の添字（無ければ nullopt）",
    "remaining": "除外されずに残った候補手の添字",
    "settled": "best が他の残存候補より確実に悪くないなら true"
  }
} */
struct AnytimeSelection {
    std::optional<std::size_t> best;
    std::vector<std::size_t> remaining;
    bool settled;
};

/* {
  "責務": {
    "anytime_minimax_regret": "候補手ごと場合ごとの後悔の区間から、Minimax Regret で選べる候補を途中の状態で絞る（anytime regret bounds）"
  },
  "処理": [
    "候補手ごとに最大後悔の区間（下限の最大、上限の最大）を求める",
    "他候補の上限より下限が大きい候補を除く",
    "残りで上限が最小の候補を best にする",
    "best の上限が他の残存候補の下限以下なら確定とする"
  ],
  "引数": {
    "intervals_per_candidate": "候補手ごとの場合別の後悔の区間の列"
  },
  "戻り値": {
    "selection": "途中の選択結果"
  },
  "副作用": [],
  "エラー": [
    "区間が不正（下限が上限より大きい、非有限）ならinvalid_argument"
  ]
} */
AnytimeSelection anytime_minimax_regret(std::span<const std::vector<RegretInterval>> intervals_per_candidate);

/* {
  "責務": {
    "realized_regret": "対局後の実際の着手の後悔（後知恵最善 - 指した手の評価値）を求める（post-game realized regret）"
  },
  "処理": [
    "両方の値が有限かを検証する",
    "差を返す"
  ],
  "引数": {
    "hindsight_best_value": "その局面で後から見て最善だった評価値",
    "played_value": "実際に指した手の評価値"
  },
  "戻り値": {
    "regret": "後悔（負になり得る値はそのまま返す）"
  },
  "エラー": [
    "非有限の値はinvalid_argument"
  ]
} */
double realized_regret(double hindsight_best_value, double played_value);

/* {
  "責務": {
    "CalibrationSummary": "予測した後悔と実現した後悔の対応の要約（Calibration）"
  },
  "フィールド": {
    "count": "組の数",
    "mean_predicted": "予測の平均",
    "mean_realized": "実現の平均",
    "mean_absolute_error": "予測と実現の差の絶対値の平均"
  }
} */
struct CalibrationSummary {
    std::size_t count;
    double mean_predicted;
    double mean_realized;
    double mean_absolute_error;
};

/* {
  "責務": {
    "calibrate_regret": "予測した後悔と実現した後悔の組から較正の要約を求める"
  },
  "処理": [
    "件数が一致し空でないことを確かめる",
    "平均と平均絶対誤差を求める"
  ],
  "引数": {
    "predicted": "予測した後悔の列",
    "realized": "実現した後悔の列"
  },
  "戻り値": {
    "summary": "較正の要約"
  },
  "エラー": [
    "件数の不一致・空・非有限はinvalid_argument"
  ]
} */
CalibrationSummary calibrate_regret(std::span<const double> predicted, std::span<const double> realized);

} // namespace kadoka::minimax_regret
