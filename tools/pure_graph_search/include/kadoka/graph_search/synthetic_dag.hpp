#pragma once

/* {
  "責務": "transposition の起きる層状の合成ゲームを提供する。同じ局面へ複数の親から届くため、木版とgraph版の差を測れる",
  "依存": ["kadoka/graph_search/graph_search.hpp"],
  "補足": "将棋・チェス・オセロの代わりに、決定的な擬似乱数で合法手と評価値を決める。実際の局面ではない"
} */

#include "kadoka/graph_search/graph_search.hpp"

#include <cstdint>
#include <vector>

namespace kadoka::graph_search {

/* {
  "責務": "合成ゲームの形と乱数の種を保持する",
  "フィールド": {
    "seed": "擬似乱数の種。同じ種と形からは同じゲームができる",
    "layers": "根から終局までの手数（1以上）",
    "width": "各層の局面数（1以上）",
    "branching": "各局面の合法手数（1以上、width以下）"
  },
  "補足": "既定の形では、同じ局面へ複数の親から届く局面ができることをテストで確かめる"
} */
struct SyntheticDagOptions {
    std::uint64_t seed = 1;
    std::uint32_t layers = 4;
    std::uint32_t width = 4;
    std::uint32_t branching = 3;
};

/* {
  "責務": "層状の合成ゲームを Game として提供する。根は層0、終局は層 layers にある",
  "補足": [
    "局面の識別子は根が0、層 d（1以上）の i 番目が (d-1)*width+i+1",
    "非終局局面の評価値は決定的な擬似乱数で -1 以上 1 以下の値にする（NN評価の代わり）",
    "終局の値も -1 以上 1 以下の連続値（0.001刻み）にし、同点を減らして regret を比べられるようにする"
  ]
} */
class SyntheticLayeredDag final : public Game {
  public:
    /* {
      "責務": "合成ゲームの形を検証して作る",
      "引数": { "options": "合成ゲームの形と種" },
      "副作用": [],
      "エラー": "layers・width が0、または branching が0か width を超える場合は std::invalid_argument"
    } */
    explicit SyntheticLayeredDag(SyntheticDagOptions options);

    /* {
      "責務": "開始局面の識別子を返す",
      "戻り値": "根の識別子（0）",
      "副作用": [],
      "エラー": []
    } */
    StateKey root() const override;

    /* {
      "責務": "局面が終局層にあるかを調べる",
      "引数": { "state": "調べる局面の識別子" },
      "戻り値": "終局層ならtrue",
      "副作用": [],
      "エラー": "存在しない識別子は std::invalid_argument"
    } */
    bool is_terminal(StateKey state) const override;

    /* {
      "責務": "終局局面の勝敗値を擬似乱数で決める",
      "引数": { "state": "終局局面の識別子" },
      "戻り値": "-1 以上 1 以下の値（0.001刻み）",
      "副作用": [],
      "エラー": "存在しない識別子は std::invalid_argument"
    } */
    double terminal_value(StateKey state) const override;

    /* {
      "責務": "局面の次の層への合法手を列挙する。親ごとに子の位置が違い、子が他の親と共有されうる",
      "引数": { "state": "展開する局面の識別子" },
      "戻り値": "合法手の一覧（終局なら空）",
      "処理": [
        "局面の層と位置を求める",
        "終局なら空を返す",
        "擬似乱数で決めた開始位置から branching 個の次層の局面を、番号順に返す"
      ],
      "副作用": [],
      "エラー": "存在しない識別子は std::invalid_argument"
    } */
    std::vector<ChildEdge> children(StateKey state) const override;

    /* {
      "責務": "非終局局面の評価値を擬似乱数で決める（NN評価の代わり）",
      "引数": { "state": "評価する局面の識別子" },
      "戻り値": "-1 以上 1 以下の評価値（0.001刻み）",
      "副作用": [],
      "エラー": "存在しない識別子は std::invalid_argument"
    } */
    double evaluate(StateKey state) const override;

  private:
    /* {
      "責務": "局面の識別子を層と位置に分解する",
      "引数": { "state": "局面の識別子" },
      "戻り値": "層（根は0）と位置",
      "副作用": [],
      "エラー": "範囲外の識別子は std::invalid_argument"
    } */
    void decode(StateKey state, std::uint32_t& depth, std::uint32_t& index) const;

    /* {
      "責務": "層と位置から局面の識別子を作る",
      "引数": { "depth": "層（根は0）", "index": "層内の位置" },
      "戻り値": "局面の識別子",
      "副作用": [],
      "エラー": []
    } */
    StateKey encode(std::uint32_t depth, std::uint32_t index) const;

    SyntheticDagOptions options_;
};

} // namespace kadoka::graph_search
