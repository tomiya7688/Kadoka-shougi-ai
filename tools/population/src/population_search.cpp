#include "kadoka/population/population_search.hpp"

#include "kadoka/movegen.hpp"

namespace kadoka::population {

/* {
  "責務": "PopulationSearch::PopulationSearch: 重みを検証して探索器を作る",
  "引数": {"weights": "個体数評価の重み"},
  "戻り値": "作った探索器",
  "副作用": "なし",
  "エラー": "重みが範囲外なら std::invalid_argument"
} */
PopulationSearch::PopulationSearch(PopulationWeights weights) : evaluator_(weights) {}

/* {
  "責務": "PopulationSearch::search: 個体数評価を葉に使い、局面の最善手と評価値を求める",
  "処理": ["1: αβ探索に個体数評価関数を渡す", "2: 深さ・ノード数・時間の上限で探索する"],
  "引数": {"position": "探索する局面（変更しない）", "options": "探索の上限（深さ・ノード数・時間）"},
  "戻り値": "最善手・評価値・完了した深さ・ノード数",
  "副作用": "なし",
  "エラー": "探索の上限が不正なら std::invalid_argument"
} */
alpha_beta::SearchResult PopulationSearch::search(const shogi::Position& position,
                                                  const alpha_beta::SearchOptions& options) const {
    const alpha_beta::AlphaBetaSearch searcher(evaluator_);
    return searcher.search(position, options);
}

/* {
  "責務": "PopulationSearch::select_pure_count_greedy: 着手後の個体数の差が最大の合法手を、1手読みで選ぶ（比較の基準）",
  "処理": ["1: 合法手を生成する", "2: 各手の着手後の個体数の差を求める", "3: 差が最大の手を先勝ちで選ぶ"],
  "引数": {"position": "選ぶ局面（変更しない）"},
  "戻り値": "選んだ手と個体数の差。合法手が無ければ手は空",
  "副作用": "なし",
  "エラー": "なし"
} */
GreedyChoice PopulationSearch::select_pure_count_greedy(const shogi::Position& position) const {
    GreedyChoice choice{};
    const shogi::Color mover = position.side_to_move();
    const shogi::Color opponent = shogi::opposite(mover);

    for (const auto& move : shogi::generate_legal_moves(position)) {
        const shogi::Position after = position.after_move(move);
        const int margin = count_side_population(after, mover).total - count_side_population(after, opponent).total;
        if (!choice.move || margin > choice.population_margin) {
            choice.move = move;
            choice.population_margin = margin;
        }
    }
    return choice;
}

} // namespace kadoka::population
