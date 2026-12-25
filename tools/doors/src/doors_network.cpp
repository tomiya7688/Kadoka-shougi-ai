#include "kadoka/doors/doors_network.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::doors {

namespace {

// 重みファイルの見出し（形式が変わったら版を上げる）
constexpr const char* kWeightsMagic = "DOORS_WEIGHTS_V1";
// 駒の種類数（先後それぞれ）。PieceType は 1 から 14 まで
constexpr std::size_t kPieceKindsPerColor = 14;

/*
{
  "責務": { "splitmix64": "状態を進めて 64 ビットの擬似乱数を返す。処理系に依らず同じ列を返す" },
  "処理": ["SplitMix64 の標準の更新と混合を行う"],
  "引数": { "state": "乱数の状態。呼ぶたびに進む" },
  "戻り値": { "value": "64 ビットの乱数" },
  "副作用": { "state": "1 つ進む" },
  "補足": ["std::uniform_real_distribution は処理系依存のため使わない（決定性を保つ）"]
}
*/
std::uint64_t splitmix64(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31U);
}

/*
{
  "責務": { "uniform_signed": "[-scale, scale) の一様な実数を返す" },
  "処理": ["上位 53 ビットを [0,1) の double にし、[-1,1) へ写してから scale を掛ける"],
  "引数": { "state": "乱数の状態", "scale": "振れ幅（正の値）" },
  "戻り値": { "value": "[-scale, scale) の float" },
  "副作用": { "state": "乱数列を 1 つ進める" }
}
*/
float uniform_signed(std::uint64_t& state, double scale) {
    const double unit = static_cast<double>(splitmix64(state) >> 11U) * (1.0 / 9007199254740992.0);
    return static_cast<float>((2.0 * unit - 1.0) * scale);
}

/*
{
  "責務": { "dense": "全結合層を 1 回適用する" },
  "処理": [
    "出力 j は bias[j] + sum_i weight[j * in + i] * x[i]",
    "relu が真なら 0 未満を 0 にする"
  ],
  "引数": {
    "layer": "適用する層",
    "x": "入力（長さ layer.in）",
    "relu": "ReLU を掛けるか"
  },
  "戻り値": { "y": "出力（長さ layer.out）" },
  "副作用": { "なし": "層と入力は変更しない" }
}
*/
std::vector<float> dense(const DenseLayer& layer, const std::vector<float>& x, bool relu) {
    std::vector<float> y(layer.out, 0.0f);
    for (std::size_t j = 0; j < layer.out; ++j) {
        float sum = layer.bias[j];
        const std::size_t row = j * layer.in;
        for (std::size_t i = 0; i < layer.in; ++i) {
            sum += layer.weight[row + i] * x[i];
        }
        y[j] = (relu && sum < 0.0f) ? 0.0f : sum;
    }
    return y;
}

/*
{
  "責務": { "make_layer": "in と out を受けて、重みとバイアスの領域を確保した層を作る" },
  "引数": { "in": "入力次元", "out": "出力次元" },
  "戻り値": { "layer": "重みとバイアスが 0 の層" }
}
*/
DenseLayer make_layer(std::size_t in, std::size_t out) {
    DenseLayer layer;
    layer.in = in;
    layer.out = out;
    layer.weight.assign(in * out, 0.0f);
    layer.bias.assign(out, 0.0f);
    return layer;
}

/*
{
  "責務": { "square_index": "マスを盤面配列の添字（0 以上 81 未満）へ写す。Core の並びと同じ式を使う" },
  "処理": ["(段 - 1) * 9 + (筋 - 1) を返す"],
  "引数": { "square": "添字に写すマス（1..9 の範囲）" },
  "戻り値": { "index": "盤面配列の添字" },
  "エラー": { "std::invalid_argument": "マスが盤面の外" }
}
*/
std::size_t square_index(Square square) {
    if (!square.valid()) {
        throw std::invalid_argument("square must be inside the 9x9 board");
    }
    return (static_cast<std::size_t>(square.rank) - 1U) * 9U + (static_cast<std::size_t>(square.file) - 1U);
}

} // namespace

/*
{
  "責務": { "encode_position": "局面を低水準の入力ベクトル（盤面 token・持ち駒・手番）へ変換する。意味付きの特徴は作らない" },
  "処理": [
    "盤面の 81 マスについて、空または（色, 駒種）の状態を one-hot で置く",
    "持ち駒は色と種類ごとに枚数を 18 で割った値を置く",
    "手番は先手と後手の one-hot で置く"
  ],
  "引数": { "position": "入力に変換する局面" },
  "戻り値": { "input": "長さ kInputSize の入力ベクトル" },
  "副作用": { "なし": "局面は変更しない" }
}
*/
std::vector<float> encode_position(const Position& position) {
    std::vector<float> input(kInputSize, 0.0f);
    const Board& board = position.board();
    for (std::size_t index = 0; index < board.size(); ++index) {
        const Piece& piece = board[index];
        std::size_t state = 0;
        if (!piece.empty()) {
            // 状態 1 から 28 へ、先手の駒種 1..14 と後手の駒種を並べる
            state = 1 + static_cast<std::size_t>(piece.color) * kPieceKindsPerColor +
                    (static_cast<std::size_t>(piece.type) - 1U);
        }
        input[index * kSquareStates + state] = 1.0f;
    }
    // 持ち駒は枚数を正規化する。除数 18 は歩の最大枚数
    constexpr double kHandScale = 18.0;
    for (std::size_t h = 0; h < kHandTypes; ++h) {
        const auto type = static_cast<PieceType>(h + 1U);
        const double black = static_cast<double>(position.hand_count(Color::Black, type));
        const double white = static_cast<double>(position.hand_count(Color::White, type));
        input[kHandOffset + h] = static_cast<float>(black / kHandScale);
        input[kHandOffset + kHandTypes + h] = static_cast<float>(white / kHandScale);
    }
    input[kSideOffset + static_cast<std::size_t>(position.side_to_move())] = 1.0f;
    return input;
}

/*
{
  "責務": { "move_index": "合法手を policy 出力の添字（0 以上 kPolicySize 未満）へ写す" },
  "処理": [
    "盤上の手は (from * 81 + to) * 2 + 成りの有無 の添字にする",
    "駒打ちは kBoardMoveCount + (駒種 - 1) * 81 + 打つ先の添字にする"
  ],
  "引数": { "move": "添字に写す手" },
  "戻り値": { "index": "policy 出力の添字" },
  "エラー": { "std::invalid_argument": "打つ駒種が持ち駒の範囲に無い" }
}
*/
std::size_t move_index(const Move& move) {
    const std::size_t to = square_index(move.to);
    if (move.is_drop()) {
        const auto type = static_cast<std::size_t>(move.drop_piece);
        if (type < 1U || type > kHandTypes) {
            throw std::invalid_argument("drop piece must be a hand piece type");
        }
        return kBoardMoveCount + (type - 1U) * 81U + to;
    }
    const std::size_t from = square_index(*move.from);
    return (from * 81U + to) * 2U + (move.promote ? 1U : 0U);
}

/*
{
  "責務": { "DoorsNetwork": "層列を受けて網を作り、形状を検査する" },
  "処理": [
    "層数は隠れ層 1 以上 + 方策 + 価値の 3 以上であること",
    "先頭層の入力は kInputSize、隠れ層は前の層の出力を入力とすること",
    "方策の出力は kPolicySize、価値の出力は 1 であること。両 head は最後の隠れ層を入力とすること"
  ],
  "引数": { "layers": "隠れ層、方策 head、価値 head の順の層列" },
  "エラー": { "std::invalid_argument": "層の形状・重み数・バイアス数が仕様と一致しない" }
}
*/
DoorsNetwork::DoorsNetwork(std::vector<DenseLayer> layers) : layers_(std::move(layers)) {
    if (layers_.size() < 3U) {
        throw std::invalid_argument("doors network needs at least one hidden layer, policy and value");
    }
    const std::size_t policy_index = layers_.size() - 2U;
    const std::size_t value_index = layers_.size() - 1U;
    std::size_t expected_in = kInputSize;
    for (std::size_t l = 0; l < policy_index; ++l) {
        const DenseLayer& layer = layers_[l];
        if (layer.in != expected_in || layer.out == 0U) {
            throw std::invalid_argument("doors hidden layer shape does not chain");
        }
        expected_in = layer.out;
    }
    const std::size_t hidden_last = expected_in;
    for (std::size_t l = policy_index; l <= value_index; ++l) {
        if (layers_[l].in != hidden_last) {
            throw std::invalid_argument("doors policy and value heads must read the last hidden layer");
        }
    }
    if (layers_[policy_index].out != kPolicySize) {
        throw std::invalid_argument("doors policy head must output kPolicySize");
    }
    if (layers_[value_index].out != 1U) {
        throw std::invalid_argument("doors value head must output one value");
    }
    for (const DenseLayer& layer : layers_) {
        if (layer.weight.size() != layer.in * layer.out || layer.bias.size() != layer.out) {
            throw std::invalid_argument("doors layer weight or bias size is wrong");
        }
    }
}

/*
{
  "責務": { "seeded": "seed から決まる一様乱数で重みを初期化した網を作る" },
  "処理": [
    "splitmix64 で乱数列を作り、各重みを [-1/sqrt(in), 1/sqrt(in)) の値にする",
    "バイアスは 0 にする"
  ],
  "引数": {
    "hidden_sizes": "隠れ層の幅の列（空は不可）",
    "seed": "乱数の種。同じ種なら同じ重み"
  },
  "戻り値": { "network": "初期化された網" },
  "エラー": { "std::invalid_argument": "hidden_sizes が空、または幅に 0 を含む" }
}
*/
DoorsNetwork DoorsNetwork::seeded(const std::vector<std::size_t>& hidden_sizes, std::uint64_t seed) {
    if (hidden_sizes.empty()) {
        throw std::invalid_argument("hidden_sizes must not be empty");
    }
    std::vector<DenseLayer> layers;
    std::size_t in = kInputSize;
    for (std::size_t width : hidden_sizes) {
        if (width == 0U) {
            throw std::invalid_argument("hidden layer width must be positive");
        }
        layers.push_back(make_layer(in, width));
        in = width;
    }
    layers.push_back(make_layer(in, kPolicySize));
    layers.push_back(make_layer(in, 1U));
    std::uint64_t state = seed;
    for (DenseLayer& layer : layers) {
        const double scale = 1.0 / std::sqrt(static_cast<double>(layer.in));
        for (float& w : layer.weight) {
            w = uniform_signed(state, scale);
        }
    }
    return DoorsNetwork(std::move(layers));
}

/*
{
  "責務": { "load": "重みファイルを読んで網を作る（人が差し替えた重みを使う入口）" },
  "処理": [
    "先頭の見出し DOORS_WEIGHTS_V1 と層数を読む",
    "各層の in と out を読み、重み・バイアスの個数を検査する"
  ],
  "引数": { "path": "重みファイルのパス" },
  "戻り値": { "network": "読み込んだ網" },
  "エラー": { "std::runtime_error": "ファイルが開けない、見出しが違う、形状が仕様と違う、数値が欠けている" }
}
*/
DoorsNetwork DoorsNetwork::load(const std::string& path) {
    std::ifstream in(path);
    if (!in) {
        throw std::runtime_error("doors weights file cannot be opened: " + path);
    }
    std::string magic;
    std::size_t count = 0;
    if (!(in >> magic >> count) || magic != kWeightsMagic) {
        throw std::runtime_error("doors weights header is invalid: " + path);
    }
    std::vector<DenseLayer> layers;
    for (std::size_t l = 0; l < count; ++l) {
        std::size_t layer_in = 0;
        std::size_t layer_out = 0;
        if (!(in >> layer_in >> layer_out)) {
            throw std::runtime_error("doors weights layer shape is missing: " + path);
        }
        DenseLayer layer = make_layer(layer_in, layer_out);
        for (float& w : layer.weight) {
            if (!(in >> w)) {
                throw std::runtime_error("doors weights value is missing: " + path);
            }
        }
        for (float& b : layer.bias) {
            if (!(in >> b)) {
                throw std::runtime_error("doors bias value is missing: " + path);
            }
        }
        layers.push_back(std::move(layer));
    }
    try {
        return DoorsNetwork(std::move(layers));
    } catch (const std::invalid_argument& error) {
        throw std::runtime_error(std::string("doors weights shape is invalid: ") + error.what());
    }
}

/*
{
  "責務": { "save": "重みを人が読める text 形式でファイルへ書く" },
  "処理": [
    "見出し DOORS_WEIGHTS_V1 と層数を書く",
    "各層の in と out の行の後に、重みとバイアスを空白区切りで書く"
  ],
  "引数": { "path": "書き出し先のパス" },
  "副作用": { "ファイル": "path を上書きする" },
  "エラー": { "std::runtime_error": "書き出し先を開けない" }
}
*/
void DoorsNetwork::save(const std::string& path) const {
    std::ofstream out(path);
    if (!out) {
        throw std::runtime_error("doors weights file cannot be written: " + path);
    }
    out << std::setprecision(std::numeric_limits<float>::max_digits10);
    out << kWeightsMagic << ' ' << layers_.size() << '\n';
    for (const DenseLayer& layer : layers_) {
        out << layer.in << ' ' << layer.out << '\n';
        for (float w : layer.weight) {
            out << w << ' ';
        }
        out << '\n';
        for (float b : layer.bias) {
            out << b << ' ';
        }
        out << '\n';
    }
}

/*
{
  "責務": { "forward": "入力ベクトルから方策 logit と価値を計算する" },
  "処理": [
    "隠れ層を順に、重み行列積・バイアス加算・ReLU で進める",
    "方策 head は線形の logit を返す",
    "価値 head は線形の出力に tanh を掛けて返す"
  ],
  "引数": { "input": "encode_position で作った長さ kInputSize の入力" },
  "戻り値": { "output": "方策 logit と価値" },
  "副作用": { "なし": "網の状態は変更しない" },
  "エラー": { "std::invalid_argument": "入力の長さが kInputSize と違う" }
}
*/
NetworkOutput DoorsNetwork::forward(const std::vector<float>& input) const {
    if (input.size() != kInputSize) {
        throw std::invalid_argument("doors input size must be kInputSize");
    }
    std::vector<float> activation = input;
    const std::size_t hidden_count = layers_.size() - 2U;
    for (std::size_t l = 0; l < hidden_count; ++l) {
        activation = dense(layers_[l], activation, true);
    }
    NetworkOutput output;
    output.policy_logits = dense(layers_[hidden_count], activation, false);
    const std::vector<float> value = dense(layers_.back(), activation, false);
    output.value = std::tanh(value[0]);
    return output;
}

/*
{
  "責務": { "hidden_sizes": "隠れ層の幅の列を返す（報告と構成の確認に使う）" },
  "戻り値": { "sizes": "隠れ層ごとの幅" }
}
*/
std::vector<std::size_t> DoorsNetwork::hidden_sizes() const {
    std::vector<std::size_t> sizes;
    for (std::size_t l = 0; l + 2U < layers_.size(); ++l) {
        sizes.push_back(layers_[l].out);
    }
    return sizes;
}

/*
{
  "責務": { "parameter_count": "全層の重みとバイアスの総数を返す（計測の parameters に使う）" },
  "戻り値": { "count": "パラメータ数" }
}
*/
std::uint64_t DoorsNetwork::parameter_count() const {
    std::uint64_t count = 0;
    for (const DenseLayer& layer : layers_) {
        count += static_cast<std::uint64_t>(layer.weight.size() + layer.bias.size());
    }
    return count;
}

/*
{
  "責務": { "flops_per_forward": "1 回の順伝播の積和演算数の 2 倍（乗算と加算）を返す（計測の FLOPs に使う）" },
  "戻り値": { "flops": "順伝播 1 回の演算数" }
}
*/
std::uint64_t DoorsNetwork::flops_per_forward() const {
    std::uint64_t flops = 0;
    for (const DenseLayer& layer : layers_) {
        flops += 2U * static_cast<std::uint64_t>(layer.in) * static_cast<std::uint64_t>(layer.out);
    }
    return flops;
}

} // namespace kadoka::shogi::doors
