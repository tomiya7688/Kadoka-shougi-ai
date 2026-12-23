#include "kadoka/expert_iteration/expert_iteration.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace kadoka::expert_iteration;

/*
{
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": [
    "1: 条件が偽なら例外を送出する"
  ],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": "なし",
  "エラー": "期待条件が偽ならstd::runtime_error",
  "副作用": "なし"
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": "near: 2つの浮動小数が許容誤差内で等しいかを判定する",
  "処理": [
    "1: 差の絶対値を許容誤差と比べる"
  ],
  "引数": {
    "a": "比較値",
    "b": "比較値",
    "tolerance": "許容誤差"
  },
  "戻り値": "許容誤差内ならtrue",
  "エラー": "なし",
  "副作用": "なし"
}
*/
bool near(const double a, const double b, const double tolerance = 1e-9) {
    return std::abs(a - b) <= tolerance;
}

/*
{
  "責務": "observation: テスト用の教師観測を作る",
  "処理": [
    "1: 局面・手・訪問数・信頼度から観測を組み立てる"
  ],
  "引数": {
    "key": "局面識別子",
    "visits": "指し手と訪問数の組",
    "confidence": "信頼度"
  },
  "戻り値": "教師観測",
  "エラー": "なし",
  "副作用": "なし"
}
*/
TeacherObservation observation(const std::string& key, const std::vector<TeacherVisit>& visits,
                               const double confidence = 1.0) {
    TeacherObservation result;
    result.position_key = key;
    result.visits = visits;
    result.confidence = confidence;
    return result;
}

/*
{
  "責務": "test_build_teacher_targets: 訪問数の比率・合算・信頼度除外・最低訪問数・並び順を検証する",
  "処理": [
    "1: 単一局面の訪問数比率が確率になることを確認する",
    "2: 同一局面の観測が合算されることを確認する",
    "3: 信頼度が閾値未満の観測が除かれることを確認する",
    "4: 最低訪問数未満の局面が除かれることを確認する",
    "5: 出力が局面と指し手の昇順になることを確認する"
  ],
  "引数": {},
  "戻り値": "なし",
  "エラー": "条件違反はstd::runtime_error",
  "副作用": "なし"
}
*/
void test_build_teacher_targets() {
    const std::vector<TeacherObservation> observations = {
        observation("b", {{"7g7f", 30}, {"2g2f", 10}}),
        observation("a", {{"2g2f", 6}, {"7g7f", 2}}),
        observation("a", {{"2g2f", 2}}),
        observation("c", {{"1a1b", 50}}, 0.1),
        observation("d", {{"3c3d", 1}}),
    };
    TeacherTargetPolicy policy;
    policy.min_confidence = 0.5;
    policy.min_total_visits = 2;

    const auto targets = build_teacher_targets(observations, policy);
    // c は信頼度0.1で除外され、d は訪問数1で除外される。
    require(targets.size() == 2, "expected two positions after filtering");
    require(targets[0].position_key == "a" && targets[1].position_key == "b", "positions must be sorted");

    // a: 2g2f=8, 7g7f=2 を温度1で比率化する。
    const auto& a = targets[0];
    require(a.moves == std::vector<std::string>({"2g2f", "7g7f"}), "moves must be sorted in a");
    require(near(a.probabilities[0], 0.8) && near(a.probabilities[1], 0.2), "temperature 1 must give visit ratio");
    require(near(a.weight, 10.0), "weight must be the sum of weighted visits in a");

    // b: 7g7f=30, 2g2f=10 -> 0.75 / 0.25
    const auto& b = targets[1];
    require(b.moves == std::vector<std::string>({"2g2f", "7g7f"}), "moves must be sorted in b");
    require(near(b.probabilities[0], 0.25) && near(b.probabilities[1], 0.75), "b ratio mismatch");

    for (const auto& target : targets) {
        double sum = 0.0;
        for (const double p : target.probabilities)
            sum += p;
        require(near(sum, 1.0), "probabilities must sum to 1");
    }
}

/*
{
  "責務": "test_temperature_and_zero_visits: 温度による鋭さの変化と0訪問手の除外を検証する",
  "処理": [
    "1: 温度を下げると最善手の確率が増えることを確認する",
    "2: 0訪問の手が分布に含まれないことを確認する",
    "3: 信頼度0の観測だけの局面が除かれることを確認する"
  ],
  "引数": {},
  "戻り値": "なし",
  "エラー": "条件違反はstd::runtime_error",
  "副作用": "なし"
}
*/
void test_temperature_and_zero_visits() {
    const std::vector<TeacherObservation> observations = {
        observation("p", {{"best", 9}, {"other", 1}, {"never", 0}}),
        observation("q", {{"x", 5}}, 0.0),
    };
    TeacherTargetPolicy hot;
    hot.temperature = 1.0;
    TeacherTargetPolicy cold;
    cold.temperature = 0.5;
    const auto warm = build_teacher_targets(observations, hot);
    const auto sharp = build_teacher_targets(observations, cold);
    require(warm.size() == 1 && sharp.size() == 1, "q must be dropped by zero confidence");
    require(warm[0].moves.size() == 2, "zero-visit move must not appear");
    // 温度0.5では 9^2 : 1^2 = 81 : 1 になる。
    require(near(sharp[0].probabilities[0], 81.0 / 82.0), "low temperature must sharpen the distribution");
    require(sharp[0].probabilities[0] > warm[0].probabilities[0], "sharper temperature must raise the best move");
}

/*
{
  "責務": "test_invalid_inputs: 不正な観測と方針がstd::invalid_argumentになることを検証する",
  "処理": [
    "1: 空の局面識別子・空の指し手・範囲外の信頼度・不正な温度を拒否する"
  ],
  "引数": {},
  "戻り値": "なし",
  "エラー": "条件違反はstd::runtime_error",
  "副作用": "なし"
}
*/
void test_invalid_inputs() {
    bool rejected = false;
    try {
        static_cast<void>(build_teacher_targets(std::vector<TeacherObservation>{observation("", {{"m", 1}})}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "empty position key must be rejected");

    rejected = false;
    try {
        static_cast<void>(build_teacher_targets(std::vector<TeacherObservation>{observation("k", {{"", 1}})}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "empty move must be rejected");

    rejected = false;
    try {
        static_cast<void>(build_teacher_targets(std::vector<TeacherObservation>{observation("k", {{"m", 1}}, 1.5)}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "confidence above 1 must be rejected");

    rejected = false;
    TeacherTargetPolicy zero_temperature;
    zero_temperature.temperature = 0.0;
    try {
        static_cast<void>(
            build_teacher_targets(std::vector<TeacherObservation>{observation("k", {{"m", 1}})}, zero_temperature));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "temperature 0 must be rejected");
}

/*
{
  "責務": "test_distillation_loss: 交差エントロピーと勾配が手計算・数値微分と一致することを検証する",
  "処理": [
    "1: logits=0の一様分布と教師分布の交差エントロピーがlog(2)になることを確認する",
    "2: 勾配の総和が0になることを確認する",
    "3: 数値微分と解析勾配が一致することを確認する"
  ],
  "引数": {},
  "戻り値": "なし",
  "エラー": "条件違反はstd::runtime_error",
  "副作用": "なし"
}
*/
void test_distillation_loss() {
    const std::vector<double> logits = {0.0, 0.0};
    const std::vector<double> teacher = {0.8, 0.2};
    const auto uniform = distill_policy_loss(logits, teacher);
    // 一様分布の交差エントロピーは log 2 になる。
    require(near(uniform.loss, std::log(2.0)), "uniform student loss must be log 2");
    require(near(uniform.gradient[0] + uniform.gradient[1], 0.0), "gradient must sum to zero");
    require(near(uniform.gradient[0], 0.5 - 0.8) && near(uniform.gradient[1], 0.5 - 0.2), "gradient must be p - t");

    const std::vector<double> z = {0.3, -1.2, 2.0};
    const std::vector<double> t = {0.1, 0.6, 0.3};
    const auto analytic = distill_policy_loss(z, t);
    const double eps = 1e-6;
    for (std::size_t i = 0; i < z.size(); ++i) {
        auto plus = z;
        auto minus = z;
        plus[i] += eps;
        minus[i] -= eps;
        const double numeric = (distill_policy_loss(plus, t).loss - distill_policy_loss(minus, t).loss) / (2.0 * eps);
        require(near(numeric, analytic.gradient[i], 1e-6), "analytic gradient must match finite difference");
    }

    // 巨大なlogitsでもオーバーフローせず有限の損失になる。
    const std::vector<double> huge = {1000.0, -1000.0};
    const auto stable = distill_policy_loss(huge, teacher);
    require(std::isfinite(stable.loss), "large logits must stay finite");
}

/*
{
  "責務": "test_distillation_inputs_and_agreement: 不正入力の拒否・最善手一致・重み付き集計を検証する",
  "処理": [
    "1: 長さ不一致と合計が1でない教師分布を拒否する",
    "2: 最善手の一致・不一致を判定する",
    "3: 重みつき平均と一致率を確認する"
  ],
  "引数": {},
  "戻り値": "なし",
  "エラー": "条件違反はstd::runtime_error",
  "副作用": "なし"
}
*/
void test_distillation_inputs_and_agreement() {
    bool rejected = false;
    try {
        static_cast<void>(distill_policy_loss(std::vector<double>{0.0}, std::vector<double>{0.5, 0.5}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "size mismatch must be rejected");

    rejected = false;
    try {
        static_cast<void>(distill_policy_loss(std::vector<double>{0.0, 0.0}, std::vector<double>{0.5, 0.6}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "teacher probabilities not summing to 1 must be rejected");

    require(top1_agrees(std::vector<double>{0.1, 2.0, 0.3}, std::vector<double>{0.2, 0.7, 0.1}),
            "best moves at index 1 must agree");
    require(!top1_agrees(std::vector<double>{2.0, 0.1}, std::vector<double>{0.2, 0.8}),
            "different best moves must not agree");

    const std::vector<DistillationExample> examples = {
        {{0.0, 0.0}, {0.4, 0.6}, 1.0},
        {{2.0, 0.0}, {0.9, 0.1}, 3.0},
    };
    const auto summary = summarize_distillation(examples);
    require(near(summary.total_weight, 4.0), "total weight must be the sum of weights");
    // 1つ目は不一致、2つ目は一致。重み3/4で一致する。
    require(near(summary.top1_agreement, 0.75), "agreement must be weighted");
    const double expected_loss =
        (1.0 * std::log(2.0) +
         3.0 * distill_policy_loss(examples[1].student_logits, examples[1].teacher_probabilities).loss) /
        4.0;
    require(near(summary.mean_loss, expected_loss), "mean loss must be weighted");

    const auto empty = summarize_distillation(std::span<const DistillationExample>{});
    require(near(empty.mean_loss, 0.0) && near(empty.top1_agreement, 0.0) && near(empty.total_weight, 0.0),
            "empty batch must summarize to zeros");
}

/*
{
  "責務": "test_cycle_control: 停止条件と停滞判定の遷移を検証する",
  "処理": [
    "1: 最大循環数で停止することを確認する",
    "2: 目標一致率に達すると停止することを確認する",
    "3: 改善が無い循環が忍耐値に達すると停止することを確認する",
    "4: 新規教師が最低数未満の循環は停滞とみなすことを確認する"
  ],
  "引数": {},
  "戻り値": "なし",
  "エラー": "条件違反はstd::runtime_error",
  "副作用": "なし"
}
*/
void test_cycle_control() {
    CycleConfig config;
    config.max_rounds = 2;
    config.agreement_goal = 0.9;
    config.patience = 2;
    config.min_new_targets = 1;
    config.min_agreement_gain = 0.01;

    CycleState state;
    require(decide_next_action(state, config) == CycleAction::continue_round, "fresh state must continue");

    state = record_round(state, RoundReport{5, 0.5}, config);
    require(state.completed_rounds == 1 && state.stalled_rounds == 0, "first improving round must not stall");
    require(decide_next_action(state, config) == CycleAction::continue_round, "one round must continue");

    // 改善が gain 未満の循環は停滞になる。
    state = record_round(state, RoundReport{5, 0.505}, config);
    require(state.stalled_rounds == 1, "small gain must count as stalled");
    require(state.best_agreement && near(*state.best_agreement, 0.505), "best must track the max agreement");
    require(decide_next_action(state, config) == CycleAction::stop_max_rounds,
            "max rounds must stop after the second round");

    CycleConfig patient = config;
    patient.max_rounds = 10;
    patient.patience = 2;
    state = record_round(state, RoundReport{0, 0.1}, patient);
    require(state.stalled_rounds == 2, "no new targets must count as stalled");
    require(decide_next_action(state, patient) == CycleAction::stop_stalled, "patience must stop the cycle");

    CycleState reached;
    reached.best_agreement = 0.95;
    require(decide_next_action(reached, config) == CycleAction::stop_goal_reached,
            "agreement at goal must stop the cycle");

    bool rejected = false;
    CycleConfig broken = config;
    broken.patience = 0;
    try {
        static_cast<void>(decide_next_action(CycleState{}, broken));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "patience 0 must be rejected");
}

/*
{
  "責務": "MockSource: テスト用の教師データ口。循環ごとに用意した観測を返し、呼ばれた回数を記録する",
  "フィールド": {
    "batches": "循環ごとの観測一覧",
    "calls": "collectが呼ばれた回数"
  }
}
*/
class MockSource final : public TeacherDataSource {
  public:
    explicit MockSource(std::vector<std::vector<TeacherObservation>> batches) : batches_(std::move(batches)) {}

    [[nodiscard]] std::vector<TeacherObservation> collect(const CycleState& /*state*/) override {
        ++calls;
        if (batches_.empty())
            return {};
        auto batch = batches_.front();
        batches_.erase(batches_.begin());
        return batch;
    }

    std::size_t calls = 0;

  private:
    std::vector<std::vector<TeacherObservation>> batches_;
};

/*
{
  "責務": "MockTrainer: テスト用の学習口。与えられた一致率を順に返し、受け取った教師局面数を記録する",
  "フィールド": {
    "agreements": "循環ごとに返す一致率",
    "received_targets": "循環ごとに受け取った教師局面数"
  }
}
*/
class MockTrainer final : public StudentTrainer {
  public:
    explicit MockTrainer(std::vector<double> agreements) : agreements_(std::move(agreements)) {}

    [[nodiscard]] double train_and_evaluate(std::span<const SoftTarget> targets, const CycleState& /*state*/) override {
        received_targets.push_back(targets.size());
        const double value = agreements_.at(next_);
        ++next_;
        return value;
    }

    std::vector<std::size_t> received_targets;

  private:
    std::vector<double> agreements_;
    std::size_t next_ = 0;
};

/*
{
  "責務": "test_run_expert_iteration: 循環の駆動が教師集計を経由し、停止理由と記録を返すことを検証する",
  "処理": [
    "1: 目標一致率に達するまで循環し、教師局面数が渡されることを確認する",
    "2: 最大循環数で停止することを確認する",
    "3: 不正な設定を拒否することを確認する"
  ],
  "引数": {},
  "戻り値": "なし",
  "エラー": "条件違反はstd::runtime_error",
  "副作用": "なし"
}
*/
void test_run_expert_iteration() {
    const auto one_position = std::vector<TeacherObservation>{observation("p", {{"m", 4}})};
    CycleConfig config;
    config.max_rounds = 5;
    config.agreement_goal = 0.8;
    config.patience = 3;
    config.min_agreement_gain = 0.0;

    MockSource source({one_position, one_position, one_position});
    MockTrainer trainer({0.3, 0.6, 0.85});
    const auto result = run_expert_iteration(source, trainer, config);
    require(result.stop_reason == CycleAction::stop_goal_reached, "run must stop at the goal");
    require(result.rounds.size() == 3 && source.calls == 3, "run must collect once per round");
    require(trainer.received_targets == std::vector<std::size_t>({1, 1, 1}), "trainer must receive soft targets");
    require(result.final_state.completed_rounds == 3, "final state must count rounds");

    MockSource capped({one_position, one_position});
    MockTrainer slow({0.1, 0.2});
    CycleConfig short_config = config;
    short_config.max_rounds = 2;
    const auto capped_result = run_expert_iteration(capped, slow, short_config);
    require(capped_result.stop_reason == CycleAction::stop_max_rounds, "run must stop at the round cap");

    bool rejected = false;
    CycleConfig broken = config;
    broken.max_rounds = 0;
    MockSource unused({});
    MockTrainer unused_trainer({});
    try {
        static_cast<void>(run_expert_iteration(unused, unused_trainer, broken));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "max_rounds 0 must be rejected before any round");
    require(unused.calls == 0, "rejected config must not call the source");
}

} // namespace

int main() {
    try {
        test_build_teacher_targets();
        test_temperature_and_zero_visits();
        test_invalid_inputs();
        test_distillation_loss();
        test_distillation_inputs_and_agreement();
        test_cycle_control();
        test_run_expert_iteration();
    } catch (const std::exception& error) {
        std::cerr << "expert_iteration_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "expert_iteration_test passed\n";
    return 0;
}
