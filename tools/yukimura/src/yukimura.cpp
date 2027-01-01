#include "kadoka/yukimura/yukimura.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <functional>
#include <istream>
#include <optional>
#include <ostream>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

// AVX2 の内積は GCC / Clang の x86 で使う。それ以外の環境はスカラーだけを使う。
#if defined(__GNUC__) && (defined(__x86_64__) || defined(__i386__))
#define KADOKA_YUKIMURA_HAS_AVX2 1
#include <immintrin.h>
#endif

namespace kadoka::yukimura {

namespace {

using shogi::Color;
using shogi::Move;
using shogi::Piece;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

// 重みの上限（整数の絶対値）。学習で発散しないための安全側の既定値。
constexpr std::int64_t kWeightLimit = std::int64_t{1} << 20;
// 教師の評価値を丸める範囲（詰みの大きな値を学習に入れない）。
constexpr int kTargetLimit = 3000;
// 保存形式の識別文字列。
constexpr std::string_view kMagic = "KADOKA-YUKIMURA-NNUE";

// {
//   責務: [square_index: マスを 0〜80 の番号にする（筋と段の順）],
//   引数: [square: マス],
//   戻り値: [index: 番号]
// }
int square_index(Square square) {
    return (static_cast<int>(square.file) - 1) * 9 + (static_cast<int>(square.rank) - 1);
}

// {
//   責務: [square_from_index: 番号からマスを作る],
//   引数: [index: 0〜80],
//   戻り値: [square: マス]
// }
Square square_from_index(int index) {
    return Square{static_cast<std::uint8_t>(index / 9 + 1), static_cast<std::uint8_t>(index % 9 + 1)};
}

// {
//   責務: [color_index: 手番の色を視点の添字（黒0・白1）にする],
//   引数: [color: 色],
//   戻り値: [index: 添字]
// }
int color_index(Color color) {
    return color == Color::Black ? 0 : 1;
}

// {
//   責務: [base_type: 成駒を元の駒種にする（持駒の種類）],
//   引数: [type: 駒種],
//   戻り値: [base: 元の駒種]
// }
PieceType base_type(PieceType type) {
    switch (type) {
    case PieceType::ProPawn:
        return PieceType::Pawn;
    case PieceType::ProLance:
        return PieceType::Lance;
    case PieceType::ProKnight:
        return PieceType::Knight;
    case PieceType::ProSilver:
        return PieceType::Silver;
    case PieceType::Horse:
        return PieceType::Bishop;
    case PieceType::Dragon:
        return PieceType::Rook;
    default:
        return type;
    }
}

// {
//   責務: [promoted_type: 成れる駒を成駒にする],
//   引数: [type: 駒種],
//   戻り値: [promoted: 成駒（成れない駒はそのまま）]
// }
PieceType promoted_type(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return PieceType::ProPawn;
    case PieceType::Lance:
        return PieceType::ProLance;
    case PieceType::Knight:
        return PieceType::ProKnight;
    case PieceType::Silver:
        return PieceType::ProSilver;
    case PieceType::Bishop:
        return PieceType::Horse;
    case PieceType::Rook:
        return PieceType::Dragon;
    default:
        return type;
    }
}

// {
//   責務: [board_kind: 玉以外の駒を 0〜12 の種類番号にする],
//   引数: [type: 駒種],
//   戻り値: [kind: 種類番号（玉と空は -1）]
// }
int board_kind(PieceType type) {
    const int value = static_cast<int>(type);
    if (value <= 0 || type == PieceType::King)
        return -1;
    return value <= 7 ? value - 1 : value - 2;
}

// {
//   責務: [hand_kind: 持駒の種類を 0〜6 の番号にする],
//   引数: [type: 元の駒種（歩〜飛）],
//   戻り値: [kind: 番号]
// }
int hand_kind(PieceType type) {
    return static_cast<int>(type) - 1;
}

// {
//   責務: [king_slot: 視点の玉の位置を枠の番号にする（盤上に無ければ81）],
//   引数: [position: 局面] [perspective: 視点の色],
//   戻り値: [slot: 0〜81],
//   副作用: [なし]
// }
int king_slot(const Position& position, Color perspective) {
    for (int index = 0; index < 81; ++index) {
        const Piece& piece = position.at(square_from_index(index));
        if (piece.type == PieceType::King && piece.color == perspective) {
            return perspective == Color::Black ? index : 80 - index;
        }
    }
    return 81;
}

// {
//   責務: [board_feature: 盤上の玉以外の駒1つの特徴番号を求める],
//   引数: [perspective: 視点] [slot: 視点の玉の枠] [piece: 駒] [index: マスの番号],
//   戻り値: [feature: 特徴番号],
//   エラー: [玉や空の駒は std::invalid_argument]
// }
int board_feature(Color perspective, int slot, const Piece& piece, int index) {
    const int kind = board_kind(piece.type);
    if (kind < 0)
        throw std::invalid_argument("king or empty piece has no board feature");
    const int relative_color = piece.color == perspective ? 0 : 1;
    const int relative_square = perspective == Color::Black ? index : 80 - index;
    const int piece_code = relative_color * kBoardKinds + kind;
    return (slot * 2 * kBoardKinds + piece_code) * 81 + relative_square;
}

// {
//   責務: [hand_feature: 持駒の枚数番号1つの特徴番号を求める],
//   引数: [perspective: 視点] [owner: 持駒の持ち主] [type: 元の駒種] [count: 枚数番号（1〜18）],
//   戻り値: [feature: 特徴番号],
//   エラー: [枚数番号が範囲外なら std::invalid_argument]
// }
int hand_feature(Color perspective, Color owner, PieceType type, int count) {
    if (count < 1 || count > kHandCountSlots)
        throw std::invalid_argument("hand count is out of range");
    const int relative_color = owner == perspective ? 0 : 1;
    return kBoardFeatures + (relative_color * kHandTypes + hand_kind(type)) * kHandCountSlots + (count - 1);
}

// {
//   責務: [active_features: 局面の視点から見た有効な特徴番号をすべて集める],
//   処理: [1: 玉の枠を求める] [2: 玉以外の盤上の駒を入れる] [3: 両者の持駒を枚数番号ごとに入れる],
//   引数: [position: 局面] [perspective: 視点] [features: 結果を書く先（最初に空にする）],
//   戻り値: [],
//   副作用: [features を書き換える],
//   エラー: [持駒が19枚以上なら std::invalid_argument]
// }
void active_features(const Position& position, Color perspective, std::vector<int>& features) {
    features.clear();
    const int slot = king_slot(position, perspective);
    for (int index = 0; index < 81; ++index) {
        const Piece& piece = position.at(square_from_index(index));
        if (board_kind(piece.type) < 0)
            continue;
        features.push_back(board_feature(perspective, slot, piece, index));
    }
    for (Color owner : {Color::Black, Color::White}) {
        for (int value = 1; value <= kHandTypes; ++value) {
            const auto type = static_cast<PieceType>(value);
            const int count = position.hand_count(owner, type);
            if (count > kHandCountSlots)
                throw std::invalid_argument("hand has too many pieces");
            for (int k = 1; k <= count; ++k)
                features.push_back(hand_feature(perspective, owner, type, k));
        }
    }
}

// {
//   責務: [add_row: 特徴1つの重みを隠れ層に符号付きで足す],
//   引数: [network: 重み] [feature: 特徴番号] [sign: +1 か -1] [row: 隠れ層の値],
//   戻り値: [],
//   副作用: [row を書き換える]
// }
void add_row(const Network& network, int feature, int sign, std::array<std::int32_t, kHidden>& row) {
    const std::size_t base = static_cast<std::size_t>(feature) * kHidden;
    for (int h = 0; h < kHidden; ++h)
        row[h] += sign * network.feature_weights[base + h];
}

// {
//   責務: [refresh_row: 視点1つの隠れ層を全再計算する],
//   引数: [network: 重み] [position: 局面] [perspective: 視点] [row: 結果を書く先],
//   戻り値: [],
//   副作用: [row を上書きする]
// }
void refresh_row(const Network& network, const Position& position, Color perspective,
                 std::array<std::int32_t, kHidden>& row) {
    row = network.feature_bias;
    std::vector<int> features;
    active_features(position, perspective, features);
    for (int feature : features)
        add_row(network, feature, 1, row);
}

// {
//   責務: [output_raw: 出力層の内積（スケール前）を整数で求める],
//   処理: [1: 手番側と相手側の隠れ層を 0〜kActivationMax に丸める] [2: 出力重みとの内積にバイアスを足す],
//   引数: [network: 重み] [accumulator: 隠れ層の値] [side_to_move: 手番],
//   戻り値: [raw: kOutputDivisor で割る前の値],
//   副作用: [なし]
// }
std::int64_t output_raw(const Network& network, const Accumulator& accumulator, Color side_to_move) {
    const int own = color_index(side_to_move);
    const int other = 1 - own;
    std::int64_t raw = network.output_bias;
    for (int h = 0; h < kHidden; ++h) {
        const std::int64_t a = std::clamp(accumulator.values[own][h], 0, kActivationMax);
        const std::int64_t b = std::clamp(accumulator.values[other][h], 0, kActivationMax);
        raw += std::int64_t{network.output_weights[h]} * a;
        raw += std::int64_t{network.output_weights[kHidden + h]} * b;
    }
    return raw;
}

#ifdef KADOKA_YUKIMURA_HAS_AVX2
// {
//   責務: [dot_avx2: 32ビット整数列の内積を AVX2 で 64 ビットの和として求める],
//   処理: [1: 8 要素ずつ偶数レーンと奇数レーンを 64 ビットの積にして足す] [2: 要素数は 8 の倍数であることを前提とする（kHidden = 32）],
//   引数: [weights: 重みの先頭] [activations: 活性化値の先頭] [count: 要素数（8 の倍数）],
//   戻り値: [sum: 内積（丸めなし）],
//   副作用: [なし],
//   エラー: [なし]
// }
__attribute__((target("avx2"))) std::int64_t dot_avx2(const std::int32_t* weights, const std::int32_t* activations,
                                                      std::size_t count) {
    static_assert(kHidden % 8 == 0, "kHidden must be a multiple of 8 for the AVX2 inner product");
    __m256i acc = _mm256_setzero_si256();
    for (std::size_t i = 0; i < count; i += 8) {
        const __m256i w = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(weights + i));
        const __m256i a = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(activations + i));
        // _mm256_mul_epi32 は各 64 ビットレーンの下位 32 ビットを符号付きで掛ける。奇数要素は右へ 32 ビットずらして同じ形にする。
        acc = _mm256_add_epi64(acc, _mm256_mul_epi32(w, a));
        acc = _mm256_add_epi64(acc, _mm256_mul_epi32(_mm256_srli_epi64(w, 32), _mm256_srli_epi64(a, 32)));
    }
    alignas(32) std::int64_t lanes[4];
    _mm256_store_si256(reinterpret_cast<__m256i*>(lanes), acc);
    return lanes[0] + lanes[1] + lanes[2] + lanes[3];
}

// {
//   責務: [output_raw_avx2_impl: output_raw と同じ式を AVX2 の内積で求める],
//   処理: [1: 両視点の隠れ層を 0〜kActivationMax に丸める] [2: 視点ごとに dot_avx2 で内積を求め、バイアスを足す],
//   引数: [network: 重み] [accumulator: 隠れ層の値] [side_to_move: 手番],
//   戻り値: [raw: kOutputDivisor で割る前の値（output_raw と完全に一致する）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::int64_t output_raw_avx2_impl(const Network& network, const Accumulator& accumulator, Color side_to_move) {
    const int own = color_index(side_to_move);
    const int other = 1 - own;
    std::array<std::int32_t, kHidden> own_act{};
    std::array<std::int32_t, kHidden> other_act{};
    for (int h = 0; h < kHidden; ++h) {
        own_act[h] = std::clamp(accumulator.values[own][h], 0, kActivationMax);
        other_act[h] = std::clamp(accumulator.values[other][h], 0, kActivationMax);
    }
    std::int64_t raw = network.output_bias;
    raw += dot_avx2(network.output_weights.data(), own_act.data(), kHidden);
    raw += dot_avx2(network.output_weights.data() + kHidden, other_act.data(), kHidden);
    return raw;
}
#endif

// {
//   責務: [write_u32: 4バイトの little-endian で書く],
//   引数: [out: 書き込み先] [value: 値],
//   戻り値: [],
//   副作用: [out に書く],
//   エラー: [書けなければ std::runtime_error]
// }
void write_u32(std::ostream& out, std::uint32_t value) {
    char bytes[4];
    for (int i = 0; i < 4; ++i)
        bytes[i] = static_cast<char>((value >> (8 * i)) & 0xFFu);
    out.write(bytes, 4);
    if (!out)
        throw std::runtime_error("failed to write network");
}

// {
//   責務: [read_u32: 4バイトの little-endian を読む],
//   引数: [in: 読み込み元],
//   戻り値: [value: 値],
//   副作用: [in を読む],
//   エラー: [途中で切れていれば std::runtime_error]
// }
std::uint32_t read_u32(std::istream& in) {
    unsigned char bytes[4];
    in.read(reinterpret_cast<char*>(bytes), 4);
    if (!in)
        throw std::runtime_error("network file is truncated");
    std::uint32_t value = 0;
    for (int i = 0; i < 4; ++i)
        value |= static_cast<std::uint32_t>(bytes[i]) << (8 * i);
    return value;
}

// {
//   責務: [read_weight: 保存された重みを読み、許容範囲を確認する]
//   エラー: [範囲外または読込失敗なら std::runtime_error]
// }
std::int32_t read_weight(std::istream& in) {
    const std::uint32_t raw = read_u32(in);
    const std::int64_t value =
        raw <= 0x7fffffffu ? static_cast<std::int64_t>(raw) : static_cast<std::int64_t>(raw) - (std::int64_t{1} << 32);
    if (value < -kWeightLimit || value > kWeightLimit)
        throw std::runtime_error("network weight is out of range");
    return static_cast<std::int32_t>(value);
}

// {
//   責務: [clamp_weight: 重みを安全な範囲に収める],
//   引数: [value: 重み（64bit）],
//   戻り値: [clamped: 範囲内の重み]
// }
std::int32_t clamp_weight(std::int64_t value) {
    return static_cast<std::int32_t>(std::clamp(value, -kWeightLimit, kWeightLimit));
}

// {
//   責務: [mse_of_sample: 1局面の二乗誤差を求める（スコア単位）],
//   引数: [network: 重み] [sample: 教師付きの局面],
//   戻り値: [error: (予測 − 目標)^2 の値],
//   副作用: [なし]
// }
double squared_error_of(const Network& network, const TrainingSample& sample) {
    Accumulator accumulator;
    refresh_accumulator(network, sample.position, accumulator);
    const double prediction = static_cast<double>(output_raw(network, accumulator, sample.position.side_to_move())) /
                              static_cast<double>(kOutputDivisor);
    const double diff = prediction - static_cast<double>(sample.target);
    return diff * diff;
}

} // namespace

Network make_random_network(std::uint32_t seed) {
    std::mt19937 rng(seed);
    Network network;
    network.feature_weights.resize(static_cast<std::size_t>(kFeatureCount) * kHidden);
    for (auto& weight : network.feature_weights)
        weight = static_cast<std::int32_t>(rng() % 17u) - 8;
    for (auto& weight : network.output_weights)
        weight = static_cast<std::int32_t>(rng() % 33u) - 16;
    return network;
}

void refresh_accumulator(const Network& network, const Position& position, Accumulator& accumulator) {
    refresh_row(network, position, Color::Black, accumulator.values[0]);
    refresh_row(network, position, Color::White, accumulator.values[1]);
}

void apply_move(const Network& network, const Position& before, const Move& move, Accumulator& accumulator) {
    // 合法性の確認と、指した後の局面（玉が動いた視点の全再計算に使う）を得る。
    const Position after = before.after_move(move);
    const Color mover = before.side_to_move();
    const bool king_move = !move.is_drop() && before.at(*move.from).type == PieceType::King;
    const int to_index = square_index(move.to);

    for (Color perspective : {Color::Black, Color::White}) {
        auto& row = accumulator.values[color_index(perspective)];
        if (king_move && perspective == mover) {
            refresh_row(network, after, perspective, row);
            continue;
        }
        const int slot = king_slot(before, perspective);
        std::vector<std::pair<int, int>> changes; // (特徴番号, 符号)
        PieceType placed_type = PieceType::None;
        if (move.is_drop()) {
            const int count = before.hand_count(mover, move.drop_piece);
            changes.emplace_back(hand_feature(perspective, mover, move.drop_piece, count), -1);
            placed_type = move.drop_piece;
        } else {
            const Piece moved = before.at(*move.from);
            if (board_kind(moved.type) >= 0) {
                changes.emplace_back(board_feature(perspective, slot, moved, square_index(*move.from)), -1);
            }
            placed_type = move.promote ? promoted_type(moved.type) : moved.type;
        }
        const Piece captured = before.at(move.to);
        if (!captured.empty()) {
            const PieceType hand_type = base_type(captured.type);
            const int count = before.hand_count(mover, hand_type);
            changes.emplace_back(hand_feature(perspective, mover, hand_type, count + 1), 1);
            changes.emplace_back(board_feature(perspective, slot, captured, to_index), -1);
        }
        if (placed_type != PieceType::King) {
            changes.emplace_back(board_feature(perspective, slot, Piece{placed_type, mover}, to_index), 1);
        }
        for (const auto& [feature, sign] : changes)
            add_row(network, feature, sign, row);
    }
}

bool avx2_available() {
#ifdef KADOKA_YUKIMURA_HAS_AVX2
    // 判定は1回だけ行い、結果を保持する。
    static const bool available = [] {
        __builtin_cpu_init();
        return __builtin_cpu_supports("avx2") != 0;
    }();
    return available;
#else
    return false;
#endif
}

std::int64_t output_raw_scalar(const Network& network, const Accumulator& accumulator, Color side_to_move) {
    return output_raw(network, accumulator, side_to_move);
}

std::int64_t output_raw_avx2(const Network& network, const Accumulator& accumulator, Color side_to_move) {
#ifdef KADOKA_YUKIMURA_HAS_AVX2
    if (!avx2_available())
        throw std::runtime_error("AVX2 is not available on this CPU");
    return output_raw_avx2_impl(network, accumulator, side_to_move);
#else
    (void)network;
    (void)accumulator;
    (void)side_to_move;
    throw std::runtime_error("AVX2 is not compiled into this build");
#endif
}

int evaluate(const Network& network, const Accumulator& accumulator, Color side_to_move) {
    const std::int64_t raw = avx2_available() ? output_raw_avx2(network, accumulator, side_to_move)
                                              : output_raw_scalar(network, accumulator, side_to_move);
    return static_cast<int>(raw / kOutputDivisor);
}

int evaluate_position(const Network& network, const Position& position) {
    Accumulator accumulator;
    refresh_accumulator(network, position, accumulator);
    return evaluate(network, accumulator, position.side_to_move());
}

void save_network(std::ostream& out, const Network& network) {
    if (network.feature_weights.size() != static_cast<std::size_t>(kFeatureCount) * kHidden)
        throw std::invalid_argument("network feature weight count does not match");
    const auto valid_weight = [](std::int32_t weight) { return weight >= -kWeightLimit && weight <= kWeightLimit; };
    if (!std::all_of(network.feature_weights.begin(), network.feature_weights.end(), valid_weight) ||
        !std::all_of(network.feature_bias.begin(), network.feature_bias.end(), valid_weight) ||
        !std::all_of(network.output_weights.begin(), network.output_weights.end(), valid_weight) ||
        !valid_weight(network.output_bias))
        throw std::invalid_argument("network weight is out of range");
    out.write(kMagic.data(), static_cast<std::streamsize>(kMagic.size()));
    write_u32(out, kNetworkVersion);
    write_u32(out, static_cast<std::uint32_t>(kHidden));
    write_u32(out, static_cast<std::uint32_t>(kFeatureCount));
    for (std::int32_t weight : network.feature_weights)
        write_u32(out, static_cast<std::uint32_t>(weight));
    for (std::int32_t weight : network.feature_bias)
        write_u32(out, static_cast<std::uint32_t>(weight));
    for (std::int32_t weight : network.output_weights)
        write_u32(out, static_cast<std::uint32_t>(weight));
    write_u32(out, static_cast<std::uint32_t>(network.output_bias));
    if (!out)
        throw std::runtime_error("failed to write network");
}

Network load_network(std::istream& in) {
    std::string magic(kMagic.size(), '\0');
    in.read(magic.data(), static_cast<std::streamsize>(magic.size()));
    if (!in || magic != kMagic)
        throw std::runtime_error("network file has an unknown header");
    if (read_u32(in) != kNetworkVersion)
        throw std::runtime_error("network file has an unsupported version");
    if (read_u32(in) != static_cast<std::uint32_t>(kHidden))
        throw std::runtime_error("network hidden size does not match");
    if (read_u32(in) != static_cast<std::uint32_t>(kFeatureCount))
        throw std::runtime_error("network feature count does not match");
    Network network;
    network.feature_weights.resize(static_cast<std::size_t>(kFeatureCount) * kHidden);
    for (auto& weight : network.feature_weights)
        weight = read_weight(in);
    for (auto& weight : network.feature_bias)
        weight = read_weight(in);
    for (auto& weight : network.output_weights)
        weight = read_weight(in);
    network.output_bias = read_weight(in);
    return network;
}

NnueEvaluator::NnueEvaluator(const Network& network) : network_(network) {}

int NnueEvaluator::evaluate(const Position& position) const {
    // 探索の詰みスコアを通常の評価値が上回らないようにする。
    constexpr int limit = alpha_beta::kMateScore / 2;
    return std::clamp(kadoka::yukimura::evaluate_position(network_, position), -limit, limit);
}

TimeProfile profile_for_time(std::int64_t time_limit_ms) {
    if (time_limit_ms <= 0)
        throw std::invalid_argument("time_limit_ms must be positive");
    // 境界（1秒・10秒）と深さは仮値。#305 の実測後に定める。
    if (time_limit_ms < 1000)
        return TimeProfile{"short", time_limit_ms, 2};
    if (time_limit_ms < 10000)
        return TimeProfile{"normal", time_limit_ms, 4};
    return TimeProfile{"long", time_limit_ms, 6};
}

namespace {

// 汎用 αβ と同じ無限大の窓の端（一致させないとノード数が比べられない）。
constexpr int kIncrementalInfinity = 2000000;
// 期限を調べる間隔（ノード数）。汎用 αβ と同じ 1024。
constexpr std::uint64_t kIncrementalTimeCheckInterval = 1024;

// {
//   責務: [IncrementalState: 差分更新の探索で共有する状態（重み・ノード数・打ち切り）を保持する],
//   フィールド: [network: 重みの参照] [nodes: 訪問したノード数] [node_limit: ノード上限] [aborted: 打ち切ったか] [deadline: 期限（無ければ無制限）],
//   補足: [AlphaBetaSearch の SearchState と同じ規則で打ち切る]
// }
struct IncrementalState {
    const Network& network;
    std::uint64_t nodes = 0;
    std::uint64_t node_limit = 0;
    bool aborted = false;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
};

// {
//   責務: [search_piece_value: 手の順序付けに使う駒の価値（汎用 αβ と同じ表）],
//   引数: [type: 駒の種類],
//   戻り値: [value: 価値],
//   副作用: [なし],
//   エラー: [なし]
// }
int search_piece_value(const PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return 100;
    case PieceType::Lance:
        return 300;
    case PieceType::Knight:
        return 400;
    case PieceType::Silver:
        return 500;
    case PieceType::Gold:
        return 600;
    case PieceType::Bishop:
        return 800;
    case PieceType::Rook:
        return 1000;
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return 600;
    case PieceType::Horse:
        return 1000;
    case PieceType::Dragon:
        return 1200;
    case PieceType::King:
    case PieceType::None:
        return 0;
    }
    return 0;
}

// {
//   責務: [enter_incremental_node: 1ノードを数え、ノード上限と期限を確かめる],
//   処理: [1: ノード上限に達していれば打ち切る] [2: ノードを数える] [3: 期限は 1024 ノードごとに確かめる],
//   引数: [state: 探索の状態],
//   戻り値: [entered: 続けられるなら true],
//   副作用: [state.nodes を増やし、打ち切りなら state.aborted を立てる],
//   エラー: [なし]
// }
bool enter_incremental_node(IncrementalState& state) {
    if (state.nodes >= state.node_limit) {
        state.aborted = true;
        return false;
    }
    ++state.nodes;
    if (state.deadline && state.nodes % kIncrementalTimeCheckInterval == 0 &&
        std::chrono::steady_clock::now() >= *state.deadline) {
        state.aborted = true;
        return false;
    }
    return true;
}

// {
//   責務: [order_incremental_moves: 手を並べる（first を先頭にし、取る駒の価値の大きい順。同点は生成順）],
//   処理: [1: first と一致する手を先頭にする] [2: 残りは取る駒の価値の大きい順に安定ソートする],
//   引数: [position: 局面] [moves: 並べる手（変更する）] [first: 先頭にする手（無ければ空）],
//   戻り値: [],
//   副作用: [moves を並べ替える],
//   エラー: [なし]
// }
void order_incremental_moves(const Position& position, std::vector<Move>& moves, const std::optional<Move>& first) {
    const auto is_first = [&](const Move& move) {
        return first.has_value() && move.from == first->from && move.to == first->to &&
               move.drop_piece == first->drop_piece && move.promote == first->promote;
    };
    const auto captured_value = [&](const Move& move) {
        const auto& target = position.at(move.to);
        return target.empty() ? 0 : search_piece_value(target.type);
    };
    std::stable_sort(moves.begin(), moves.end(), [&](const Move& a, const Move& b) {
        const bool fa = is_first(a);
        const bool fb = is_first(b);
        if (fa != fb)
            return fa;
        return captured_value(a) > captured_value(b);
    });
}

// {
//   責務: [incremental_leaf_score: 隠れ層から手番側の評価値を求め、詰みの値を超えないよう丸める],
//   引数: [network: 重み] [accumulator: 隠れ層の値] [side: 手番],
//   戻り値: [score: 手番側の評価値],
//   副作用: [なし],
//   エラー: [なし]
// }
int incremental_leaf_score(const Network& network, const Accumulator& accumulator, const Color side) {
    constexpr int limit = alpha_beta::kMateScore / 2;
    return std::clamp(evaluate(network, accumulator, side), -limit, limit);
}

// {
//   責務: [incremental_negamax: 差分更新の隠れ層を使う negamax（αβ）で局面の評価値を求める],
//   処理: [1: ノードを数える] [2: 合法手が無ければ詰み] [3: 深さ0なら隠れ層から評価する] [4: 子ノードは apply_move で隠れ層を更新して再帰する],
//   引数: [position: 局面] [accumulator: 局面の隠れ層の値] [depth: 残りの深さ] [alpha: 下限] [beta: 上限] [ply: 根からの手数] [state: 探索の状態],
//   戻り値: [score: 手番側の評価値],
//   副作用: [state を書き換える],
//   エラー: [なし]
// }
int incremental_negamax(const Position& position, const Accumulator& accumulator, const int depth, const int alpha,
                        const int beta, const int ply, IncrementalState& state) {
    if (!enter_incremental_node(state))
        return alpha;

    auto moves = shogi::generate_legal_moves(position);
    if (moves.empty())
        return -alpha_beta::kMateScore + ply;
    if (depth == 0)
        return incremental_leaf_score(state.network, accumulator, position.side_to_move());

    order_incremental_moves(position, moves, std::nullopt);
    int best = alpha;
    for (const auto& move : moves) {
        const Position child = position.after_move(move);
        Accumulator child_accumulator = accumulator;
        apply_move(state.network, position, move, child_accumulator);
        const int score = -incremental_negamax(child, child_accumulator, depth - 1, -beta, -best, ply + 1, state);
        if (state.aborted)
            return alpha;
        if (score > best) {
            best = score;
            if (best >= beta)
                return beta;
        }
    }
    return best;
}

// {
//   責務: [IncrementalIteration: 反復の1深さの結果（手と評価値）を保持する],
//   フィールド: [best_move: 最善手] [score: 評価値]
// }
struct IncrementalIteration {
    Move best_move;
    int score = 0;
};

// {
//   責務: [incremental_search_depth: 根で1深さ分を探索し、完了すれば最善手を返す],
//   処理: [1: 前回の最善手を先頭にして並べる] [2: 手ごとに隠れ層を更新して探索する] [3: 打ち切られたら結果なし],
//   引数: [position: 根の局面] [root: 根の隠れ層] [root_moves: 根の合法手] [depth: 深さ] [pv: 前回の最善手] [state: 探索の状態] [root_extension: 根の手ごとの延長],
//   戻り値: [iteration: 完了した結果（打ち切りなら空）],
//   副作用: [state を書き換える],
//   エラー: [なし]
// }
std::optional<IncrementalIteration> incremental_search_depth(const Position& position, const Accumulator& root,
                                                             const std::vector<Move>& root_moves, const int depth,
                                                             const std::optional<Move>& pv, IncrementalState& state,
                                                             const std::function<int(const Move&)>& root_extension) {
    auto moves = root_moves;
    order_incremental_moves(position, moves, pv);

    std::optional<IncrementalIteration> result;
    int alpha = -kIncrementalInfinity;
    for (const auto& move : moves) {
        const Position child = position.after_move(move);
        Accumulator child_accumulator = root;
        apply_move(state.network, position, move, child_accumulator);
        const int extension = root_extension ? std::max(0, root_extension(move)) : 0;
        const int score = -incremental_negamax(child, child_accumulator, depth - 1 + extension, -kIncrementalInfinity,
                                               -alpha, 1, state);
        if (state.aborted)
            return std::nullopt;
        if (!result || score > result->score)
            result = IncrementalIteration{move, score};
        alpha = result->score;
    }
    return result;
}

} // namespace

alpha_beta::SearchResult search_incremental(const Network& network, const Position& position,
                                            const alpha_beta::SearchOptions& options) {
    if (options.max_depth <= 0)
        throw std::invalid_argument("max_depth must be 1 or more");
    if (options.node_limit <= 0)
        throw std::invalid_argument("node_limit must be 1 or more");
    if (options.time_limit_ms && *options.time_limit_ms <= 0)
        throw std::invalid_argument("time_limit_ms must be 1 or more");

    IncrementalState state{network, 0, static_cast<std::uint64_t>(options.node_limit), false, std::nullopt};
    if (options.time_limit_ms)
        state.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(*options.time_limit_ms);
    alpha_beta::SearchResult result;

    enter_incremental_node(state);
    Accumulator root;
    refresh_accumulator(network, position, root);

    const auto root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        result.score = -alpha_beta::kMateScore;
        result.nodes = state.nodes;
        return result;
    }

    std::optional<Move> pv;
    for (int depth = 1; depth <= options.max_depth; ++depth) {
        const auto iteration =
            incremental_search_depth(position, root, root_moves, depth, pv, state, options.root_extension);
        if (!iteration)
            break;
        pv = iteration->best_move;
        result.best_move = iteration->best_move;
        result.score = iteration->score;
        result.depth_reached = depth;
    }

    // 深さ1が完了しなかった時は、合法手の先頭を返す（汎用 αβ と同じ）。
    if (!result.best_move) {
        result.best_move = root_moves.front();
        result.score = incremental_leaf_score(network, root, position.side_to_move());
        result.depth_reached = 0;
    }
    result.nodes = state.nodes;
    return result;
}

ChoiceResult choose_move(const Network& network, const Position& position, std::int64_t time_limit_ms) {
    const TimeProfile profile = profile_for_time(time_limit_ms);
    alpha_beta::SearchOptions options;
    options.max_depth = profile.max_depth;
    options.time_limit_ms = profile.time_limit_ms;
    const alpha_beta::SearchResult result = search_incremental(network, position, options);
    return ChoiceResult{result.best_move, result.score, result.depth_reached, result.nodes, profile.name};
}

std::vector<TrainingSample> make_teacher_samples(std::uint32_t seed, int count, int plies) {
    if (count <= 0 || plies <= 0)
        throw std::invalid_argument("count and plies must be positive");
    std::mt19937 rng(seed);
    const alpha_beta::MaterialEvaluator teacher_evaluator{};
    const alpha_beta::AlphaBetaSearch teacher(teacher_evaluator);
    alpha_beta::SearchOptions options;
    options.max_depth = 2;

    std::vector<TrainingSample> samples;
    std::int64_t attempts = 0;
    const std::int64_t max_attempts = std::int64_t{count} * 100;
    while (static_cast<int>(samples.size()) < count) {
        if (++attempts > max_attempts)
            throw std::runtime_error("unable to generate enough nonterminal teacher samples");
        Position position = Position::startpos();
        bool terminal = false;
        for (int ply = 0; ply < plies; ++ply) {
            const auto legal = shogi::generate_legal_moves(position);
            if (legal.empty()) {
                terminal = true;
                break;
            }
            const std::uint64_t range = std::uint64_t{1} << 32;
            const auto size = static_cast<std::uint64_t>(legal.size());
            const auto limit = range - range % size;
            std::uint64_t draw;
            do {
                draw = rng();
            } while (draw >= limit);
            position = position.after_move(legal[static_cast<std::size_t>(draw % size)]);
        }
        if (terminal || shogi::generate_legal_moves(position).empty())
            continue;
        const alpha_beta::SearchResult result = teacher.search(position, options);
        const int target = std::clamp(result.score, -kTargetLimit, kTargetLimit);
        samples.push_back(TrainingSample{position, target});
    }
    return samples;
}

double mean_squared_error(const Network& network, const std::vector<TrainingSample>& samples) {
    if (samples.empty())
        return 0.0;
    double sum = 0.0;
    for (const auto& sample : samples)
        sum += squared_error_of(network, sample);
    return sum / static_cast<double>(samples.size());
}

TrainingReport train_network(Network& network, const std::vector<TrainingSample>& samples,
                             const TrainingOptions& options) {
    if (options.epochs <= 0 || options.output_shift <= 0 || options.feature_shift <= 0 || options.output_shift > 62 ||
        options.feature_shift > 62) {
        throw std::invalid_argument("epochs must be positive and shifts must be in 1..62");
    }
    if (samples.empty())
        throw std::invalid_argument("training samples must not be empty");
    TrainingReport report;
    report.loss_before = mean_squared_error(network, samples);
    const std::int64_t output_div = std::int64_t{1} << options.output_shift;
    const std::int64_t feature_div = std::int64_t{1} << options.feature_shift;
    std::vector<int> own_features;
    std::vector<int> other_features;

    for (int epoch = 0; epoch < options.epochs; ++epoch) {
        for (const auto& sample : samples) {
            const Position& position = sample.position;
            const Color stm = position.side_to_move();
            const int own = color_index(stm);
            const int other = 1 - own;
            Accumulator accumulator;
            refresh_accumulator(network, position, accumulator);

            // 誤差は kOutputDivisor 倍のスケールで持つ。
            const std::int64_t raw = output_raw(network, accumulator, stm);
            const std::int64_t err = raw - std::int64_t{kOutputDivisor} * sample.target;

            // 特徴層の更新量（更新前の出力重みで求め、活性化の範囲内の隠れ層だけ動かす）。
            std::array<std::int64_t, kHidden> own_grad{};
            std::array<std::int64_t, kHidden> other_grad{};
            for (int h = 0; h < kHidden; ++h) {
                const std::int32_t a = accumulator.values[own][h];
                const std::int32_t b = accumulator.values[other][h];
                if (a > 0 && a < kActivationMax)
                    own_grad[h] = err * network.output_weights[h] / feature_div;
                if (b > 0 && b < kActivationMax)
                    other_grad[h] = err * network.output_weights[kHidden + h] / feature_div;
            }
            active_features(position, stm, own_features);
            active_features(position, shogi::opposite(stm), other_features);
            for (int feature : own_features) {
                const std::size_t base = static_cast<std::size_t>(feature) * kHidden;
                for (int h = 0; h < kHidden; ++h) {
                    network.feature_weights[base + h] = clamp_weight(network.feature_weights[base + h] - own_grad[h]);
                }
            }
            for (int feature : other_features) {
                const std::size_t base = static_cast<std::size_t>(feature) * kHidden;
                for (int h = 0; h < kHidden; ++h) {
                    network.feature_weights[base + h] = clamp_weight(network.feature_weights[base + h] - other_grad[h]);
                }
            }

            // 出力層の更新（隠れ層の活性化は更新前の値を使う）。
            for (int h = 0; h < kHidden; ++h) {
                const std::int64_t a = std::clamp(accumulator.values[own][h], 0, kActivationMax);
                const std::int64_t b = std::clamp(accumulator.values[other][h], 0, kActivationMax);
                network.output_weights[h] = clamp_weight(network.output_weights[h] - err * a / output_div);
                network.output_weights[kHidden + h] =
                    clamp_weight(network.output_weights[kHidden + h] - err * b / output_div);
            }
            network.output_bias = clamp_weight(network.output_bias - err / output_div);
        }
    }
    report.loss_after = mean_squared_error(network, samples);
    return report;
}

OfficialManifest yukimura_manifest() {
    return OfficialManifest{kYukimuraId, "雪の村の死神ユキムラ", kNetworkVersion,
                            "疎特徴NNUE（整数）と反復深化αβ（応答時間の帯で深さを変える）", true};
}

} // namespace kadoka::yukimura
