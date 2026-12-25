#include "kadoka/learned_world_model/raw_model.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::learned_world_model::DynamicsModel;
using kadoka::learned_world_model::DynamicsOutput;
using kadoka::learned_world_model::Latent;
using kadoka::learned_world_model::PredictionModel;
using kadoka::learned_world_model::PredictionOutput;
using kadoka::learned_world_model::RawModel;
using kadoka::learned_world_model::RawModelShape;
using kadoka::learned_world_model::RepresentationModel;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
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
//   責務: [requires_throw: 関数が invalid_argument を送出することを確かめる],
//   処理: [1: 関数を実行する] [2: invalid_argument なら成功とする] [3: それ以外は失敗とする],
//   引数: [fn: 実行する関数] [message: 失敗理由],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [例外が出ない、または別の例外なら runtime_error]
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
//   責務: [FakeRepresentation: 観測の先頭 latent_dim 個をそのまま潜在状態にする試験用の部品],
//   フィールド: [latent_dim: 出力する潜在状態の長さ] [broken: true なら長さの違う潜在状態を返す]
// }
class FakeRepresentation final : public RepresentationModel {
  public:
    // {
    //   責務: [FakeRepresentation: 試験用の符号化部品を作る],
    //   引数: [latent_dim: 潜在状態の長さ] [broken: 不正な長さを返すか],
    //   戻り値: [なし],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    FakeRepresentation(std::size_t latent_dim, bool broken) : latent_dim_(latent_dim), broken_(broken) {}

    // {
    //   責務: [encode: 観測の先頭から潜在状態を作る],
    //   処理: [1: 先頭 latent_dim 個を取り出す] [2: broken なら末尾に余分な値を足す],
    //   引数: [observation: 観測],
    //   戻り値: [latent: 潜在状態],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] Latent encode(std::span<const double> observation) const override {
        Latent latent(observation.begin(), observation.begin() + static_cast<std::ptrdiff_t>(latent_dim_));
        if (broken_)
            latent.push_back(0.0);
        return latent;
    }

  private:
    std::size_t latent_dim_;
    bool broken_;
};

// {
//   責務: [FakeDynamics: 行動の添字を潜在状態の各要素に加え、reward に行動の添字を使う試験用の部品],
//   フィールド: [nan_reward: true なら reward に非有限値を返す]
// }
class FakeDynamics final : public DynamicsModel {
  public:
    // {
    //   責務: [FakeDynamics: 試験用の遷移部品を作る],
    //   引数: [nan_reward: reward を非有限にするか],
    //   戻り値: [なし],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    explicit FakeDynamics(bool nan_reward) : nan_reward_(nan_reward) {}

    // {
    //   責務: [step: 潜在状態と行動から次の状態と reward を作る],
    //   処理: [1: 各要素に行動の添字を加える] [2: reward を行動の添字（または非有限値）にする],
    //   引数: [latent: 現在の潜在状態] [action: 行動の添字],
    //   戻り値: [output: 次の潜在状態と reward],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] DynamicsOutput step(std::span<const double> latent, std::size_t action) const override {
        DynamicsOutput out;
        for (const double v : latent)
            out.next_latent.push_back(v + static_cast<double>(action));
        out.reward = nan_reward_ ? std::numeric_limits<double>::quiet_NaN() : static_cast<double>(action);
        return out;
    }

  private:
    bool nan_reward_;
};

// {
//   責務: [FakePrediction: policy の logit に潜在状態をそのまま使い、value に総和を使う試験用の部品],
//   フィールド: [policy_size: policy の長さ]
// }
class FakePrediction final : public PredictionModel {
  public:
    // {
    //   責務: [FakePrediction: 試験用の予測部品を作る],
    //   引数: [policy_size: policy の長さ],
    //   戻り値: [なし],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    explicit FakePrediction(std::size_t policy_size) : policy_size_(policy_size) {}

    // {
    //   責務: [predict: 潜在状態から policy と value を作る],
    //   処理: [1: 先頭 policy_size 個を logit にする] [2: 全要素の和を value にする],
    //   引数: [latent: 潜在状態],
    //   戻り値: [output: policy の logit と value],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] PredictionOutput predict(std::span<const double> latent) const override {
        PredictionOutput out;
        for (std::size_t i = 0; i < policy_size_ && i < latent.size(); ++i)
            out.policy_logits.push_back(latent[i]);
        double sum = 0.0;
        for (const double v : latent)
            sum += v;
        out.value = sum;
        return out;
    }

  private:
    std::size_t policy_size_;
};

// {
//   責務: [make_model: 試験用の3部分を組み合わせて RawModel を作る],
//   処理: [1: 形状を作る] [2: 指定の部品で RawModel を組み立てる],
//   引数: [broken_repr: 符号化が不正な長さを返すか] [nan_reward: reward を非有限にするか],
//   戻り値: [model: 組み立てた RawModel],
//   副作用: [なし],
//   エラー: [形状が不正なら invalid_argument]
// }
RawModel make_model(bool broken_repr = false, bool nan_reward = false) {
    RawModelShape shape;
    shape.observation_dim = 4;
    shape.latent_dim = 3;
    shape.action_count = 2;
    shape.policy_size = 2;
    return RawModel(shape, std::make_shared<FakeRepresentation>(shape.latent_dim, broken_repr),
                    std::make_shared<FakeDynamics>(nan_reward), std::make_shared<FakePrediction>(shape.policy_size));
}

// {
//   責務: [test_initial_inference_composes_three_parts: 初期推論が representation の後に prediction を行うことを確かめる],
//   処理: [1: 観測から初期推論する] [2: policy と value を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_initial_inference_composes_three_parts() {
    const RawModel model = make_model();
    const std::vector<double> observation{1.0, 2.0, 3.0, 4.0};
    const PredictionOutput out = model.initial_inference(observation);
    require(out.policy_logits.size() == 2, "policy size must match policy_size");
    require(out.policy_logits[0] == 1.0 && out.policy_logits[1] == 2.0, "policy must come from latent");
    require(out.value == 6.0, "value must be the sum of latent");
}

// {
//   責務: [test_recurrent_inference_applies_dynamics_then_prediction: 再帰推論が dynamics の後に prediction を行うことを確かめる],
//   処理: [1: 行動1で再帰推論する] [2: 次の潜在状態・reward・policy・value を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_recurrent_inference_applies_dynamics_then_prediction() {
    const RawModel model = make_model();
    const std::vector<double> latent{1.0, 2.0, 3.0};
    const RawModel::RecurrentOutput out = model.recurrent_inference(latent, 1);
    require(out.next_latent.size() == 3, "next latent size must be latent_dim");
    require(out.next_latent[0] == 2.0 && out.next_latent[2] == 4.0, "next latent must add action index");
    require(out.reward == 1.0, "reward must come from dynamics");
    require(out.prediction.value == 9.0, "value must be computed from next latent");
}

// {
//   責務: [test_rejects_invalid_inputs: 入力の長さ・行動の範囲・非有限値を拒否することを確かめる],
//   処理: [1: 観測の長さ不一致を拒否する] [2: 潜在状態の長さ不一致を拒否する] [3: 行動の範囲外を拒否する] [4: 非有限の観測を拒否する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [拒否されなければruntime_error]
// }
void test_rejects_invalid_inputs() {
    const RawModel model = make_model();
    const std::vector<double> short_obs{1.0, 2.0};
    requires_invalid_argument([&] { static_cast<void>(model.initial_inference(short_obs)); },
                              "short observation must be rejected");

    const std::vector<double> bad_latent{1.0, 2.0};
    requires_invalid_argument([&] { static_cast<void>(model.recurrent_inference(bad_latent, 0)); },
                              "wrong latent size must be rejected");

    const std::vector<double> latent{1.0, 2.0, 3.0};
    requires_invalid_argument([&] { static_cast<void>(model.recurrent_inference(latent, 2)); },
                              "action out of range must be rejected");

    const std::vector<double> nan_obs{1.0, std::numeric_limits<double>::quiet_NaN(), 3.0, 4.0};
    requires_invalid_argument([&] { static_cast<void>(model.initial_inference(nan_obs)); },
                              "non-finite observation must be rejected");
}

// {
//   責務: [test_rejects_broken_part_outputs: 部品が不正な出力を返した時に拒否することを確かめる],
//   処理: [1: 潜在状態の長さが違う representation を拒否する] [2: reward が非有限の dynamics を拒否する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [拒否されなければruntime_error]
// }
void test_rejects_broken_part_outputs() {
    const RawModel broken_repr = make_model(true, false);
    const std::vector<double> observation{1.0, 2.0, 3.0, 4.0};
    requires_invalid_argument([&] { static_cast<void>(broken_repr.initial_inference(observation)); },
                              "wrong latent size from representation must be rejected");

    const RawModel nan_reward = make_model(false, true);
    const std::vector<double> latent{1.0, 2.0, 3.0};
    requires_invalid_argument([&] { static_cast<void>(nan_reward.recurrent_inference(latent, 0)); },
                              "non-finite reward must be rejected");
}

// {
//   責務: [test_rejects_bad_construction: 空の部品と0の形状を拒否することを確かめる],
//   処理: [1: 空の部品を拒否する] [2: 形状の0を拒否する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [拒否されなければruntime_error]
// }
void test_rejects_bad_construction() {
    RawModelShape shape;
    shape.observation_dim = 4;
    shape.latent_dim = 3;
    shape.action_count = 2;
    shape.policy_size = 2;
    requires_invalid_argument(
        [&] { RawModel(shape, nullptr, std::make_shared<FakeDynamics>(false), std::make_shared<FakePrediction>(2)); },
        "null representation must be rejected");

    RawModelShape zero = shape;
    zero.latent_dim = 0;
    requires_invalid_argument(
        [&] {
            RawModel(zero, std::make_shared<FakeRepresentation>(3, false), std::make_shared<FakeDynamics>(false),
                     std::make_shared<FakePrediction>(2));
        },
        "zero latent_dim must be rejected");
}

} // namespace

// {
//   責務: [main: Raw Model の合成・検証の試験を順に実行する],
//   処理: [1: 各試験を実行する] [2: 失敗があれば報告して非0を返す],
//   引数: [なし],
//   戻り値: [終了コード: 成功なら0、失敗なら1],
//   副作用: [標準出力と標準エラーへ結果を書く],
//   エラー: [試験の失敗は標準エラーへ報告する]
// }
int main() {
    try {
        test_initial_inference_composes_three_parts();
        test_recurrent_inference_applies_dynamics_then_prediction();
        test_rejects_invalid_inputs();
        test_rejects_broken_part_outputs();
        test_rejects_bad_construction();
    } catch (const std::exception& e) {
        std::cerr << "learned_world_model_test failed: " << e.what() << '\n';
        return 1;
    }
    std::cout << "learned_world_model_test passed\n";
    return 0;
}
