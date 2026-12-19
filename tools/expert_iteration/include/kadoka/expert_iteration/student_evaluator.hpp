#pragma once

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/expert_iteration/student_net.hpp"
#include "kadoka/position.hpp"

#include <memory>
#include <set>
#include <vector>

namespace kadoka::expert_iteration {

/*
{
  "責務": "駒の評価（material と king_safety）に Student の価値を足した、αβ探索の葉の評価を作る",
  "処理": ["1: 既定の駒の評価を求める", "2: 価値（-1から1）に尺度を掛けて整数にし、足す"],
  "フィールド": {"net_": "Student の重み（共有して読むだけ）", "base_": "既定の駒の評価", "scale_": "価値の尺度（cp）"},
  "補足": "Issue #313。駒の評価との併用は設計で決めた方式で、Student だけの評価は駒の情報を落とすため退けた。尺度 1000 cp は仮の値 #313"
}
*/
class StudentEvaluator final : public kadoka::alpha_beta::Evaluator {
  public:
    // {
    //   "責務": "読み込み済みの Student を受けて評価関数を作る",
    //   "引数": {"net": "読み込み済みの Student", "scale": "価値の尺度（cp）"},
    //   "戻り値": "なし"
    // }
    StudentEvaluator(std::shared_ptr<const PolicyValueNet> net, int scale, bool include_material);

    // {
    //   "責務": "局面を手番側の視点の整数スコアにする（駒の評価に Student の価値×尺度を足す）",
    //   "処理": ["1: 駒の評価を求める", "2: 特徴量から価値を求め、尺度を掛けて整数にして足す"],
    //   "引数": {"position": "評価する局面"},
    //   "戻り値": "手番側の視点のスコア"
    // }
    [[nodiscard]] int evaluate(const kadoka::shogi::Position& position) const override;

  private:
    std::shared_ptr<const PolicyValueNet> net_;
    std::shared_ptr<const kadoka::alpha_beta::Evaluator> base_;
    int scale_;
    bool include_material_;
};

/*
{
  "責務": "Student の方策で上位の着手先に入る根の合法手の方策インデックスを求める（根の探索延長に使う）",
  "処理": ["1: 無効な net なら空を返す", "2: 合法手ごとの方策インデックスを集める", "3: 方策の logit が大きい順に k 個のインデックスを取る"],
  "引数": {"net": "Student", "position": "根の局面", "k": "取る個数（仮の値 3、Issue #313）"},
  "戻り値": "上位 k 個の方策インデックスの集合"
}
*/
std::set<int> top_root_policy_indices(const PolicyValueNet& net, const kadoka::shogi::Position& position, int k);

} // namespace kadoka::expert_iteration
