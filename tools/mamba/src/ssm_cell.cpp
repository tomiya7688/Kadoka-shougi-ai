#include "kadoka/mamba/ssm_cell.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace kadoka::mamba {

namespace {

/*
{
  "責務": { "splitmix64": "シード値から決定的な 64 ビット乱数列を1つ進める" },
  "処理": ["状態に定数を足し、ビットを混ぜて返す"],
  "引数": { "state": "乱数の内部状態（呼び出しごとに進む）" },
  "戻り値": { "value": "64 ビットの乱数" },
  "副作用": { "state": "内部状態を1つ進める" },
  "エラー": {}
}
*/
std::uint64_t splitmix64(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": { "uniform_symmetric": "[-scale, scale) の一様乱数を1つ作る" },
  "処理": ["64 ビット乱数の上位 53 ビットを [0, 1) に写し、[-scale, scale) へ伸ばす"],
  "引数": {
    "state": "乱数の内部状態（進む）",
    "scale": "振幅"
  },
  "戻り値": { "value": "一様乱数" },
  "副作用": { "state": "内部状態を進める" },
  "エラー": {}
}
*/
float uniform_symmetric(std::uint64_t& state, double scale) {
    const double unit = static_cast<double>(splitmix64(state) >> 11) * (1.0 / 9007199254740992.0);
    return static_cast<float>((2.0 * unit - 1.0) * scale);
}

/*
{
  "責務": { "all_finite": "実数列の全要素が有限（NaN と無限大を含まない）かを調べる" },
  "処理": ["各要素の std::isfinite を調べ、1つでも有限でなければ偽を返す"],
  "引数": { "values": "調べる実数列" },
  "戻り値": { "finite": "全要素が有限なら真" },
  "副作用": {},
  "エラー": {}
}
*/
bool all_finite(std::span<const float> values) {
    for (const float value : values) {
        if (!std::isfinite(value)) {
            return false;
        }
    }
    return true;
}

/*
{
  "責務": { "softplus": "正の値へ写す滑らかな関数 log(1 + exp(x)) を計算する（Δ の正値化に使う）" },
  "引数": { "x": "入力の値" },
  "戻り値": { "value": "softplus(x) の値" },
  "副作用": {},
  "エラー": {},
  "補足": ["大きな x では exp の溢れを避けるため x をそのまま返す"]
}
*/
float softplus(float x) {
    if (x > 20.0f) {
        return x;
    }
    return std::log1p(std::exp(x));
}

/*
{
  "責務": { "dot_row": "行列の1行と入力ベクトルの内積を求める" },
  "処理": ["row 番目の行（長さ input.size()）と input の要素ごとの積を足し合わせる"],
  "引数": {
    "matrix": "行優先の行列",
    "row": "行番号",
    "input": "入力ベクトル"
  },
  "戻り値": { "value": "内積" },
  "副作用": {},
  "エラー": {},
  "補足": ["呼び出し側が行列の大きさを検査している前提"]
}
*/
float dot_row(const std::vector<float>& matrix, std::size_t row, std::span<const float> input) {
    float sum = 0.0f;
    const std::size_t width = input.size();
    const float* base = matrix.data() + row * width;
    for (std::size_t i = 0; i < width; ++i) {
        sum += base[i] * input[i];
    }
    return sum;
}

} // namespace

std::uint64_t SsmState::hash() const noexcept {
    // FNV-1a の 64 ビット版。実数のビット表現を順に混ぜる
    std::uint64_t value = 0xcbf29ce484222325ULL;
    for (const float item : h_) {
        const auto bits = std::bit_cast<std::uint32_t>(item);
        value ^= static_cast<std::uint64_t>(bits);
        value *= 0x100000001b3ULL;
    }
    return value;
}

SelectiveSsm::SelectiveSsm(SsmConfig config, std::uint64_t seed) : config_(config) {
    if (config.input_dim == 0 || config.channels == 0 || config.state_dim == 0) {
        throw std::invalid_argument("ssm dimensions must be positive");
    }
    const std::size_t d = config.channels;
    const std::size_t n = config.state_dim;
    const std::size_t i = config.input_dim;
    // 入力射影の振幅は 1/sqrt(入力次元) にして、入力の大きさによらず出力の桁を揃える
    const double in_scale = 1.0 / std::sqrt(static_cast<double>(i));
    std::uint64_t rng = seed;

    w_in_.resize(d * i);
    for (float& value : w_in_) {
        value = uniform_symmetric(rng, in_scale);
    }
    w_b_.resize(n * i);
    for (float& value : w_b_) {
        value = uniform_symmetric(rng, in_scale);
    }
    w_c_.resize(n * i);
    for (float& value : w_c_) {
        value = uniform_symmetric(rng, in_scale);
    }
    w_dt_.resize(d * i);
    for (float& value : w_dt_) {
        value = uniform_symmetric(rng, in_scale);
    }
    // 刻み幅のバイアスは softplus で約 0.1 になる値にする（仮の値 #550）
    b_dt_.assign(d, -2.2f);
    // A の対数は状態次元ごとに log(n+1) とし、速い減衰から遅い減衰までを持たせる
    a_log_.resize(d * n);
    for (std::size_t c = 0; c < d; ++c) {
        for (std::size_t s = 0; s < n; ++s) {
            a_log_[c * n + s] = std::log(static_cast<float>(s + 1));
        }
    }
    d_skip_.resize(d);
    for (float& value : d_skip_) {
        value = uniform_symmetric(rng, 0.1);
    }
}

SsmState SelectiveSsm::initial_state() const {
    return SsmState(std::vector<float>(config_.channels * config_.state_dim, 0.0f));
}

SsmState SelectiveSsm::restore_state(std::span<const float> values) const {
    if (values.size() != config_.channels * config_.state_dim) {
        throw std::invalid_argument("restored ssm state size mismatch");
    }
    // NaN や無限大を含む状態は復元せず、後の出力を黙って壊さないよう拒否する
    if (!all_finite(values)) {
        throw std::invalid_argument("restored ssm state must be finite");
    }
    return SsmState(std::vector<float>(values.begin(), values.end()));
}

std::vector<float> SelectiveSsm::step(SsmState& state, std::span<const float> input) const {
    if (input.size() != config_.input_dim) {
        throw std::invalid_argument("ssm input dimension mismatch");
    }
    const std::size_t d = config_.channels;
    const std::size_t n = config_.state_dim;
    if (state.h_.size() != d * n) {
        throw std::invalid_argument("ssm state size mismatch");
    }
    // NaN や無限大の入力は状態を汚すため、更新の前に拒否する
    if (!all_finite(input)) {
        throw std::invalid_argument("ssm input must be finite");
    }

    // 入力に依存する量を求める（u: 入力射影、dt: 刻み幅、bt/ct: B と C）
    std::vector<float> u(d);
    std::vector<float> dt(d);
    std::vector<float> bt(n);
    std::vector<float> ct(n);
    for (std::size_t c = 0; c < d; ++c) {
        u[c] = dot_row(w_in_, c, input);
        dt[c] = softplus(dot_row(w_dt_, c, input) + b_dt_[c]);
    }
    for (std::size_t s = 0; s < n; ++s) {
        bt[s] = dot_row(w_b_, s, input);
        ct[s] = dot_row(w_c_, s, input);
    }

    // ゼロ次ホールドで離散化し、状態を更新しながら出力を積む
    std::vector<float> output(d, 0.0f);
    for (std::size_t c = 0; c < d; ++c) {
        for (std::size_t s = 0; s < n; ++s) {
            const std::size_t index = c * n + s;
            const float a = -std::exp(a_log_[index]);
            const float a_bar = std::exp(dt[c] * a);
            const float b_bar = dt[c] * bt[s];
            state.h_[index] = a_bar * state.h_[index] + b_bar * u[c];
            output[c] += ct[s] * state.h_[index];
        }
        // 入力の直接の通し（D・u）を足す
        output[c] += d_skip_[c] * u[c];
    }
    return output;
}

} // namespace kadoka::mamba
