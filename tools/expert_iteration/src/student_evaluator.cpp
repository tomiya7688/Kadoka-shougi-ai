#include "kadoka/expert_iteration/student_evaluator.hpp"

#include "kadoka/alpha_beta/evaluation_terms.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cmath>

namespace kadoka::expert_iteration {

/*
{
  "責務": "読み込み済みの Student を受けて評価関数を作る",
  "引数": {"net": "読み込み済みの Student", "scale": "価値の尺度（cp）"},
  "戻り値": "なし"
}
*/
StudentEvaluator::StudentEvaluator(std::shared_ptr<const PolicyValueNet> net, int scale, bool include_material)
    : net_(std::move(net)), base_(kadoka::alpha_beta::make_evaluator_from_spec(kadoka::alpha_beta::kDefaultEvalSpec)),
      scale_(scale), include_material_(include_material) {}

/*
{
  "責務": "局面を手番側の視点の整数スコアにする（駒の評価に Student の価値×尺度を足す）",
  "処理": ["1: 駒の評価を求める", "2: 特徴量から価値を求め、尺度を掛けて整数にして足す"],
  "引数": {"position": "評価する局面"},
  "戻り値": "手番側の視点のスコア"
}
*/
int StudentEvaluator::evaluate(const kadoka::shogi::Position& position) const {
    std::vector<float> logits;
    float value = 0.0f;
    net_->forward(position_features(position), logits, value);
    const int material = include_material_ ? base_->evaluate(position) : 0;
    return material + static_cast<int>(std::lround(static_cast<double>(value) * scale_));
}

/*
{
  "責務": "Student の方策で上位の着手先に入る根の合法手の方策インデックスを求める（根の探索延長に使う）",
  "処理": ["1: 無効な net なら空を返す", "2: 合法手ごとの方策インデックスを集める", "3: 方策の logit が大きい順に k 個のインデックスを取る"],
  "引数": {"net": "Student", "position": "根の局面", "k": "取る個数（仮の値 3、Issue #313）"},
  "戻り値": "上位 k 個の方策インデックスの集合"
}
*/
std::set<int> top_root_policy_indices(const PolicyValueNet& net, const kadoka::shogi::Position& position, int k) {
    std::set<int> top;
    if (!net.loaded() || k <= 0)
        return top;
    std::vector<float> logits;
    float value = 0.0f;
    net.forward(position_features(position), logits, value);
    std::set<int> legal_indices;
    for (const kadoka::shogi::Move& move : kadoka::shogi::generate_legal_moves(position)) {
        const int index = policy_index_of(position, move.to);
        if (index >= 0 && static_cast<std::size_t>(index) < logits.size())
            legal_indices.insert(index);
    }
    std::vector<int> order(legal_indices.begin(), legal_indices.end());
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        return logits[static_cast<std::size_t>(a)] > logits[static_cast<std::size_t>(b)];
    });
    for (std::size_t i = 0; i < order.size() && i < static_cast<std::size_t>(k); ++i)
        top.insert(order[i]);
    return top;
}

} // namespace kadoka::expert_iteration
