#pragma once

// {
//   責務: [個体数評価を葉に使うαβ探索（Population Search）と、1手読みの純粋な個体数 greedy（比較の基準）を提供する],
//   依存: [kadoka_shogi_alpha_beta（αβ探索）, kadoka_shogi_population（個体数評価）]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/population/population.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <optional>

namespace kadoka::population {

/* {
  "責務": "GreedyChoice: 1手読みの個体数 greedy が選んだ手と、その時の個体数の差を保持する",
  "フィールド": {
    "move": "選んだ手（合法手が無ければ空）",
    "population_margin": "着手後の手番側と相手側の個体数の差（手番側の視点）"
  },
  "補足": "同点は合法手の生成順で先に出た手を選ぶ（決定的）"
} */
struct GreedyChoice {
    std::optional<shogi::Move> move{};
    int population_margin{0};
};

/* {
  "責務": "PopulationSearch: 個体数評価を葉に使うαβ探索を、重みつきで実行する",
  "処理": ["1: 個体数評価関数を保持する", "2: αβ探索を評価関数つきで実行する"],
  "フィールド": {"evaluator_": "個体数評価関数（探索中は変更しない）"},
  "補足": "詰み・手詰まりは探索が優先的に扱う。評価値は kPopulationScoreLimit 以内なので、勝敗より上に出ない"
} */
class PopulationSearch {
  public:
    /* {
      "責務": "PopulationSearch: 重みを検証して探索器を作る",
      "引数": {"weights": "個体数評価の重み"},
      "戻り値": "作った探索器",
      "副作用": "なし",
      "エラー": "重みが範囲外なら std::invalid_argument"
    } */
    explicit PopulationSearch(PopulationWeights weights = {});

    /* {
      "責務": "search: 個体数評価を葉に使い、局面の最善手と評価値を求める",
      "処理": ["1: αβ探索に個体数評価関数を渡す", "2: 深さ・ノード数・時間の上限で探索する"],
      "引数": {"position": "探索する局面（変更しない）", "options": "探索の上限（深さ・ノード数・時間）"},
      "戻り値": "最善手・評価値・完了した深さ・ノード数",
      "副作用": "なし",
      "エラー": "探索の上限が不正なら std::invalid_argument"
    } */
    [[nodiscard]] alpha_beta::SearchResult search(const shogi::Position& position,
                                                  const alpha_beta::SearchOptions& options) const;

    /* {
      "責務": "select_pure_count_greedy: 着手後の個体数の差が最大の合法手を、1手読みで選ぶ（比較の基準）",
      "処理": ["1: 合法手を生成する", "2: 各手の着手後の個体数の差を求める", "3: 差が最大の手を先勝ちで選ぶ"],
      "引数": {"position": "選ぶ局面（変更しない）"},
      "戻り値": "選んだ手と個体数の差。合法手が無ければ手は空",
      "副作用": "なし",
      "エラー": "なし",
      "補足": "詰みを読まない。比較の基準であり、公式AIの本体には使わない"
    } */
    [[nodiscard]] GreedyChoice select_pure_count_greedy(const shogi::Position& position) const;

    /* {
      "責務": "weights: 探索に使う重みを返す",
      "処理": ["1: 評価関数の重みを返す"],
      "引数": {},
      "戻り値": "重み",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] const PopulationWeights& weights() const noexcept {
        return evaluator_.weights();
    }

  private:
    PopulationEvaluator evaluator_{};
};

} // namespace kadoka::population
