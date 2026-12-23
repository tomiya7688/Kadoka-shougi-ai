#include "kadoka/expert_iteration/expert_iteration.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::expert_iteration::apply_gradient_step;
using kadoka::expert_iteration::softmax;
using kadoka::expert_iteration::student_policy_update;
using kadoka::expert_iteration::visits_to_target;

/*
{
  "責務": { "require": "Releaseでも回帰条件を評価し、失敗理由を報告する" },
  "処理": ["条件が偽なら例外を送出する"],
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": { "なし": "" },
  "副作用": { "なし": "" },
  "エラー": { "runtime_error": "期待条件が偽のとき" },
  "補足": []
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "near": "2つの実数が許容差以内で等しいかを判定する" },
  "処理": ["差の絶対値を許容差と比べる"],
  "引数": { "a": "比較する値", "b": "比較する値", "tolerance": "許容差" },
  "戻り値": { "result": "許容差以内ならtrue" },
  "副作用": { "なし": "" },
  "エラー": { "なし": "" },
  "補足": []
}
*/
bool near(const double a, const double b, const double tolerance) {
    return std::abs(a - b) <= tolerance;
}

/*
{
  "責務": { "test_visits_to_target_normalizes_visits": "温度1で訪問回数の比が目標分布になり、訪問0の子が0になることを確かめる" },
  "処理": ["訪問 [1, 3, 0] から目標分布を作る", "比 0.25, 0.75, 0 を確かめる", "合計1を確かめる"],
  "引数": { "なし": "" },
  "戻り値": { "なし": "" },
  "副作用": { "なし": "" },
  "エラー": { "runtime_error": "不一致のとき" },
  "補足": []
}
*/
void test_visits_to_target_normalizes_visits() {
    const std::vector<std::uint32_t> visits = {1, 3, 0};
    const std::vector<double> target = visits_to_target(visits, 1.0);
    require(target.size() == 3, "target length must match visits");
    require(near(target[0], 0.25, 1e-12), "temperature 1 must give visit ratio");
    require(near(target[1], 0.75, 1e-12), "temperature 1 must give visit ratio");
    require(target[2] == 0.0, "unvisited child must have zero target");
    require(near(target[0] + target[1] + target[2], 1.0, 1e-12), "target must sum to 1");
}

/*
{
  "責務": { "test_visits_to_target_low_temperature_sharpens": "小さい温度では最大訪問の子へ分布が寄ることを確かめる" },
  "処理": ["訪問 [2, 3] を温度0.01で変換する", "最大訪問の子の確率が0.999を超えることを確かめる"],
  "引数": { "なし": "" },
  "戻り値": { "なし": "" },
  "副作用": { "なし": "" },
  "エラー": { "runtime_error": "不一致のとき" },
  "補足": []
}
*/
void test_visits_to_target_low_temperature_sharpens() {
    const std::vector<std::uint32_t> visits = {2, 3};
    const std::vector<double> target = visits_to_target(visits, 0.01);
    require(target[1] > 0.999, "low temperature must concentrate on the most visited child");
}

/*
{
  "責務": { "test_visits_to_target_rejects_invalid_input": "空の訪問、全て0の訪問、不正な温度が拒否されることを確かめる" },
  "処理": ["空を拒否する", "全て0を拒否する", "温度0・負・NaNを拒否する"],
  "引数": { "なし": "" },
  "戻り値": { "なし": "" },
  "副作用": { "なし": "" },
  "エラー": { "runtime_error": "拒否されなかったとき" },
  "補足": []
}
*/
void test_visits_to_target_rejects_invalid_input() {
    const std::vector<std::uint32_t> empty;
    const std::vector<std::uint32_t> all_zero = {0, 0};
    const std::vector<std::uint32_t> some = {1, 2};
    bool rejected = false;
    try {
        (void)visits_to_target(empty, 1.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "empty visits must be rejected");

    rejected = false;
    try {
        (void)visits_to_target(all_zero, 1.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "all-zero visits must be rejected");

    for (const double bad : {0.0, -1.0, std::numeric_limits<double>::quiet_NaN()}) {
        rejected = false;
        try {
            (void)visits_to_target(some, bad);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "non-positive or non-finite temperature must be rejected");
    }
}

/*
{
  "責務": { "test_softmax_is_stable_and_normalized": "大きな値でも溢れず、合計1の分布になることを確かめる" },
  "処理": ["同じ大きさのlogitsで一様分布になることを確かめる", "合計1を確かめる"],
  "引数": { "なし": "" },
  "戻り値": { "なし": "" },
  "副作用": { "なし": "" },
  "エラー": { "runtime_error": "不一致のとき" },
  "補足": []
}
*/
void test_softmax_is_stable_and_normalized() {
    const std::vector<double> logits = {1000.0, 1000.0};
    const std::vector<double> probabilities = softmax(logits);
    require(near(probabilities[0], 0.5, 1e-12), "equal large logits must give uniform distribution");
    require(near(probabilities[0] + probabilities[1], 1.0, 1e-12), "softmax must sum to 1");
}

/*
{
  "責務": { "test_student_update_loss_and_gradient": "一様なlogitsと一点集中の目標で、損失log2と勾配[-0.5, 0.5]になることを確かめる" },
  "処理": ["logits [0,0]、目標 [1,0] で損失と勾配を求める", "損失と勾配の値を確かめる"],
  "引数": { "なし": "" },
  "戻り値": { "なし": "" },
  "副作用": { "なし": "" },
  "エラー": { "runtime_error": "不一致のとき" },
  "補足": []
}
*/
void test_student_update_loss_and_gradient() {
    const std::vector<double> logits = {0.0, 0.0};
    const std::vector<double> target = {1.0, 0.0};
    const auto update = student_policy_update(logits, target);
    require(near(update.loss, std::log(2.0), 1e-12), "loss must be log 2 for uniform student");
    require(update.gradient.size() == 2, "gradient length must match logits");
    require(near(update.gradient[0], -0.5, 1e-12), "gradient must be p - target");
    require(near(update.gradient[1], 0.5, 1e-12), "gradient must be p - target");
}

/*
{
  "責務": { "test_student_update_rejects_invalid_input": "長さ違い、目標の合計ずれ、負の目標、非有限のlogitsが拒否されることを確かめる" },
  "処理": ["長さが違うと拒否する", "合計が1でないと拒否する", "負の目標を拒否する", "非有限のlogitsを拒否する"],
  "引数": { "なし": "" },
  "戻り値": { "なし": "" },
  "副作用": { "なし": "" },
  "エラー": { "runtime_error": "拒否されなかったとき" },
  "補足": []
}
*/
void test_student_update_rejects_invalid_input() {
    const std::vector<std::pair<std::vector<double>, std::vector<double>>> cases = {
        {{0.0, 0.0, 0.0}, {1.0, 0.0}},
        {{0.0, 0.0}, {0.5, 0.4}},
        {{0.0, 0.0}, {1.5, -0.5}},
        {{0.0, std::numeric_limits<double>::infinity()}, {0.5, 0.5}},
    };
    for (const auto& [case_logits, case_target] : cases) {
        bool rejected = false;
        try {
            (void)student_policy_update(case_logits, case_target);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "invalid student input must be rejected");
    }
}

/*
{
  "責務": { "test_apply_gradient_step_moves_against_gradient": "勾配の逆向きに学習率ぶんlogitsが動くことを確かめ、不正な学習率を拒否する" },
  "処理": ["勾配 [-0.5, 0.5]、学習率0.1で更新する", "更新後の値を確かめる", "学習率0を拒否する"],
  "引数": { "なし": "" },
  "戻り値": { "なし": "" },
  "副作用": { "なし": "" },
  "エラー": { "runtime_error": "不一致または拒否されなかったとき" },
  "補足": []
}
*/
void test_apply_gradient_step_moves_against_gradient() {
    const std::vector<double> logits = {0.0, 0.0};
    const std::vector<double> gradient = {-0.5, 0.5};
    const std::vector<double> updated = apply_gradient_step(logits, gradient, 0.1);
    require(near(updated[0], 0.05, 1e-12), "update must subtract learning_rate * gradient");
    require(near(updated[1], -0.05, 1e-12), "update must subtract learning_rate * gradient");

    bool rejected = false;
    try {
        (void)apply_gradient_step(logits, gradient, 0.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "zero learning rate must be rejected");
}

/*
{
  "責務": { "test_repeated_steps_approach_target": "訪問から作った目標へ、勾配更新を繰り返すと生徒の分布が近づくことを確かめる" },
  "処理": ["訪問 [1, 2, 5] から目標を作る", "学習率1.0で2000回更新する", "生徒の分布と目標の差が1e-4以内か確かめる"],
  "引数": { "なし": "" },
  "戻り値": { "なし": "" },
  "副作用": { "なし": "" },
  "エラー": { "runtime_error": "収束しなかったとき" },
  "補足": ["学習本体ではなく、純粋な更新の収束性だけを確かめる"]
}
*/
void test_repeated_steps_approach_target() {
    const std::vector<std::uint32_t> visits = {1, 2, 5};
    const std::vector<double> target = visits_to_target(visits, 1.0);
    std::vector<double> logits = {0.0, 0.0, 0.0};
    for (int step = 0; step < 2000; ++step) {
        const auto update = student_policy_update(logits, target);
        logits = apply_gradient_step(logits, update.gradient, 1.0);
    }
    const std::vector<double> probabilities = softmax(logits);
    for (std::size_t i = 0; i < target.size(); ++i)
        require(near(probabilities[i], target[i], 1e-4), "student must approach the visit target");
}

} // namespace

/*
{
  "責務": { "main": "expert_iteration の純粋部分の検査を順に実行し、失敗を終了コードで返す" },
  "処理": ["各検査を実行する", "失敗があれば終了コード1で終える"],
  "引数": { "なし": "" },
  "戻り値": { "exit_code": "全て通れば0、失敗すれば1" },
  "副作用": { "標準エラー": "失敗理由を出力する" },
  "エラー": { "なし": "例外は捕まえて終了コードへ変換する" },
  "補足": []
}
*/
int main() {
    try {
        test_visits_to_target_normalizes_visits();
        test_visits_to_target_low_temperature_sharpens();
        test_visits_to_target_rejects_invalid_input();
        test_softmax_is_stable_and_normalized();
        test_student_update_loss_and_gradient();
        test_student_update_rejects_invalid_input();
        test_apply_gradient_step_moves_against_gradient();
        test_repeated_steps_approach_target();
    } catch (const std::exception& error) {
        std::cerr << "expert_iteration_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
