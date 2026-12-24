#pragma once

#include "kadoka/ai_package/path_history.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::path_aware {

/*
{
  "責務": {
    "CandidateScore": "候補手1手の評価値と、その値が学習モデル由来かを表す"
  },
  "フィールド": {
    "move_usi": "候補手のUSI",
    "score": "大きいほど良い評価値",
    "from_model": "学習モデル由来ならtrue、fallbackならfalse"
  },
  "補足": [
    "score は順位付けにだけ使う。確率や勝率の意味は持たない"
  ]
}
*/
struct CandidateScore {
    std::string move_usi{};
    double score{0.0};
    bool from_model{false};

    friend bool operator==(const CandidateScore& lhs, const CandidateScore& rhs) = default;
};

/*
{
  "責務": {
    "PathFeatures": "候補手1手について経路履歴から取り出す特徴量を表す"
  },
  "フィールド": {
    "repeat_count": "経路上で候補手が過去に指された回数",
    "is_last_move": "候補手が直前の着手と同じならtrue"
  },
  "補足": [
    "局面だけからは決まらない経路固有の情報を持つ"
  ]
}
*/
struct PathFeatures {
    std::size_t repeat_count{0};
    bool is_last_move{false};

    friend bool operator==(const PathFeatures& lhs, const PathFeatures& rhs) = default;
};

/*
{
  "責務": {
    "LinearWeights": "経路特徴量から候補手の評価値を作る線形モデルの係数を表す"
  },
  "フィールド": {
    "bias": "全候補に共通の切片",
    "repeat_weight": "repeat_count の係数",
    "last_move_weight": "is_last_move の係数"
  },
  "補足": [
    "全ての係数は有限値であること"
  ]
}
*/
struct LinearWeights {
    double bias{0.0};
    double repeat_weight{0.0};
    double last_move_weight{0.0};

    friend bool operator==(const LinearWeights& lhs, const LinearWeights& rhs) = default;
};

/*
{
  "責務": {
    "extract_path_features": "経路履歴から候補手の特徴量を取り出す（history feature hook）"
  },
  "処理": [
    "候補手が空でないことを検査する",
    "経路上の出現回数を数える",
    "末尾の着手と比較する"
  ],
  "引数": {
    "history": "現在局面と着手経路",
    "move_usi": "特徴量を取る候補手のUSI"
  },
  "戻り値": {
    "PathFeatures": "候補手の特徴量。経路が空なら出現回数0・直前着手なし"
  },
  "副作用": "なし",
  "エラー": "move_usiが空ならstd::invalid_argument"
}
*/
[[nodiscard]] PathFeatures extract_path_features(const kadoka::shogi::ai_package::PathHistory& history,
                                                 std::string_view move_usi);

/*
{
  "責務": {
    "CandidateEvaluator": "現在局面と経路履歴を入力に候補手の評価値を返す評価器の境界を定める"
  },
  "処理": [
    "履歴と候補手一覧を受け取る",
    "候補手ごとの評価値を入力と同じ順序で返す"
  ],
  "補足": [
    "実装はモデルの有無にかかわらず同じ境界を使う"
  ]
}
*/
class CandidateEvaluator {
  public:
    /*
    {
      "責務": {
        "~CandidateEvaluator": "派生評価器を基底型経由で安全に破棄する"
      },
      "処理": [
        "virtual デストラクタとして解放を派生型へ委譲する"
      ],
      "戻り値": []
    }
    */
    virtual ~CandidateEvaluator() = default;

    /*
    {
      "責務": {
        "evaluate": "候補手ごとの評価値を入力と同じ順序で返す"
      },
      "処理": [
        "候補手が空でないことを検査する",
        "派生評価器の規則で候補ごとに評価値を作る"
      ],
      "引数": {
        "history": "現在局面と着手経路",
        "candidates_usi": "評価する候補手のUSI一覧"
      },
      "戻り値": "候補手ごとのCandidateScore（入力と同じ順序）",
      "副作用": "なし",
      "エラー": "空の候補手があればstd::invalid_argument"
    }
    */
    [[nodiscard]] virtual std::vector<CandidateScore>
    evaluate(const kadoka::shogi::ai_package::PathHistory& history,
             const std::vector<std::string>& candidates_usi) const = 0;
};

/*
{
  "責務": {
    "PathAwareEvaluator": "経路特徴量の線形モデルで候補手を評価し、モデルが無い時は中立値で退避する"
  },
  "フィールド": {
    "weights_": "線形モデルの係数（未設定ならfallback）"
  },
  "処理": [
    "モデルがあれば特徴量から評価値を作る",
    "モデルが無ければ全候補を0.0・from_model=falseで返す"
  ],
  "補足": [
    "fallbackの入力順は rank_candidates で保たれる"
  ]
}
*/
class PathAwareEvaluator final : public CandidateEvaluator {
  public:
    /*
    {
      "責務": {
        "PathAwareEvaluator": "係数の有無を指定して評価器を作る"
      },
      "処理": [
        "係数が有限値か検査する",
        "係数を保存する（nulloptならfallback）"
      ],
      "引数": {
        "weights": "線形モデルの係数。std::nulloptなら空モデル"
      },
      "戻り値": [],
      "副作用": "なし",
      "エラー": "係数に非有限値があればstd::invalid_argument"
    }
    */
    explicit PathAwareEvaluator(std::optional<LinearWeights> weights = std::nullopt);

    /*
    {
      "責務": {
        "has_model": "学習モデルの係数を持つかを返す"
      },
      "処理": [
        "係数の有無を参照する"
      ],
      "戻り値": "係数を持つならtrue、fallbackならfalse",
      "副作用": "なし"
    }
    */
    [[nodiscard]] bool has_model() const noexcept;

    /*
    {
      "責務": {
        "evaluate": "経路特徴量から候補手ごとの評価値を作る"
      },
      "処理": [
        "候補手を検査する",
        "モデルがあれば係数で線形結合する",
        "線形結合の和が有限か検査する",
        "無ければ0.0を入れる"
      ],
      "引数": {
        "history": "現在局面と着手経路",
        "candidates_usi": "評価する候補手のUSI一覧"
      },
      "戻り値": "候補手ごとのCandidateScore（入力と同じ順序）",
      "副作用": "なし",
      "エラー": "空の候補手、または和が無限大・NaNになる場合はstd::invalid_argument"
    }
    */
    [[nodiscard]] std::vector<CandidateScore> evaluate(const kadoka::shogi::ai_package::PathHistory& history,
                                                       const std::vector<std::string>& candidates_usi) const override;

  private:
    std::optional<LinearWeights> weights_{};
};

/*
{
  "責務": {
    "rank_candidates": "評価値の高い順に候補手を並べる"
  },
  "処理": [
    "評価器で候補ごとの評価値を作る",
    "評価値の降順へ安定ソートする（同点は入力順）"
  ],
  "引数": {
    "evaluator": "使う評価器",
    "history": "現在局面と着手経路",
    "candidates_usi": "並べる候補手のUSI一覧"
  },
  "戻り値": "評価値の高い順のCandidateScore一覧",
  "副作用": "なし",
  "エラー": "評価器が投げた std::invalid_argument をそのまま送出する"
}
*/
[[nodiscard]] std::vector<CandidateScore> rank_candidates(const CandidateEvaluator& evaluator,
                                                          const kadoka::shogi::ai_package::PathHistory& history,
                                                          const std::vector<std::string>& candidates_usi);

} // namespace kadoka::path_aware
