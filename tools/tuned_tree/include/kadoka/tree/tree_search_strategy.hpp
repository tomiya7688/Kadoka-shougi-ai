#pragma once

#include "kadoka/tree/pure_tree.hpp"

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::tree {

/* {
  "責務": {"TreeSearchScore": "候補辺1本のスコアと辺IDを対にして保持する値オブジェクト"},
  "フィールド": {
    "edge_id": "スコアを付けた候補辺のID",
    "score": "戦略が付けたスコア（同点の判定に使う）"
  }
} */
struct TreeSearchScore {
    std::string edge_id{};
    double score{0.0};
};

/* {
  "責務": {"TreeSearchStrategy": "候補辺にスコアを付け、探索で選ぶ辺を決める交換可能な戦略の基底インターフェース"},
  "処理": [
    "候補辺のスコアを派生クラスが計算する",
    "choose_edgeで最大スコアの辺を選ぶ（同点は辺IDが小さい方）"
  ],
  "補足": [
    "候補辺は同じ親ノードに属し、IDは一意でなければならない",
    "学習や自動調整は行わない"
  ]
} */
class TreeSearchStrategy {
public:
    /* {
      "責務": {"~TreeSearchStrategy": "派生クラスを基底ポインタ経由で安全に破棄する"},
      "副作用": {},
      "エラー": {}
    } */
    virtual ~TreeSearchStrategy() = default;

    /* {
      "責務": {"id": "戦略の識別子を返す（保存形式と取り違えないための名前）"},
      "戻り値": {"id": "戦略ID。uct と puct で異なる固定文字列"}
    } */
    [[nodiscard]] virtual std::string_view id() const noexcept = 0;

    /* {
      "責務": {"score_edges": "候補辺それぞれにスコアを付ける"},
      "処理": [
        "親ノードと候補辺の整合性を検証する",
        "方式ごとのスコアを候補の順に計算する"
      ],
      "引数": {
        "parent": "候補辺の親となるノード",
        "candidates": "スコアを付ける候補辺（空でもよい）"
      },
      "戻り値": {"scores": "候補と同じ順序のスコア一覧"},
      "エラー": {
        "std::invalid_argument": "親または候補の値が不正、候補IDが重複、親が一致しない",
        "std::overflow_error": "スコアが有限値にならない"
      }
    } */
    [[nodiscard]] virtual std::vector<TreeSearchScore> score_edges(
        const PureTreeNode& parent,
        std::span<const PureTreeEdge> candidates
    ) const = 0;

    /* {
      "責務": {"choose_edge": "候補辺の中から最大スコアの辺IDを選ぶ"},
      "処理": [
        "score_edgesでスコアを計算する",
        "スコアが大きい辺を選ぶ",
        "同点なら辺IDが辞書順で小さい辺を選ぶ"
      ],
      "引数": {
        "parent": "候補辺の親となるノード",
        "candidates": "選択の対象となる候補辺"
      },
      "戻り値": {"edge_id": "選んだ辺のID。候補が空ならnullopt"},
      "エラー": {"std::invalid_argument": "score_edgesと同じ条件"}
    } */
    [[nodiscard]] std::optional<std::string> choose_edge(
        const PureTreeNode& parent,
        std::span<const PureTreeEdge> candidates
    ) const;
};

/* {
  "責務": {"UctStrategy": "UCT（参照実装）として、平均価値と探索項の和で候補辺を評価する"},
  "処理": [
    "未訪問の辺は正の無限大のスコアにして先に探索させる",
    "訪問済みの辺は Q + C * sqrt(log(親の訪問数 + 1) / 辺の訪問数) で評価する"
  ],
  "フィールド": {"exploration_": "探索係数C（0以上の有限値）"}
} */
class UctStrategy final : public TreeSearchStrategy {
public:
    /* {
      "責務": {"UctStrategy": "探索係数を指定してUCT戦略を作る"},
      "処理": ["探索係数が有限かつ0以上であることを検証する"],
      "引数": {"exploration": "探索係数C。既定値はsqrt(2)"},
      "エラー": {"std::invalid_argument": "探索係数が負または有限でない"}
    } */
    explicit UctStrategy(double exploration = 1.4142135623730951);

    /* {
      "責務": {"id": "UCT戦略の識別子を返す"},
      "戻り値": {"id": "kadoka.tree_search.uct.v1"}
    } */
    [[nodiscard]] std::string_view id() const noexcept override;

    /* {
      "責務": {"score_edges": "UCTのスコアを候補辺ごとに計算する"},
      "処理": [
        "親ノードと候補辺を検証する",
        "未訪問の辺に正の無限大を付ける",
        "訪問済みの辺にQ + C * sqrt(log(N + 1) / n) を付ける"
      ],
      "引数": {
        "parent": "候補辺の親となるノード（訪問数Nを使う）",
        "candidates": "スコアを付ける候補辺"
      },
      "戻り値": {"scores": "候補と同じ順序のUCTスコア一覧"},
      "エラー": {
        "std::invalid_argument": "親または候補の値が不正",
        "std::overflow_error": "訪問済みの辺のスコアが有限値にならない"
      }
    } */
    [[nodiscard]] std::vector<TreeSearchScore> score_edges(
        const PureTreeNode& parent,
        std::span<const PureTreeEdge> candidates
    ) const override;

private:
    /* 探索係数C。コンストラクタで有限かつ0以上を確認済み */
    double exploration_;
};

/* {
  "責務": {"TreePriorFunction": "候補辺ごとの事前確率（prior）を返す呼び出し可能オブジェクトの型"},
  "引数": {
    "parent": "候補辺の親となるノード",
    "edge": "事前確率を求める候補辺"
  },
  "戻り値": {"prior": "非負の有限な事前確率。候補全体の和で正規化される"}
} */
using TreePriorFunction = std::function<double(
    const PureTreeNode& parent,
    const PureTreeEdge& edge
)>;

/* {
  "責務": {"PuctStrategy": "事前確率を使うPUCT（prior hook）として、候補辺を評価する"},
  "処理": [
    "priorを候補ごとに取得し、負や非有限の値を拒否する",
    "priorを候補全体の和で正規化する",
    "Q + C * P * sqrt(N) / (1 + n) で評価する"
  ],
  "フィールド": {
    "exploration_": "探索係数C（0以上の有限値）",
    "prior_function_": "候補辺ごとの事前確率を返す関数（空不可）"
  },
  "補足": ["priorの学習や保存は行わない。学習結果の供給は依存先の作業とする"]
} */
class PuctStrategy final : public TreeSearchStrategy {
public:
    /* {
      "責務": {"PuctStrategy": "探索係数とprior関数を指定してPUCT戦略を作る"},
      "処理": [
        "探索係数が有限かつ0以上であることを検証する",
        "prior関数が空でないことを検証する"
      ],
      "引数": {
        "exploration": "探索係数C（0以上の有限値）",
        "prior_function": "候補辺の事前確率を返す関数"
      },
      "副作用": {"prior_function_": "関数を保持する"},
      "エラー": {
        "std::invalid_argument": "探索係数が不正、またはprior関数が空"
      }
    } */
    PuctStrategy(double exploration, TreePriorFunction prior_function);

    /* {
      "責務": {"id": "PUCT戦略の識別子を返す"},
      "戻り値": {"id": "kadoka.tree_search.puct.v1"}
    } */
    [[nodiscard]] std::string_view id() const noexcept override;

    /* {
      "責務": {"score_edges": "PUCTのスコアを候補辺ごとに計算する"},
      "処理": [
        "親ノードと候補辺を検証する",
        "priorを取得して検証し、合計を求める",
        "priorを正規化して探索項を計算する"
      ],
      "引数": {
        "parent": "候補辺の親となるノード（訪問数Nを使う）",
        "candidates": "スコアを付ける候補辺"
      },
      "戻り値": {"scores": "候補と同じ順序のPUCTスコア一覧"},
      "エラー": {
        "std::invalid_argument": "親・候補の値が不正、priorが負・非有限、またはprior合計が正でない",
        "std::overflow_error": "スコアが有限値にならない"
      }
    } */
    [[nodiscard]] std::vector<TreeSearchScore> score_edges(
        const PureTreeNode& parent,
        std::span<const PureTreeEdge> candidates
    ) const override;

private:
    // 探索係数C。コンストラクタで有限かつ0以上を確認済み
    double exploration_;
    // 候補辺ごとの事前確率を返す関数。コンストラクタで空でないことを確認済み
    TreePriorFunction prior_function_;
};

} // namespace kadoka::shogi::tree
