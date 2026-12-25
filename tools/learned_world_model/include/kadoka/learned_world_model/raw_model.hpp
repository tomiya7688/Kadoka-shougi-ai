#pragma once

// {
//   責務: [MuZero系の Raw Model（representation / dynamics / prediction）の共通境界と、3部分を合成する処理を提供する。学習と探索は含まない],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace kadoka::learned_world_model {

// {
//   責務: [Latent: 潜在状態の値の列。次元は RawModelShape::latent_dim に一致する],
//   補足: [長さ latent_dim の平らな double の列に決定（Issue #221）。理由は MUZERO_WORLD_MODEL_V1.md]
// }
using Latent = std::vector<double>;

// {
//   責務: [RawModelShape: 3部分の入出力の次元を保持する],
//   フィールド: [observation_dim: 観測（局面の符号化）の次元] [latent_dim: 潜在状態の次元] [action_count: 行動の総数] [policy_size: prediction が返す policy の要素数]
// }
struct RawModelShape {
    std::size_t observation_dim = 0;
    std::size_t latent_dim = 0;
    std::size_t action_count = 0;
    std::size_t policy_size = 0;
};

// {
//   責務: [DynamicsOutput: dynamics の出力（次の潜在状態と即時 reward）を保持する],
//   フィールド: [next_latent: 次の潜在状態] [reward: 即時 reward（有限値）]
// }
struct DynamicsOutput {
    Latent next_latent;
    double reward = 0.0;
};

// {
//   責務: [PredictionOutput: prediction の出力（policy の logit と value）を保持する],
//   フィールド: [policy_logits: 行動ごとの logit] [value: 局面の価値（有限値）]
// }
struct PredictionOutput {
    std::vector<double> policy_logits;
    double value = 0.0;
};

// {
//   責務: [RepresentationModel: 観測から初期の潜在状態を作る共通インターフェース],
//   処理: [1: 観測を受け取る] [2: 潜在状態を返す]
// }
class RepresentationModel {
  public:
    // {
    //   責務: [~RepresentationModel: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~RepresentationModel() = default;

    // {
    //   責務: [encode: 観測から潜在状態を作る],
    //   処理: [1: 観測を符号化する] [2: 潜在状態を返す],
    //   引数: [observation: 観測（長さは observation_dim）],
    //   戻り値: [latent: 潜在状態（長さは latent_dim）],
    //   副作用: [なし],
    //   エラー: [実装側の判断に委ねる。RawModel は戻り値の長さを検証する]
    // }
    [[nodiscard]] virtual Latent encode(std::span<const double> observation) const = 0;
};

// {
//   責務: [DynamicsModel: 潜在状態と行動から次の潜在状態と reward を予測する共通インターフェース],
//   処理: [1: 潜在状態と行動を受け取る] [2: 次の潜在状態と reward を返す]
// }
class DynamicsModel {
  public:
    // {
    //   責務: [~DynamicsModel: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~DynamicsModel() = default;

    // {
    //   責務: [step: 潜在状態と行動から次の状態を予測する],
    //   処理: [1: 潜在状態と行動を受け取る] [2: 次の潜在状態と reward を返す],
    //   引数: [latent: 現在の潜在状態] [action: 行動の添字（0 以上 action_count 未満）],
    //   戻り値: [output: 次の潜在状態と reward],
    //   副作用: [なし],
    //   エラー: [実装側の判断に委ねる。RawModel は戻り値の長さと有限性を検証する]
    // }
    [[nodiscard]] virtual DynamicsOutput step(std::span<const double> latent, std::size_t action) const = 0;
};

// {
//   責務: [PredictionModel: 潜在状態から policy の logit と value を予測する共通インターフェース],
//   処理: [1: 潜在状態を受け取る] [2: policy の logit と value を返す]
// }
class PredictionModel {
  public:
    // {
    //   責務: [~PredictionModel: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~PredictionModel() = default;

    // {
    //   責務: [predict: 潜在状態から policy と value を予測する],
    //   処理: [1: 潜在状態を受け取る] [2: policy の logit と value を返す],
    //   引数: [latent: 潜在状態（長さは latent_dim）],
    //   戻り値: [output: policy の logit と value],
    //   副作用: [なし],
    //   エラー: [実装側の判断に委ねる。RawModel は戻り値の長さと有限性を検証する]
    // }
    [[nodiscard]] virtual PredictionOutput predict(std::span<const double> latent) const = 0;
};

// {
//   責務: [RawModel: 3部分を合成し、入力と出力の次元・有限性を検証して、初期推論と再帰推論を提供する],
//   処理: [1: 3部分と形状を受け取り検証する] [2: 初期推論は representation の後に prediction を行う] [3: 再帰推論は dynamics の後に prediction を行う],
//   フィールド: [shape: 次元の定義] [representation: 観測の符号化] [dynamics: 潜在状態の遷移] [prediction: policy と value の予測]
// }
class RawModel {
  public:
    // {
    //   責務: [RawModel: 3部分と形状を結び付ける],
    //   処理: [1: 空の部品を拒否する] [2: 形状の値が0の項目を拒否する],
    //   引数: [shape: 次元の定義] [representation: 観測の符号化] [dynamics: 潜在状態の遷移] [prediction: policy と value の予測],
    //   戻り値: [なし],
    //   副作用: [なし],
    //   エラー: [部品が空、または形状に0の項目があれば invalid_argument]
    // }
    RawModel(RawModelShape shape, std::shared_ptr<const RepresentationModel> representation,
             std::shared_ptr<const DynamicsModel> dynamics, std::shared_ptr<const PredictionModel> prediction);

    // {
    //   責務: [shape: 次元の定義を返す],
    //   引数: [なし],
    //   戻り値: [shape: 形状],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] const RawModelShape& shape() const noexcept;

    // {
    //   責務: [InitialOutput: 初期推論の policy・value と、unroll に引き継ぐ潜在状態を保持する],
    //   フィールド: [latent: representation が作った潜在状態]
    // }
    struct InitialOutput : PredictionOutput {
        Latent latent;
    };

    // {
    //   責務: [initial_inference: 観測から潜在状態を作り、policy と value を予測する],
    //   処理: [1: 観測の長さを検証する] [2: representation で潜在状態を作る] [3: 潜在状態の長さを検証する] [4: prediction で出力を作り検証する],
    //   引数: [observation: 観測（長さは observation_dim）],
    //   戻り値: [output: 初期の潜在状態と、その policy と value],
    //   副作用: [なし],
    //   エラー: [観測の長さ不一致、出力の長さ不一致、非有限値は invalid_argument]
    // }
    [[nodiscard]] InitialOutput initial_inference(std::span<const double> observation) const;

    // {
    //   責務: [RecurrentOutput: 再帰推論の次の潜在状態、reward、policy と value を保持する],
    //   フィールド: [next_latent: 次の潜在状態] [reward: 予測 reward] [prediction: policy と value]
    // }
    struct RecurrentOutput {
        Latent next_latent;
        double reward = 0.0;
        PredictionOutput prediction;
    };

    // {
    //   責務: [recurrent_inference: 潜在状態と行動から次の状態を作り、reward・policy・value を予測する],
    //   処理: [1: 潜在状態の長さと行動の範囲を検証する] [2: dynamics で次の潜在状態と reward を作る] [3: prediction で policy と value を作る],
    //   引数: [latent: 現在の潜在状態] [action: 行動の添字（0 以上 action_count 未満）],
    //   戻り値: [output: 次の潜在状態、reward、policy、value],
    //   副作用: [なし],
    //   エラー: [潜在状態の長さ不一致、行動の範囲外、出力の不正は invalid_argument]
    // }
    [[nodiscard]] RecurrentOutput recurrent_inference(std::span<const double> latent, std::size_t action) const;

  private:
    RawModelShape shape_;
    std::shared_ptr<const RepresentationModel> representation_;
    std::shared_ptr<const DynamicsModel> dynamics_;
    std::shared_ptr<const PredictionModel> prediction_;
};

} // namespace kadoka::learned_world_model
