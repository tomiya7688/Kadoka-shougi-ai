#pragma once

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/expert_iteration/student_net.hpp"
#include "kadoka/position.hpp"

#include <memory>
#include <vector>

namespace kadoka::expert_iteration {

/*
{
  "責務": "学習した Student の価値を、αβ探索の葉の評価（手番側の視点の整数）として使う評価関数",
  "処理": ["1: 局面の特徴量を作る", "2: 価値（-1から1）を1000倍して整数にする"],
  "フィールド": {"net_": "Student の重み（共有して読むだけ）"},
  "補足": "Issue #313。価値の目盛りは駒の価値（歩100）と比べられるよう、1000倍とする（仮の値 #313）"
}
*/
class StudentEvaluator final : public kadoka::alpha_beta::Evaluator {
  public:
    // {
    //   "責務": "読み込み済みの Student を受けて評価関数を作る",
    //   "引数": {"net": "読み込み済みの Student"},
    //   "戻り値": "なし"
    // }
    explicit StudentEvaluator(std::shared_ptr<const PolicyValueNet> net);

    // {
    //   "責務": "局面を手番側の視点の整数スコアにする（Student の価値を1000倍して丸める）",
    //   "処理": ["1: 特徴量を作る", "2: 価値を求めて1000倍し、整数にする"],
    //   "引数": {"position": "評価する局面"},
    //   "戻り値": "手番側の視点のスコア"
    // }
    [[nodiscard]] int evaluate(const kadoka::shogi::Position& position) const override;

  private:
    std::shared_ptr<const PolicyValueNet> net_;
};

/*
{
  "責務": "局面の方策 logits を、根の手の並べ替え（root_extension）に使える点数にする",
  "処理": ["1: 特徴量を作って forward する", "2: 方策の logits を返す"],
  "引数": {"net": "Student", "position": "根の局面"},
  "戻り値": "方策次元の logits（net が無効なら空）"
}
*/
std::vector<float> root_policy_logits(const PolicyValueNet& net, const kadoka::shogi::Position& position);

} // namespace kadoka::expert_iteration
