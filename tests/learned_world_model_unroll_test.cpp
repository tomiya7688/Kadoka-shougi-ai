#include "kadoka/learned_world_model/unroll.hpp"

#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::learned_world_model;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [requires_invalid_argument: 関数が invalid_argument を送出することを確かめる],
//   引数: [fn: 実行する関数] [message: 失敗理由],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [例外が出なければ runtime_error]
// }
template <typename Fn> void requires_invalid_argument(Fn fn, const std::string& message) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [FakeParts: 潜在状態を数え上げる3部分の試験用実装],
//   補足: [encode は観測の先頭、step は行動を足し、predict は潜在状態を value にする]
// }
class FakeParts final : public RepresentationModel, public DynamicsModel, public PredictionModel {
  public:
    // {
    //   責務: [encode: 観測をそのまま潜在状態にする],
    //   引数: [observation: 観測],
    //   戻り値: [latent: 潜在状態],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] Latent encode(std::span<const double> observation) const override {
        return {observation.begin(), observation.end()};
    }

    // {
    //   責務: [step: 行動を潜在状態に足し、行動を reward にする],
    //   引数: [latent: 潜在状態] [action: 行動],
    //   戻り値: [output: 次の潜在状態と reward],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] DynamicsOutput step(std::span<const double> latent, std::size_t action) const override {
        return {{latent[0] + static_cast<double>(action)}, static_cast<double>(action)};
    }

    // {
    //   責務: [predict: 潜在状態を value にし、一様な logit を返す],
    //   引数: [latent: 潜在状態],
    //   戻り値: [output: policy と value],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] PredictionOutput predict(std::span<const double> latent) const override {
        return {{0.0, 0.0}, latent[0]};
    }
};

const RawModelShape kShape{1, 1, 2, 2};

// {
//   責務: [make_game: 2人が交互に指し、最後の手で勝つ対局を作る],
//   引数: [length: 手数],
//   戻り値: [trajectory: 記録],
//   副作用: [なし],
//   エラー: [なし]
// }
Trajectory make_game(std::size_t length) {
    Trajectory game;
    for (std::size_t i = 0; i < length; ++i)
        game.steps.push_back(
            {{static_cast<double>(i)}, 1, i + 1 == length ? 1.0 : 0.0, static_cast<int>(i % 2), {1, 3}});
    return game;
}

// {
//   責務: [test_targets: 手番視点の value、reward、訪問分布、終局後の段を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_targets() {
    const UnrollSample sample = make_unroll_sample(make_game(3), 1, 3, 0);
    require(sample.observation == std::vector<double>{1.0}, "observation");
    require(sample.actions == std::vector<std::size_t>{1, 1, 0}, "actions");
    require(sample.targets.size() == 4, "target count");
    require(sample.targets[0].value == -1.0 && sample.targets[1].value == 1.0, "value perspective");
    require(sample.targets[1].reward == 0.0 && sample.targets[2].reward == 1.0 && sample.targets[3].reward == 0.0,
            "reward");
    require(sample.targets[0].policy == std::vector<double>{0.25, 0.75}, "policy");
    require(sample.targets[1].has_policy && !sample.targets[2].has_policy, "absorbing mask");
    require(sample.targets[2].value == 0.0 && sample.targets[3].value == 0.0, "absorbing value");

    Trajectory solo = make_game(3);
    for (auto& step : solo.steps) {
        step.to_play = 0;
        step.reward = 2.0;
    }
    require(make_unroll_sample(solo, 0, 0, 0).targets[0].value == 6.0, "single player return");
    requires_invalid_argument([] { (void)make_unroll_sample(make_game(3), 3, 1, 0); }, "bad position");
}

// {
//   責務: [test_replay: 古い対局の破棄、通し番号の対応、不正な記録の拒否を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_replay() {
    ReplayBuffer buffer(kShape, 2);
    buffer.add(make_game(2));
    buffer.add(make_game(3));
    buffer.add(make_game(4));
    require(buffer.game_count() == 2 && buffer.position_count() == 7, "eviction");
    require(buffer.locate(2).game == 0 && buffer.locate(2).position == 2, "locate first");
    require(buffer.locate(3).game == 1 && buffer.locate(3).position == 0, "locate second");
    require(buffer.game(0).steps.size() == 3, "game");
    requires_invalid_argument([&] { (void)buffer.locate(7); }, "locate range");
    requires_invalid_argument([&] { (void)buffer.game(2); }, "game range");
    requires_invalid_argument([&] { buffer.add({}); }, "empty game");
    Trajectory bad = make_game(2);
    bad.steps[1].visit_counts = {0.0, 0.0};
    requires_invalid_argument([&] { buffer.add(bad); }, "zero visits");
    bad = make_game(2);
    bad.steps[0].action = 2;
    requires_invalid_argument([&] { buffer.add(bad); }, "action range");
    require(buffer.position_count() == 7, "rejected games must not be stored");
    requires_invalid_argument([] { ReplayBuffer empty(kShape, 0); }, "zero capacity");
}

// {
//   責務: [test_unroll_and_loss: 潜在状態の引き継ぎと損失値を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
void test_unroll_and_loss() {
    const auto parts = std::make_shared<FakeParts>();
    const RawModel model(kShape, parts, parts, parts);
    const std::vector<double> observation{2.0};
    const std::vector<std::size_t> actions{1, 1};
    const auto predictions = unroll_model(model, observation, actions);
    require(predictions.size() == 3, "prediction count");
    require(predictions[0].prediction.value == 2.0 && predictions[2].prediction.value == 4.0, "latent carried");
    require(predictions[0].reward == 0.0 && predictions[1].reward == 1.0, "predicted reward");

    std::vector<UnrollTarget> targets{
        {2.0, 0.0, {0.5, 0.5}, true}, {3.0, 0.0, {1.0, 0.0}, true}, {4.0, 1.0, {}, false}};
    // 段0は log2。段1は log2 と reward 誤差 1、段2は誤差なし。段1以降は 1/2 倍する
    const double expected = std::log(2.0) + (std::log(2.0) + 1.0) / 2.0;
    require(std::abs(unroll_loss(predictions, targets, LossWeights{}) - expected) < 1e-12, "loss");
    require(unroll_loss(predictions, targets, {0.0, 0.0, 0.0}) == 0.0, "zero weights");
    targets.pop_back();
    requires_invalid_argument([&] { (void)unroll_loss(predictions, targets, LossWeights{}); }, "size mismatch");
}

} // namespace

// {
//   責務: [main: unroll の純粋ロジックの試験を実行する],
//   引数: [なし],
//   戻り値: [code: 成功は0、失敗は1],
//   副作用: [標準出力と標準エラーへ書く],
//   エラー: [なし]
// }
int main() {
    try {
        test_targets();
        test_replay();
        test_unroll_and_loss();
    } catch (const std::exception& e) {
        std::cerr << "learned_world_model_unroll_test failed: " << e.what() << '\n';
        return 1;
    }
    std::cout << "learned_world_model_unroll_test passed\n";
    return 0;
}
