#include "kadoka/doors/doors_network.hpp"

#include "kadoka/position.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::doors {

namespace {

// 盤上の移動 1 種類（通常または成り）の添字の個数
constexpr std::size_t kBoardMoveBlock = 81 * 81;

/*
{
  "責務": { "next_random": "splitmix64 で次の 64 ビット乱数を作る（重みの初期化専用）" },
  "引数": { "state": "乱数の内部状態。呼び出しごとに進む" },
  "戻り値": { "value": "次の 64 ビット乱数" },
  "副作用": { "state": "進む" }
}
*/
std::uint64_t next_random(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31U);
}

/*
{
  "責務": { "make_dense": "入力次元と出力次元から全結合層を作り、一様乱数で重みを決定的に初期化する" },
  "処理": [
    "範囲を sqrt(6 / 入力次元) とする一様分布（He の一様初期化）から重みを取る",
    "バイアスは 0 にする"
  ],
  "引数": {
    "in": "入力次元",
    "out": "出力次元",
    "state": "乱数の内部状態。進む"
  },
  "戻り値": { "layer": "初期化済みの全結合層" },
  "副作用": { "state": "進む" }
}
*/
DoorsNetwork::Dense make_dense(std::size_t in, std::size_t out, std::uint64_t& state) {
    DoorsNetwork::Dense layer;
    layer.in = in;
    layer.out = out;
    layer.weight.resize(in * out);
    layer.bias.assign(out, 0.0F);
    const double bound = std::sqrt(6.0 / static_cast<double>(in));
    for (float& w : layer.weight) {
        // 上位 53 ビットを [0, 1) へ写し、[-bound, bound) にする
        const double unit = static_cast<double>(next_random(state) >> 11U) * (1.0 / 9007199254740992.0);
        w = static_cast<float>((unit * 2.0 - 1.0) * bound);
    }
    return layer;
}

/*
{
  "責務": { "apply_dense": "全結合層の重み・バイアスを入力へ適用し、出力を result へ書く" },
  "処理": [
    "出力 o ごとに、バイアスと重み行 o と入力の内積を求める"
  ],
  "引数": {
    "weight": "out × in の行優先の重み",
    "bias": "出力次元のバイアス",
    "in": "入力次元",
    "out": "出力次元",
    "input": "入力。次元は in",
    "result": "出力の格納先。次元 out に作り直す"
  },
  "副作用": { "result": "書き換える" }
}
*/
void apply_dense(const std::vector<float>& weight, const std::vector<float>& bias, std::size_t in, std::size_t out,
                 std::span<const float> input, std::vector<float>& result) {
    result.assign(out, 0.0F);
    for (std::size_t row = 0; row < out; ++row) {
        const float* w = weight.data() + row * in;
        float acc = bias[row];
        for (std::size_t col = 0; col < in; ++col) {
            acc += w[col] * input[col];
        }
        result[row] = acc;
    }
}

/*
{
  "責務": { "hand_type_index": "持ち駒の駒種を 0..6 の番号へ写す" },
  "引数": { "type": "駒種" },
  "戻り値": { "index": "歩 0・香 1・桂 2・銀 3・金 4・角 5・飛 6" },
  "エラー": { "std::invalid_argument": "持ち駒にならない駒種" }
}
*/
std::size_t hand_type_index(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return 0;
    case PieceType::Lance:
        return 1;
    case PieceType::Knight:
        return 2;
    case PieceType::Silver:
        return 3;
    case PieceType::Gold:
        return 4;
    case PieceType::Bishop:
        return 5;
    case PieceType::Rook:
        return 6;
    default:
        throw std::invalid_argument("drop piece must be one of the seven hand piece types");
    }
}

} // namespace

/*
{
  "責務": { "preset_config": "規模の名前から幅と深さを決める（暫定値、#320）" },
  "引数": { "preset": "規模の名前" },
  "戻り値": { "config": "幅と深さ。seed は既定の 1" }
}
*/
DoorsNetworkConfig preset_config(DoorsPreset preset) {
    // 幅と深さは #320 の暫定値。GPU 実測の結果で見直す
    switch (preset) {
    case DoorsPreset::Tiny:
        return {32, 1, 1};
    case DoorsPreset::Small:
        return {64, 2, 1};
    case DoorsPreset::Standard:
        return {128, 3, 1};
    case DoorsPreset::Large:
        return {256, 4, 1};
    case DoorsPreset::Experimental:
        return {512, 6, 1};
    }
    throw std::invalid_argument("unknown doors preset");
}

/*
{
  "責務": { "preset_name": "規模の名前を保存用の固定名にする" },
  "引数": { "preset": "規模" },
  "戻り値": { "name": "tiny・small・standard・large・experimental のいずれか" }
}
*/
std::string_view preset_name(DoorsPreset preset) {
    switch (preset) {
    case DoorsPreset::Tiny:
        return "tiny";
    case DoorsPreset::Small:
        return "small";
    case DoorsPreset::Standard:
        return "standard";
    case DoorsPreset::Large:
        return "large";
    case DoorsPreset::Experimental:
        return "experimental";
    }
    throw std::invalid_argument("unknown doors preset");
}

/*
{
  "責務": { "policy_index": "合法手を方策ベクトルの添字へ写す" },
  "引数": { "move": "添字にする合法手" },
  "戻り値": { "index": "0 以上 kPolicyDim 未満の添字" },
  "エラー": { "std::invalid_argument": "駒打ちの駒種が持ち駒の 7 種以外" }
}
*/
std::size_t policy_index(const Move& move) {
    const std::size_t to = board_index(move.to);
    if (move.is_drop()) {
        // 駒打ちは盤上の移動の後ろに並べる
        return 2 * kBoardMoveBlock + hand_type_index(move.drop_piece) * 81 + to;
    }
    const std::size_t from = board_index(*move.from);
    const std::size_t base = from * 81 + to;
    // 成りは通常の移動ブロックの後ろに並べる
    return move.promote ? kBoardMoveBlock + base : base;
}

/*
{
  "責務": { "DoorsNetwork": "設定に従い重みを決定的に初期化してネットワークを作る" },
  "引数": { "config": "幅・深さ・乱数の種" },
  "エラー": { "std::invalid_argument": "幅または深さが 0" }
}
*/
DoorsNetwork::DoorsNetwork(DoorsNetworkConfig config) : config_(config) {
    if (config.hidden_width == 0 || config.trunk_depth == 0) {
        throw std::invalid_argument("doors network width and depth must be positive");
    }
    std::uint64_t state = config.seed;
    trunk_.push_back(make_dense(kDoorsInputDim, config.hidden_width, state));
    for (std::size_t layer = 1; layer < config.trunk_depth; ++layer) {
        trunk_.push_back(make_dense(config.hidden_width, config.hidden_width, state));
    }
    policy_ = make_dense(config.hidden_width, kPolicyDim, state);
    value_ = make_dense(config.hidden_width, 1, state);
}

/*
{
  "責務": { "trunk_forward": "隠れ層を順に通した表現を返す" },
  "引数": { "features": "入力。次元 kDoorsInputDim" },
  "戻り値": { "hidden": "最後の隠れ層の出力（ReLU 適用後）" },
  "エラー": { "std::invalid_argument": "入力の次元が kDoorsInputDim と違う" }
}
*/
std::vector<float> DoorsNetwork::trunk_forward(std::span<const float> features) const {
    if (features.size() != kDoorsInputDim) {
        throw std::invalid_argument("doors input dimension mismatch");
    }
    std::vector<float> current(features.begin(), features.end());
    std::vector<float> next;
    for (const Dense& layer : trunk_) {
        apply_dense(layer.weight, layer.bias, layer.in, layer.out, current, next);
        // ReLU で負の値を 0 にする
        for (float& value : next) {
            value = std::max(value, 0.0F);
        }
        current.swap(next);
    }
    return current;
}

/*
{
  "責務": { "forward": "方策と価値を両方計算する" },
  "引数": { "features": "encode_low_level_input の出力。次元 kDoorsInputDim" },
  "戻り値": { "output": "方策 logit と価値" },
  "エラー": { "std::invalid_argument": "入力の次元が kDoorsInputDim と違う" }
}
*/
DoorsNetwork::Output DoorsNetwork::forward(std::span<const float> features) const {
    const std::vector<float> hidden = trunk_forward(features);
    Output output;
    apply_dense(policy_.weight, policy_.bias, policy_.in, policy_.out, hidden, output.policy_logits);
    std::vector<float> value_out;
    apply_dense(value_.weight, value_.bias, value_.in, value_.out, hidden, value_out);
    output.value = std::tanh(value_out[0]);
    return output;
}

/*
{
  "責務": { "forward_value": "価値だけを計算する（方策ヘッドを省く。探索の子局面の評価に使う）" },
  "引数": { "features": "encode_low_level_input の出力。次元 kDoorsInputDim" },
  "戻り値": { "value": "手番側から見た価値。[-1, 1]" },
  "エラー": { "std::invalid_argument": "入力の次元が kDoorsInputDim と違う" }
}
*/
float DoorsNetwork::forward_value(std::span<const float> features) const {
    const std::vector<float> hidden = trunk_forward(features);
    std::vector<float> value_out;
    apply_dense(value_.weight, value_.bias, value_.in, value_.out, hidden, value_out);
    return std::tanh(value_out[0]);
}

/*
{
  "責務": { "parameter_count": "学習可能なパラメータの総数を返す" },
  "戻り値": { "count": "重みとバイアスの総数" }
}
*/
std::size_t DoorsNetwork::parameter_count() const {
    std::size_t total = policy_.weight.size() + policy_.bias.size() + value_.weight.size() + value_.bias.size();
    for (const Dense& layer : trunk_) {
        total += layer.weight.size() + layer.bias.size();
    }
    return total;
}

/*
{
  "責務": { "flops_per_forward": "方策と価値を計算する 1 回の順伝播の演算量（積和を 2 回と数える）を返す" },
  "戻り値": { "flops": "演算量。活性化関数は数えない" }
}
*/
std::size_t DoorsNetwork::flops_per_forward() const {
    return flops_per_value() + 2 * policy_.in * policy_.out;
}

/*
{
  "責務": { "flops_per_value": "価値だけを計算する 1 回の順伝播の演算量を返す" },
  "戻り値": { "flops": "演算量。活性化関数は数えない" }
}
*/
std::size_t DoorsNetwork::flops_per_value() const {
    std::size_t total = 2 * value_.in * value_.out;
    for (const Dense& layer : trunk_) {
        total += 2 * layer.in * layer.out;
    }
    return total;
}

/*
{
  "責務": { "config": "作成時の設定を返す" },
  "戻り値": { "config": "幅・深さ・seed" }
}
*/
const DoorsNetworkConfig& DoorsNetwork::config() const noexcept {
    return config_;
}

/*
{
  "責務": { "measure_forward_latency": "局面 1 つを入力にして順伝播の時間とサイズを計測する" },
  "処理": [
    "開始局面の入力を 1 つ作る",
    "1 回だけ温めてから iterations 回の forward を時間計測する",
    "平均と最短を求め、パラメータ数・バイト数・演算量を添える"
  ],
  "引数": {
    "network": "計測するネットワーク",
    "iterations": "計測回数。1 以上"
  },
  "戻り値": { "report": "計測結果" },
  "エラー": { "std::invalid_argument": "iterations が 0" }
}
*/
LatencyReport measure_forward_latency(const DoorsNetwork& network, std::size_t iterations) {
    if (iterations == 0) {
        throw std::invalid_argument("latency iterations must be positive");
    }
    const std::vector<float> features = encode_low_level_input(Position::startpos());
    // 最初の 1 回は初期化の影響を除くため計測しない
    (void)network.forward(features);

    using Clock = std::chrono::steady_clock;
    double total_ms = 0.0;
    double min_ms = std::numeric_limits<double>::max();
    for (std::size_t i = 0; i < iterations; ++i) {
        const auto start = Clock::now();
        const DoorsNetwork::Output output = network.forward(features);
        const auto stop = Clock::now();
        // 結果を捨てないための参照（最適化で計算を消さないため）
        if (output.policy_logits.empty()) {
            throw std::logic_error("policy head must not be empty");
        }
        const double ms = std::chrono::duration<double, std::milli>(stop - start).count();
        total_ms += ms;
        min_ms = std::min(min_ms, ms);
    }

    LatencyReport report;
    report.iterations = iterations;
    report.mean_ms = total_ms / static_cast<double>(iterations);
    report.min_ms = min_ms;
    report.parameters = network.parameter_count();
    report.parameter_bytes = report.parameters * sizeof(float);
    report.flops = network.flops_per_forward();
    return report;
}

/*
{
  "責務": { "scaling_table": "全規模の寸法と演算量を Tiny から Experimental の順に並べる（時間は測らない、#320）" },
  "処理": [
    "各規模の設定から DoorsNetwork を決定的に作る",
    "パラメータ数・バイト数・演算量を読み、規模の順に行を作る"
  ],
  "戻り値": { "rows": "規模 5 段分の行。順序は DoorsPreset の宣言順" },
  "補足": ["同じ設定なら同じ値を返すため、規模間の比較の基準として使う。遅延は measure_forward_latency で別に測る"]
}
*/
std::vector<ScalingRow> scaling_table() {
    const DoorsPreset presets[] = {
        DoorsPreset::Tiny, DoorsPreset::Small, DoorsPreset::Standard, DoorsPreset::Large, DoorsPreset::Experimental,
    };

    std::vector<ScalingRow> rows;
    rows.reserve(std::size(presets));
    for (const DoorsPreset preset : presets) {
        const DoorsNetworkConfig config = preset_config(preset);
        const DoorsNetwork network(config);

        ScalingRow row;
        row.preset = preset;
        row.width = config.hidden_width;
        row.depth = config.trunk_depth;
        row.parameters = network.parameter_count();
        row.parameter_bytes = row.parameters * sizeof(float);
        row.flops_per_forward = network.flops_per_forward();
        row.flops_per_value = network.flops_per_value();
        rows.push_back(row);
    }
    return rows;
}

} // namespace kadoka::shogi::doors
