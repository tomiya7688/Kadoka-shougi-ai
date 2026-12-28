#pragma once

#include "kadoka/training/training_template_registry.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace kadoka::shogi::training {

/*
{
  "責務": {
    "TemplateScoreFunction": "1組のハイパーパラメータ値を受け取り、評価値（大きいほど良い）を返す評価関数の型"
  },
  "処理": [],
  "引数": {
    "values": "パラメータ名から値への対応。探索範囲の中の値"
  },
  "戻り値": {
    "double": "評価値。リーグの勝率などを想定する。有限値でなければ探索は失敗する"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "対局の実行は評価関数の中の処理であり、探索器は対局の仕組みを持たない（依存: 対局評価 #428・学習基盤 #66）"
  ]
}
*/
using TemplateScoreFunction = std::function<double(const std::map<std::string, double>& values)>;

/*
{
  "責務": {
    "TemplateSearchConfig": "探索の乱数種と評価回数を表す"
  },
  "フィールド": {
    "seed": "乱数種。同じ種と同じ範囲なら同じ候補列になる",
    "trials": "評価する候補の総数。1以上1000以下。1件目は必ず既定値"
  },
  "補足": [
    "既定値を1件目に評価するため、探索の結果は既定値の評価値を下回らない"
  ]
}
*/
struct TemplateSearchConfig {
    std::uint64_t seed{0};
    std::size_t trials{20};
};

/*
{
  "責務": {
    "TemplateSearchTrial": "1回の評価で使った値と、その評価値を表す"
  },
  "フィールド": {
    "values": "パラメータ名から値への対応",
    "score": "評価関数が返した評価値"
  }
}
*/
struct TemplateSearchTrial {
    std::map<std::string, double> values{};
    double score{0.0};
};

/*
{
  "責務": {
    "TemplateSearchResult": "探索の全評価記録と、最良の候補の位置を表す"
  },
  "フィールド": {
    "trials": "評価した順の全候補。trials[0] は既定値",
    "best_index": "評価値が最大の候補の位置。同点なら先に評価した方"
  },
  "補足": [
    "同じ評価値が続く時は先の候補を残すため、既定値は同点の時に優先される"
  ]
}
*/
struct TemplateSearchResult {
    std::vector<TemplateSearchTrial> trials{};
    std::size_t best_index{0};
};

/*
{
  "責務": {
    "uses_log_scale": "パラメータの範囲を対数の一様分布で候補にするかを判定する"
  },
  "処理": [
    "最小値が正で、最大値が最小値の100倍以上なら対数の一様分布を使うと判定する",
    "そうでなければ通常の一様分布を使う"
  ],
  "引数": {
    "range": "判定するハイパーパラメータの範囲"
  },
  "戻り値": {
    "bool": "対数の一様分布を使うならtrue"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "学習率のように桁をまたぐ範囲で、桁ごとに同じ確率で候補を出すための規則"
  ]
}
*/
[[nodiscard]] bool uses_log_scale(const HyperparameterRange& range);

/*
{
  "責務": {
    "search_template_hyperparameters": "テンプレートの探索範囲の中から、評価関数の評価値が最大になる候補を乱数で探す"
  },
  "処理": [
    "テンプレートを検証し、評価関数と評価回数を確認する",
    "1件目は既定値を評価する",
    "2件目以降は、乱数種から作る一様な実数を範囲へ写し、整数の項目は四捨五入して範囲内に収める",
    "各候補の評価値が有限かを確認し、最大の評価値の候補を選ぶ（同点は先の候補）"
  ],
  "引数": {
    "tmpl": "探索するテンプレート。範囲と既定値を使う",
    "config": "乱数種と評価回数",
    "evaluate": "評価関数。候補を受け取り評価値を返す"
  },
  "戻り値": {
    "TemplateSearchResult": "全候補の記録と最良の候補の位置"
  },
  "副作用": {
    "evaluate": "評価関数を候補の数だけ呼ぶ。対局などの副作用は評価関数の責任"
  },
  "エラー": {
    "TrainingTemplateRegistryError": "テンプレートが無効（その種別）、評価関数が空（InvalidField）、評価回数が範囲外（OutOfRange）、評価値が有限でない（OutOfRange）のとき"
  },
  "補足": [
    "乱数はstd::mt19937_64のみを使い、一様な実数も自前で作る。標準ライブラリの分布の実装差に依らず、同じ種なら同じ結果になる",
    "探索の方法は一様なランダム探索であり、学習結果による逐次の絞り込みは行わない（リーグ評価の結果が揃った後に拡張する）"
  ]
}
*/
[[nodiscard]] TemplateSearchResult search_template_hyperparameters(const TrainingTemplate& tmpl,
                                                                   const TemplateSearchConfig& config,
                                                                   const TemplateScoreFunction& evaluate);

/*
{
  "責務": {
    "ValidationLossFunction": "学習率を受け取り、検証データでの損失（小さいほど良い）を返す関数の型"
  },
  "処理": [],
  "引数": {
    "learning_rate": "評価する学習率。テンプレートの learning_rate の範囲内の値"
  },
  "戻り値": {
    "double": "検証データでの損失。有限値でなければ調整は失敗する"
  },
  "副作用": {},
  "エラー": {},
  "補足": [
    "学習の実行は関数の中の処理であり、調整器は学習の仕組みを持たない（依存: 学習基盤 #66）"
  ]
}
*/
using ValidationLossFunction = std::function<double(double learning_rate)>;

/*
{
  "責務": {
    "LearningRateTuneConfig": "学習率の調整で評価する回数を表す"
  },
  "フィールド": {
    "trials": "損失を評価する回数。1以上1000以下。1件目は必ず既定値"
  },
  "補足": [
    "評価回数が尽きた時点の最良を採用する。収束した時は評価回数を使い切らずに終わる"
  ]
}
*/
struct LearningRateTuneConfig {
    std::size_t trials{12};
};

/*
{
  "責務": {
    "LearningRateTrial": "1回の評価で使った学習率と、その検証損失を表す"
  },
  "フィールド": {
    "learning_rate": "評価した学習率",
    "validation_loss": "検証データでの損失"
  }
}
*/
struct LearningRateTrial {
    double learning_rate{0.0};
    double validation_loss{0.0};
};

/*
{
  "責務": {
    "LearningRateTuneResult": "学習率の調整で評価した全記録と、最良の位置を表す"
  },
  "フィールド": {
    "trials": "評価した順の全候補。trials[0] は既定値",
    "best_index": "検証損失が最小の候補の位置。同点なら先に評価した方"
  }
}
*/
struct LearningRateTuneResult {
    std::vector<LearningRateTrial> trials{};
    std::size_t best_index{0};
};

/*
{
  "責務": {
    "tune_learning_rate_by_validation_loss": "テンプレートの learning_rate の範囲で、検証損失が最小になる学習率を決定的に探す"
  },
  "処理": [
    "テンプレートを検証し、learning_rate の範囲（最小値が正）と評価回数と損失関数を確認する",
    "1件目は既定値を評価する",
    "対数の空間で、現在の最良の値の両側へ幅の分だけ動かして評価する。改善があれば最良へ移り、なければ幅を半分にする",
    "損失が有限でなければ失敗する。評価回数を使い切るか、幅が範囲の1e-9倍より小さくなった時点で終わる",
    "最小の損失の候補を選ぶ（同点は先の候補）"
  ],
  "引数": {
    "tmpl": "learning_rate の範囲と既定値を持つテンプレート",
    "config": "評価回数",
    "validation_loss": "学習率から検証損失を返す関数"
  },
  "戻り値": {
    "LearningRateTuneResult": "評価した全記録と最良の位置"
  },
  "副作用": {
    "validation_loss": "損失関数を評価回数だけ呼ぶ。学習の実行は損失関数の責任"
  },
  "エラー": {
    "TrainingTemplateRegistryError": "テンプレートが無効、learning_rate が無い（InvalidField）、最小値が正でない（OutOfRange）、評価回数が範囲外（OutOfRange）、損失関数が空（InvalidField）、損失が有限でない（OutOfRange）のとき"
  },
  "補足": [
    "乱数を使わないため、同じテンプレートと損失関数なら常に同じ結果になる",
    "局所探索のため、損失が複数の谷を持つ場合は局所的な最小を返すことがある。既定値から探すため、既定値より悪い候補は採用しない",
    "学習率の既定値と範囲の根拠は設計書の既定値の節を参照する（#66）"
  ]
}
*/
[[nodiscard]] LearningRateTuneResult
tune_learning_rate_by_validation_loss(const TrainingTemplate& tmpl, const LearningRateTuneConfig& config,
                                      const ValidationLossFunction& validation_loss);

} // namespace kadoka::shogi::training
