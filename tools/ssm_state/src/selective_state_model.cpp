#include "kadoka/ssm/selective_state_model.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::ssm {

namespace {

// {
//   責務: [splitmix64: 固定seedから決定的な擬似乱数列を作る],
//   処理: [1: 内部状態を進める] [2: 混合関数で64ビット値を返す],
//   引数: [state: 乱数の内部状態（更新される）],
//   戻り値: [64ビットの擬似乱数],
//   副作用: [stateを更新する]
// }
std::uint64_t splitmix64(std::uint64_t& state) noexcept {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31U);
}

// {
//   責務: [uniform_symmetric: 擬似乱数を [-scale, scale) の実数へ変換する],
//   処理: [1: 上位53ビットを [0,1) へ写す] [2: [-scale, scale) へ線形に写す],
//   引数: [state: 乱数の内部状態（更新される）] [scale: 振れ幅],
//   戻り値: [[-scale, scale) の実数],
//   副作用: [stateを更新する]
// }
double uniform_symmetric(std::uint64_t& state, double scale) noexcept {
    const double unit = static_cast<double>(splitmix64(state) >> 11U) * 0x1.0p-53;
    return (2.0 * unit - 1.0) * scale;
}

// {
//   責務: [sigmoid: 値を (0,1) の範囲へ写す],
//   処理: [1: 標準のロジスティック関数を計算する],
//   引数: [x: 任意の実数],
//   戻り値: [(0,1) の実数],
//   副作用: [なし]
// }
double sigmoid(double x) noexcept {
    return 1.0 / (1.0 + std::exp(-x));
}

// {
//   責務: [dot_row: 行列の1行と入力ベクトルの内積を計算する],
//   処理: [1: 行の先頭位置から input 長だけ掛けて足す],
//   引数: [weights: 行優先の行列] [row: 行番号] [columns: 列数] [input: 入力ベクトル],
//   戻り値: [内積],
//   副作用: [なし]
// }
double dot_row(const std::vector<double>& weights, std::size_t row, std::size_t columns,
               std::span<const double> input) noexcept {
    double sum = 0.0;
    const std::size_t base = row * columns;
    for (std::size_t j = 0; j < columns; ++j)
        sum += weights[base + j] * input[j];
    return sum;
}

} // namespace

// {
//   責務: [SelectiveStateModel のコンストラクタ: 設定を検査し、固定seedからパラメータを決定的に作る],
//   処理: [1: 次元が0なら拒否する] [2: seedから行列とバイアスを [-1/sqrt(input_dim), 1/sqrt(input_dim)) で作る] [3: 状態を0で初期化する],
//   引数: [config: 再帰状態と初期化の設定],
//   戻り値: [なし],
//   エラー: [次元が0ならinvalid_argument]
// }
SelectiveStateModel::SelectiveStateModel(SelectiveStateConfig config) : config_(config) {
    if (config_.state_dim == 0 || config_.input_dim == 0)
        throw std::invalid_argument("SelectiveStateModel: state_dim and input_dim must be positive");

    const std::size_t matrix_size = config_.state_dim * config_.input_dim;
    const double scale = 1.0 / std::sqrt(static_cast<double>(config_.input_dim));
    std::uint64_t rng = config_.seed;

    decay_w_.resize(matrix_size);
    gate_w_.resize(matrix_size);
    input_w_.resize(matrix_size);
    for (std::size_t i = 0; i < matrix_size; ++i)
        decay_w_[i] = uniform_symmetric(rng, scale);
    for (std::size_t i = 0; i < matrix_size; ++i)
        gate_w_[i] = uniform_symmetric(rng, scale);
    for (std::size_t i = 0; i < matrix_size; ++i)
        input_w_[i] = uniform_symmetric(rng, scale);

    decay_b_.resize(config_.state_dim);
    gate_b_.resize(config_.state_dim);
    for (std::size_t i = 0; i < config_.state_dim; ++i)
        decay_b_[i] = uniform_symmetric(rng, scale);
    for (std::size_t i = 0; i < config_.state_dim; ++i)
        gate_b_[i] = uniform_symmetric(rng, scale);

    state_.assign(config_.state_dim, 0.0);
}

// {
//   責務: [reset: 履歴が欠損した時に、再帰状態を初期値（0）へ戻す],
//   処理: [1: 状態を0にする] [2: 更新回数を0にする],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [状態と更新回数を変更する]
// }
void SelectiveStateModel::reset() noexcept {
    for (double& value : state_)
        value = 0.0;
    steps_ = 0;
}

// {
//   責務: [step: 1手の入力特徴で再帰状態を1回更新する],
//   処理: [1: 入力次元と有限性を検査する] [2: 要素ごとに減衰・ゲート・候補値を計算する] [3: 新しい状態を一時領域に作ってから置き換え、更新回数を1増やす],
//   引数: [input: 1手の入力特徴（長さ input_dim）],
//   戻り値: [なし],
//   副作用: [状態と更新回数を変更する],
//   エラー: [入力次元が違う、または非有限値を含むならinvalid_argument（状態は変更しない）]
// }
void SelectiveStateModel::step(std::span<const double> input) {
    if (input.size() != config_.input_dim)
        throw std::invalid_argument("SelectiveStateModel::step: input size mismatch");
    for (const double value : input) {
        if (!std::isfinite(value))
            throw std::invalid_argument("SelectiveStateModel::step: input must be finite");
    }

    // 一時領域に作ってから置き換えるので、途中で例外が出ても状態は変わらない。
    std::vector<double> next(config_.state_dim);
    for (std::size_t i = 0; i < config_.state_dim; ++i) {
        const double decay = sigmoid(dot_row(decay_w_, i, config_.input_dim, input) + decay_b_[i]);
        const double gate = sigmoid(dot_row(gate_w_, i, config_.input_dim, input) + gate_b_[i]);
        const double candidate = std::tanh(dot_row(input_w_, i, config_.input_dim, input));
        next[i] = decay * state_[i] + gate * candidate;
    }
    state_ = std::move(next);
    ++steps_;
}

// {
//   責務: [state: 現在の再帰状態を読み取り専用で返す],
//   処理: [1: 内部の状態への参照を返す],
//   引数: [なし],
//   戻り値: [状態（長さ state_dim）],
//   副作用: [なし]
// }
std::span<const double> SelectiveStateModel::state() const noexcept {
    return state_;
}

// {
//   責務: [steps: これまでに受けた入力数を返す],
//   処理: [1: 更新回数を返す],
//   引数: [なし],
//   戻り値: [入力数],
//   副作用: [なし]
// }
std::uint64_t SelectiveStateModel::steps() const noexcept {
    return steps_;
}

// {
//   責務: [snapshot: 分岐点で後から戻せるように、現在の状態と更新回数を保存する],
//   処理: [1: 状態と更新回数をコピーして返す],
//   引数: [なし],
//   戻り値: [保存した状態と更新回数],
//   副作用: [なし]
// }
SelectiveStateSnapshot SelectiveStateModel::snapshot() const {
    return SelectiveStateSnapshot{state_, steps_};
}

// {
//   責務: [restore: 保存した時点の状態と更新回数へ戻す],
//   処理: [1: 状態次元を検査する] [2: 状態と更新回数を置き換える],
//   引数: [snapshot: snapshot() で得た保存値],
//   戻り値: [なし],
//   副作用: [状態と更新回数を変更する],
//   エラー: [状態次元が違うならinvalid_argument（状態は変更しない）]
// }
void SelectiveStateModel::restore(const SelectiveStateSnapshot& snapshot) {
    if (snapshot.state.size() != config_.state_dim)
        throw std::invalid_argument("SelectiveStateModel::restore: state size mismatch");
    state_ = snapshot.state;
    steps_ = snapshot.steps;
}

// {
//   責務: [state_bytes: 再帰状態が占めるバイト数を返し、入力数に依存しない固定サイズを示す],
//   処理: [1: state_dim に double のサイズを掛ける],
//   引数: [なし],
//   戻り値: [状態のバイト数],
//   副作用: [なし]
// }
std::size_t SelectiveStateModel::state_bytes() const noexcept {
    return config_.state_dim * sizeof(double);
}

// {
//   責務: [config: 構築時の設定を読み取り専用で返す],
//   処理: [1: 設定への参照を返す],
//   引数: [なし],
//   戻り値: [設定],
//   副作用: [なし]
// }
const SelectiveStateConfig& SelectiveStateModel::config() const noexcept {
    return config_;
}

} // namespace kadoka::ssm
