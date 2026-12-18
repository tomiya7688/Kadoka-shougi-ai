#include "kadoka/expert_iteration/student_evaluator.hpp"

#include <cmath>

namespace kadoka::expert_iteration {

/*
{
  "責務": "読み込み済みの Student を受けて評価関数を作る",
  "引数": {"net": "読み込み済みの Student"},
  "戻り値": "なし"
}
*/
StudentEvaluator::StudentEvaluator(std::shared_ptr<const PolicyValueNet> net) : net_(std::move(net)) {}

/*
{
  "責務": "局面を手番側の視点の整数スコアにする（Student の価値を1000倍して丸める）",
  "処理": ["1: 特徴量を作る", "2: 価値を求めて1000倍し、整数にする"],
  "引数": {"position": "評価する局面"},
  "戻り値": "手番側の視点のスコア"
}
*/
int StudentEvaluator::evaluate(const kadoka::shogi::Position& position) const {
    std::vector<float> logits;
    float value = 0.0f;
    net_->forward(position_features(position), logits, value);
    return static_cast<int>(std::lround(static_cast<double>(value) * 1000.0));
}

/*
{
  "責務": "局面の方策 logits を、根の手の並べ替えに使える点数にする",
  "処理": ["1: 無効な net なら空を返す", "2: 特徴量から forward して logits を返す"],
  "引数": {"net": "Student", "position": "根の局面"},
  "戻り値": "方策次元の logits"
}
*/
std::vector<float> root_policy_logits(const PolicyValueNet& net, const kadoka::shogi::Position& position) {
    if (!net.loaded())
        return {};
    std::vector<float> logits;
    float value = 0.0f;
    net.forward(position_features(position), logits, value);
    return logits;
}

} // namespace kadoka::expert_iteration
