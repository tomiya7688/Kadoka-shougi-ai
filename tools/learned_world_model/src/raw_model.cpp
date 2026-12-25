#include "kadoka/learned_world_model/raw_model.hpp"

#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::learned_world_model {

namespace {

// {
//   責務: [require_finite: 値の列がすべて有限であることを検証する],
//   処理: [1: 各要素が有限かを調べる] [2: 非有限が1つでもあれば例外を送出する],
//   引数: [values: 検証する値の列] [name: 失敗時に表示する名前],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [非有限値があれば invalid_argument]
// }
void require_finite(std::span<const double> values, const std::string& name) {
    for (const double v : values) {
        if (!std::isfinite(v))
            throw std::invalid_argument(name + " contains a non-finite value");
    }
}

// {
//   責務: [require_size: 長さが期待値と一致することを検証する],
//   処理: [1: 長さを比べる] [2: 不一致なら例外を送出する],
//   引数: [actual: 実際の長さ] [expected: 期待する長さ] [name: 失敗時に表示する名前],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [長さが不一致なら invalid_argument]
// }
void require_size(std::size_t actual, std::size_t expected, const std::string& name) {
    if (actual != expected)
        throw std::invalid_argument(name + " size mismatch");
}

// {
//   責務: [validate_output: prediction の出力の長さと有限性を検証する],
//   処理: [1: policy の長さを検証する] [2: policy と value の有限性を検証する],
//   引数: [output: 検証する出力] [policy_size: 期待する policy の長さ],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [長さ不一致または非有限値は invalid_argument]
// }
void validate_output(const PredictionOutput& output, std::size_t policy_size) {
    require_size(output.policy_logits.size(), policy_size, "policy_logits");
    require_finite(output.policy_logits, "policy_logits");
    if (!std::isfinite(output.value))
        throw std::invalid_argument("value is non-finite");
}

} // namespace

// {
//   責務: [RawModel: 3部分と形状を結び付ける],
//   処理: [1: 空の部品を拒否する] [2: 形状の値が0の項目を拒否する],
//   引数: [shape: 次元の定義] [representation: 観測の符号化] [dynamics: 潜在状態の遷移] [prediction: policy と value の予測],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [部品が空、または形状に0の項目があれば invalid_argument]
// }
RawModel::RawModel(RawModelShape shape, std::shared_ptr<const RepresentationModel> representation,
                   std::shared_ptr<const DynamicsModel> dynamics, std::shared_ptr<const PredictionModel> prediction)
    : shape_(shape), representation_(std::move(representation)), dynamics_(std::move(dynamics)),
      prediction_(std::move(prediction)) {
    if (!representation_ || !dynamics_ || !prediction_)
        throw std::invalid_argument("RawModel requires representation, dynamics and prediction");
    if (shape_.observation_dim == 0 || shape_.latent_dim == 0 || shape_.action_count == 0 || shape_.policy_size == 0)
        throw std::invalid_argument("RawModelShape items must be positive");
}

// {
//   責務: [shape: 次元の定義を返す],
//   引数: [なし],
//   戻り値: [shape: 形状],
//   副作用: [なし],
//   エラー: [なし]
// }
const RawModelShape& RawModel::shape() const noexcept {
    return shape_;
}

// {
//   責務: [initial_inference: 観測から潜在状態を作り、policy と value を予測する],
//   処理: [1: 観測の長さを検証する] [2: representation で潜在状態を作る] [3: 潜在状態の長さと有限性を検証する] [4: prediction で出力を作り検証する],
//   引数: [observation: 観測（長さは observation_dim）],
//   戻り値: [output: 初期の潜在状態と、その policy と value],
//   副作用: [なし],
//   エラー: [観測の長さ不一致、出力の長さ不一致、非有限値は invalid_argument]
// }
RawModel::InitialOutput RawModel::initial_inference(std::span<const double> observation) const {
    require_size(observation.size(), shape_.observation_dim, "observation");
    require_finite(observation, "observation");

    Latent latent = representation_->encode(observation);
    require_size(latent.size(), shape_.latent_dim, "latent");
    require_finite(latent, "latent");

    PredictionOutput output = prediction_->predict(latent);
    validate_output(output, shape_.policy_size);
    return {std::move(output), std::move(latent)};
}

// {
//   責務: [recurrent_inference: 潜在状態と行動から次の状態を作り、reward・policy・value を予測する],
//   処理: [1: 潜在状態の長さと行動の範囲を検証する] [2: dynamics で次の潜在状態と reward を作り検証する] [3: prediction で policy と value を作り検証する],
//   引数: [latent: 現在の潜在状態] [action: 行動の添字（0 以上 action_count 未満）],
//   戻り値: [output: 次の潜在状態、reward、policy、value],
//   副作用: [なし],
//   エラー: [潜在状態の長さ不一致、行動の範囲外、出力の不正は invalid_argument]
// }
RawModel::RecurrentOutput RawModel::recurrent_inference(std::span<const double> latent, std::size_t action) const {
    require_size(latent.size(), shape_.latent_dim, "latent");
    require_finite(latent, "latent");
    if (action >= shape_.action_count)
        throw std::invalid_argument("action is out of range");

    DynamicsOutput next = dynamics_->step(latent, action);
    require_size(next.next_latent.size(), shape_.latent_dim, "next_latent");
    require_finite(next.next_latent, "next_latent");
    if (!std::isfinite(next.reward))
        throw std::invalid_argument("reward is non-finite");

    PredictionOutput prediction = prediction_->predict(next.next_latent);
    validate_output(prediction, shape_.policy_size);

    RecurrentOutput output;
    output.next_latent = std::move(next.next_latent);
    output.reward = next.reward;
    output.prediction = std::move(prediction);
    return output;
}

} // namespace kadoka::learned_world_model
