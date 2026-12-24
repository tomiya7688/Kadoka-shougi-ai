#include "kadoka/nfsp/nfsp.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::nfsp::AveragePolicy;
using kadoka::nfsp::BestResponseLearner;
using kadoka::nfsp::NfspAgent;
using kadoka::nfsp::NfspConfig;
using kadoka::nfsp::Policy;
using kadoka::nfsp::ReservoirBuffer;
using kadoka::nfsp::SupervisedSample;
using kadoka::nfsp::Transition;

/*
{
  "責務": { "require": "条件が偽なら検査失敗として例外を投げる" },
  "引数": { "condition": "検査する条件", "message": "失敗時の説明" },
  "戻り値": {}
}
*/
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "require_near": "2つの値が許容差の中で一致することを確かめる" },
  "引数": { "actual": "実際の値", "expected": "期待値", "message": "失敗時の説明" },
  "戻り値": {}
}
*/
void require_near(double actual, double expected, const std::string& message) {
    require(std::fabs(actual - expected) < 1e-9, message);
}

/*
{
  "責務": { "require_throws": "関数が指定した例外型を投げることを確かめる" },
  "引数": { "function": "検査する処理", "message": "失敗時の説明" },
  "戻り値": {}
}
*/
template <class Exception, class Function> void require_throws(Function&& function, const std::string& message) {
    try {
        function();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": { "base_config": "検査に使う標準の設定を返す" },
  "戻り値": { "config": "行動数3、容量8、eta 0.1 の設定" }
}
*/
NfspConfig base_config() {
    NfspConfig config;
    config.action_count = 3;
    config.reservoir_capacity = 8;
    config.anticipatory_eta = 0.1;
    config.learning_rate = 0.5;
    config.discount = 1.0;
    config.epsilon = 0.0;
    config.seed = 7;
    return config;
}

/*
{
  "責務": { "test_config_validation": "範囲外の設定が拒否されることを確かめる" },
  "戻り値": {}
}
*/
void test_config_validation() {
    NfspConfig bad_actions = base_config();
    bad_actions.action_count = 0;
    require_throws<std::invalid_argument>([&] { NfspAgent agent(bad_actions); }, "行動数0が拒否されていません");

    NfspConfig bad_eta = base_config();
    bad_eta.anticipatory_eta = 1.5;
    require_throws<std::invalid_argument>([&] { NfspAgent agent(bad_eta); }, "eta の範囲外が拒否されていません");

    NfspConfig bad_rate = base_config();
    bad_rate.learning_rate = 0.0;
    require_throws<std::invalid_argument>([&] { NfspAgent agent(bad_rate); }, "学習率0が拒否されていません");

    NfspConfig bad_capacity = base_config();
    bad_capacity.reservoir_capacity = 0;
    require_throws<std::invalid_argument>([&] { NfspAgent agent(bad_capacity); }, "容量0が拒否されていません");
}

/*
{
  "責務": { "test_reservoir_keeps_capacity": "reservoir が容量を超えず、総数を数えることを確かめる" },
  "戻り値": {}
}
*/
void test_reservoir_keeps_capacity() {
    ReservoirBuffer buffer(3);
    std::mt19937_64 rng(11);
    for (std::size_t i = 0; i < 10; ++i) {
        buffer.push(SupervisedSample{"s" + std::to_string(i), {0, 1}, 0}, rng);
    }
    require(buffer.samples().size() == 3, "reservoir の保持件数が容量と一致しません");
    require(buffer.seen() == 10, "reservoir の総数が一致しません");
    require_throws<std::invalid_argument>([] { ReservoirBuffer zero(0); }, "容量0が拒否されていません");
}

/*
{
  "責務": { "test_average_policy_frequency": "平均戦略が教師データの頻度と合法行動の正規化どおりになることを確かめる" },
  "戻り値": {}
}
*/
void test_average_policy_frequency() {
    AveragePolicy average(4);
    std::vector<SupervisedSample> samples;
    for (int i = 0; i < 3; ++i) {
        samples.push_back(SupervisedSample{"s", {0, 1, 2}, 0});
    }
    samples.push_back(SupervisedSample{"s", {0, 1, 2}, 1});

    const double mean_nll = average.train(samples);
    const std::vector<double> probs = average.probabilities("s", {0, 1, 2});
    require_near(probs[0], 0.75, "頻度 3/4 の確率が一致しません");
    require_near(probs[1], 0.25, "頻度 1/4 の確率が一致しません");
    require_near(probs[2], 0.0, "出現していない行動の確率が0になりません");

    // 交差エントロピーの平均は、3件の -log(0.75) と 1件の -log(0.25) の平均になる。
    const double expected_nll = (3.0 * -std::log(0.75) + -std::log(0.25)) / 4.0;
    require_near(mean_nll, expected_nll, "教師データの平均負の対数尤度が一致しません");

    // 未学習の局面は合法行動の一様分布になる。
    const std::vector<double> unseen = average.probabilities("unseen", {1, 3});
    require_near(unseen[0], 0.5, "未学習局面の一様分布が一致しません");
    require_near(unseen[1], 0.5, "未学習局面の一様分布が一致しません");

    require_near(average.train({}), 0.0, "空の教師データの損失が0になりません");
}

/*
{
  "責務": { "test_best_response_q_learning": "Q学習の更新が TD 目標へ向かうことを確かめる" },
  "戻り値": {}
}
*/
void test_best_response_q_learning() {
    BestResponseLearner learner(base_config());
    Transition terminal{"s", {0, 1, 2}, 0, 1.0, true, "", {}};
    learner.learn(terminal);
    require_near(learner.q_value("s", 0), 0.5, "終端遷移の Q 更新が一致しません");
    learner.learn(terminal);
    require_near(learner.q_value("s", 0), 0.75, "2回目の Q 更新が一致しません");

    // 非終端では次状態の合法行動の最大 Q を割り引いて加える。
    BestResponseLearner bootstrap(base_config());
    bootstrap.learn(Transition{"next", {2}, 2, 2.0, true, "", {}});
    require_near(bootstrap.q_value("next", 2), 1.0, "次状態の Q 更新が一致しません");
    bootstrap.learn(Transition{"s", {0}, 0, 0.0, false, "next", {2}});
    require_near(bootstrap.q_value("s", 0), 0.5, "非終端遷移のブートストラップが一致しません");

    // 未学習の Q は 0 のままで、greedy は最大の合法行動を選ぶ。
    std::mt19937_64 rng(3);
    require(learner.select_action("s", {1, 2, 0}, rng) == 0, "greedy が最大 Q の行動を選びません");
}

/*
{
  "責務": { "test_invalid_inputs": "不正な合法行動・遷移が拒否されることを確かめる" },
  "戻り値": {}
}
*/
void test_invalid_inputs() {
    BestResponseLearner learner(base_config());
    std::mt19937_64 rng(1);
    require_throws<std::invalid_argument>([&] { learner.select_action("s", {}, rng); },
                                          "空の合法行動が拒否されていません");
    require_throws<std::invalid_argument>([&] { learner.select_action("s", {0, 0}, rng); },
                                          "重複する合法行動が拒否されていません");
    require_throws<std::invalid_argument>([&] { learner.select_action("s", {5}, rng); },
                                          "範囲外の合法行動が拒否されていません");
    require_throws<std::invalid_argument>([&] { learner.learn(Transition{"s", {0, 1}, 2, 0.0, true, "", {}}); },
                                          "合法でない行動の遷移が拒否されていません");
    require_throws<std::invalid_argument>([&] { learner.learn(Transition{"s", {0}, 0, 0.0, false, "t", {}}); },
                                          "非終端で次の合法行動が空の遷移が拒否されていません");

    AveragePolicy average(3);
    require_throws<std::invalid_argument>([&] { average.train({SupervisedSample{"s", {0, 1}, 2}}); },
                                          "教師データの合法でない行動が拒否されていません");
}

/*
{
  "責務": { "test_anticipatory_mixing": "eta が応答方策を選ぶ確率になり、平均戦略の行動は教師データに入らないことを確かめる" },
  "戻り値": {}
}
*/
void test_anticipatory_mixing() {
    NfspConfig always_best = base_config();
    always_best.anticipatory_eta = 1.0;
    NfspAgent best_agent(always_best);
    for (int episode = 0; episode < 5; ++episode) {
        require(best_agent.begin_episode() == Policy::best_response, "eta=1 で応答方策になりません");
        best_agent.act("s", {0, 1, 2});
    }
    require(best_agent.reservoir().seen() == 5, "応答方策の行動が教師データに入っていません");

    NfspConfig never_best = base_config();
    never_best.anticipatory_eta = 0.0;
    NfspAgent average_agent(never_best);
    for (int episode = 0; episode < 5; ++episode) {
        require(average_agent.begin_episode() == Policy::average, "eta=0 で平均戦略になりません");
        average_agent.act("s", {0, 1, 2});
    }
    require(average_agent.reservoir().seen() == 0, "平均戦略の行動が教師データに入っています");

    // eta=0.3 の混合頻度は、十分な回数で 0.3 に近づく。
    NfspConfig mixed = base_config();
    mixed.anticipatory_eta = 0.3;
    NfspAgent mixed_agent(mixed);
    int best_count = 0;
    const int episodes = 20000;
    for (int episode = 0; episode < episodes; ++episode) {
        if (mixed_agent.begin_episode() == Policy::best_response) {
            ++best_count;
        }
    }
    const double frequency = static_cast<double>(best_count) / episodes;
    require(std::fabs(frequency - 0.3) < 0.02, "anticipatory mixing の頻度が eta から外れています");
}

/*
{
  "責務": { "test_agent_train_average": "応答方策の行動から平均戦略を当てはめ、その頻度が反映されることを確かめる" },
  "戻り値": {}
}
*/
void test_agent_train_average() {
    NfspConfig config = base_config();
    config.anticipatory_eta = 1.0;
    config.epsilon = 0.0;
    NfspAgent agent(config);
    agent.begin_episode();
    for (int i = 0; i < 4; ++i) {
        agent.act("root", {0, 1, 2});
    }
    const double mean_nll = agent.train_average_policy();
    require_near(agent.average_policy().probabilities("root", {0, 1, 2})[0], 1.0,
                 "応答方策の行動が平均戦略の頻度に反映されていません");
    require_near(mean_nll, 0.0, "確定した頻度の平均損失が0になりません");
}

/*
{
  "責務": { "test_pure_policy_functions": "混合分布・エントロピー・全変動距離の値と、不正な入力の拒否を確かめる" },
  "戻り値": {}
}
*/
void test_pure_policy_functions() {
    const std::vector<double> best{1.0, 0.0, 0.0};
    const std::vector<double> average{0.0, 0.5, 0.5};
    const std::vector<double> mixed = kadoka::nfsp::mixed_policy(best, average, 0.25);
    require_near(mixed[0], 0.25, "混合分布の応答方策側の確率が eta と一致しません");
    require_near(mixed[1], 0.375, "混合分布の平均戦略側の確率が (1 - eta) と一致しません");
    require_near(mixed[2], 0.375, "混合分布の平均戦略側の確率が (1 - eta) と一致しません");

    require_near(kadoka::nfsp::policy_entropy({1.0, 0.0}), 0.0, "一点集中のエントロピーが0になりません");
    require_near(kadoka::nfsp::policy_entropy({0.5, 0.5}), std::log(2.0),
                 "一様分布のエントロピーが log(2) になりません");

    require_near(kadoka::nfsp::total_variation_distance(best, best), 0.0, "同じ分布の全変動距離が0になりません");
    require_near(kadoka::nfsp::total_variation_distance({1.0, 0.0}, {0.0, 1.0}), 1.0,
                 "素な台の分布の全変動距離が1になりません");

    require_throws<std::invalid_argument>([&] { kadoka::nfsp::mixed_policy(best, {0.5, 0.5}, 0.5); },
                                          "長さの違う分布が拒否されていません");
    require_throws<std::invalid_argument>([&] { kadoka::nfsp::mixed_policy(best, average, 1.5); },
                                          "範囲外の eta が拒否されていません");
    require_throws<std::invalid_argument>([&] { kadoka::nfsp::policy_entropy({0.5, 0.4}); },
                                          "合計が1でない分布が拒否されていません");
    require_throws<std::invalid_argument>([&] { kadoka::nfsp::policy_entropy({}); }, "空の分布が拒否されていません");
    require_throws<std::invalid_argument>([&] { kadoka::nfsp::total_variation_distance({-0.5, 1.5}, {0.5, 0.5}); },
                                          "負の確率が拒否されていません");
}

} /* namespace */

/*
{
  "責務": { "main": "NFSP の検査を順に実行し、失敗があれば非0で終了する" },
  "戻り値": { "exit_code": "全て成功なら0" }
}
*/
int main() {
    try {
        test_config_validation();
        test_reservoir_keeps_capacity();
        test_average_policy_frequency();
        test_best_response_q_learning();
        test_invalid_inputs();
        test_anticipatory_mixing();
        test_agent_train_average();
        test_pure_policy_functions();
    } catch (const std::exception& error) {
        std::cerr << "nfsp_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "nfsp_test passed\n";
    return 0;
}
