#include "kadoka/yukimura/yukimura.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <istream>
#include <ostream>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

// AVX2 の計算方式は x86 の GCC / Clang でだけ有効にする。それ以外はスカラーのみ（#305）。
#if defined(__GNUC__) && (defined(__x86_64__) || defined(__i386__))
#define KADOKA_YUKIMURA_AVX2 1
#include <immintrin.h>
#else
#define KADOKA_YUKIMURA_AVX2 0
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
//   責務: [use_avx2: 計算方式の指定と CPU の対応から AVX2 を使うかを決める],
//   引数: [kernel: 計算方式],
//   戻り値: [use: AVX2 を使うなら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool use_avx2(KernelKind kernel) {
    return kernel == KernelKind::kAuto && avx2_available();
}

// {
//   責務: [add_row_scalar: 特徴1つの重みを隠れ層に符号付きで足す（スカラー）],
//   引数: [network: 重み] [feature: 特徴番号] [sign: +1 か -1] [row: 隠れ層の値],
//   戻り値: [],
//   副作用: [row を書き換える]
// }
void add_row_scalar(const Network& network, int feature, int sign, std::array<std::int32_t, kHidden>& row) {
    const std::size_t base = static_cast<std::size_t>(feature) * kHidden;
    for (int h = 0; h < kHidden; ++h)
        row[h] += sign * network.feature_weights[base + h];
}

#if KADOKA_YUKIMURA_AVX2
static_assert(kHidden % 8 == 0, "AVX2 kernel expects the hidden size to be a multiple of 8");

// {
//   責務: [add_row_avx2: 特徴1つの重みを隠れ層に符号付きで足す（AVX2、8要素ずつ）],
//   引数: [network: 重み] [feature: 特徴番号] [sign: +1 か -1] [row: 隠れ層の値],
//   戻り値: [],
//   副作用: [row を書き換える],
//   補足: [整数の加減算だけなので、スカラーと結果が完全に一致する]
// }
__attribute__((target("avx2"))) void add_row_avx2(const Network& network, int feature, int sign,
                                                  std::array<std::int32_t, kHidden>& row) {
    const std::int32_t* weights = network.feature_weights.data() + static_cast<std::size_t>(feature) * kHidden;
    std::int32_t* out = row.data();
    for (int h = 0; h < kHidden; h += 8) {
        const __m256i w = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(weights + h));
        const __m256i r = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(out + h));
        const __m256i sum = sign > 0 ? _mm256_add_epi32(r, w) : _mm256_sub_epi32(r, w);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(out + h), sum);
    }
}
#endif

// {
//   責務: [add_row: 特徴1つの重みを隠れ層に符号付きで足す。計算方式で AVX2 かスカラーを選ぶ],
//   引数: [network: 重み] [feature: 特徴番号] [sign: +1 か -1] [row: 隠れ層の値] [kernel: 計算方式],
//   戻り値: [],
//   副作用: [row を書き換える]
// }
void add_row(const Network& network, int feature, int sign, std::array<std::int32_t, kHidden>& row, KernelKind kernel) {
#if KADOKA_YUKIMURA_AVX2
    if (use_avx2(kernel)) {
        add_row_avx2(network, feature, sign, row);
        return;
    }
#endif
    add_row_scalar(network, feature, sign, row);
}

// {
//   責務: [refresh_row: 視点1つの隠れ層を全再計算する],
//   引数: [network: 重み] [position: 局面] [perspective: 視点] [row: 結果を書く先] [kernel: 計算方式],
//   戻り値: [],
//   副作用: [row を上書きする]
// }
void refresh_row(const Network& network, const Position& position, Color perspective,
                 std::array<std::int32_t, kHidden>& row, KernelKind kernel) {
    row = network.feature_bias;
    std::vector<int> features;
    active_features(position, perspective, features);
    for (int feature : features)
        add_row(network, feature, 1, row, kernel);
}

// {
//   責務: [output_raw_scalar: 出力層の内積（スケール前）を整数で求める（スカラー）],
//   処理: [1: 手番側と相手側の隠れ層を 0〜kActivationMax に丸める] [2: 出力重みとの内積にバイアスを足す],
//   引数: [network: 重み] [accumulator: 隠れ層の値] [side_to_move: 手番],
//   戻り値: [raw: kOutputDivisor で割る前の値],
//   副作用: [なし]
// }
std::int64_t output_raw_scalar(const Network& network, const Accumulator& accumulator, Color side_to_move) {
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

#if KADOKA_YUKIMURA_AVX2
// {
//   責務: [output_raw_avx2: 出力層の内積（スケール前）を AVX2 で求める（8要素ずつ、積は64bit）],
//   処理: [1: 8要素ずつ 0〜kActivationMax に丸める] [2: 32bit の積を偶数・奇数の64bit レーンで足す] [3: 最後に横に足してバイアスを足す],
//   引数: [network: 重み] [accumulator: 隠れ層の値] [side_to_move: 手番],
//   戻り値: [raw: kOutputDivisor で割る前の値],
//   副作用: [なし],
//   補足: [積と和を64bitで行うため、スカラーと結果が完全に一致する]
// }
__attribute__((target("avx2"))) std::int64_t output_raw_avx2(const Network& network, const Accumulator& accumulator,
                                                             Color side_to_move) {
    const int own = color_index(side_to_move);
    const int other = 1 - own;
    const __m256i zero = _mm256_setzero_si256();
    const __m256i max_value = _mm256_set1_epi32(kActivationMax);
    __m256i even_sum = zero; // 偶数位置の積の64bit和
    __m256i odd_sum = zero;  // 奇数位置の積の64bit和

    for (int h = 0; h < kHidden; h += 8) {
        // 手番側の視点（丸めた値と出力重み）
        const __m256i own_value =
            _mm256_loadu_si256(reinterpret_cast<const __m256i*>(accumulator.values[own].data() + h));
        const __m256i a_own = _mm256_min_epi32(_mm256_max_epi32(own_value, zero), max_value);
        const __m256i w_own = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(network.output_weights.data() + h));
        // 相手側の視点
        const __m256i other_value =
            _mm256_loadu_si256(reinterpret_cast<const __m256i*>(accumulator.values[other].data() + h));
        const __m256i a_other = _mm256_min_epi32(_mm256_max_epi32(other_value, zero), max_value);
        const __m256i w_other =
            _mm256_loadu_si256(reinterpret_cast<const __m256i*>(network.output_weights.data() + kHidden + h));

        even_sum = _mm256_add_epi64(even_sum, _mm256_mul_epi32(a_own, w_own));
        odd_sum =
            _mm256_add_epi64(odd_sum, _mm256_mul_epi32(_mm256_srli_epi64(a_own, 32), _mm256_srli_epi64(w_own, 32)));
        even_sum = _mm256_add_epi64(even_sum, _mm256_mul_epi32(a_other, w_other));
        odd_sum =
            _mm256_add_epi64(odd_sum, _mm256_mul_epi32(_mm256_srli_epi64(a_other, 32), _mm256_srli_epi64(w_other, 32)));
    }

    alignas(32) std::int64_t lanes[8];
    _mm256_storeu_si256(reinterpret_cast<__m256i*>(lanes), even_sum);
    _mm256_storeu_si256(reinterpret_cast<__m256i*>(lanes + 4), odd_sum);
    std::int64_t raw = network.output_bias;
    for (std::int64_t lane : lanes)
        raw += lane;
    return raw;
}
#endif

// {
//   責務: [output_raw: 出力層の内積（スケール前）を整数で求める。計算方式で AVX2 かスカラーを選ぶ],
//   引数: [network: 重み] [accumulator: 隠れ層の値] [side_to_move: 手番] [kernel: 計算方式],
//   戻り値: [raw: kOutputDivisor で割る前の値],
//   副作用: [なし]
// }
std::int64_t output_raw(const Network& network, const Accumulator& accumulator, Color side_to_move,
                        KernelKind kernel = KernelKind::kAuto) {
#if KADOKA_YUKIMURA_AVX2
    if (use_avx2(kernel))
        return output_raw_avx2(network, accumulator, side_to_move);
#endif
    return output_raw_scalar(network, accumulator, side_to_move);
}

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

void refresh_accumulator(const Network& network, const Position& position, Accumulator& accumulator,
                         KernelKind kernel) {
    refresh_row(network, position, Color::Black, accumulator.values[0], kernel);
    refresh_row(network, position, Color::White, accumulator.values[1], kernel);
}

bool avx2_available() {
#if KADOKA_YUKIMURA_AVX2
    static const bool supported = __builtin_cpu_supports("avx2") != 0;
    return supported;
#else
    return false;
#endif
}

void apply_move(const Network& network, const Position& before, const Move& move, Accumulator& accumulator,
                KernelKind kernel) {
    // 合法性の確認と、指した後の局面（玉が動いた視点の全再計算に使う）を得る。
    const Position after = before.after_move(move);
    const Color mover = before.side_to_move();
    const bool king_move = !move.is_drop() && before.at(*move.from).type == PieceType::King;
    const int to_index = square_index(move.to);

    for (Color perspective : {Color::Black, Color::White}) {
        auto& row = accumulator.values[color_index(perspective)];
        if (king_move && perspective == mover) {
            refresh_row(network, after, perspective, row, kernel);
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
            add_row(network, feature, sign, row, kernel);
    }
}

int evaluate(const Network& network, const Accumulator& accumulator, Color side_to_move, KernelKind kernel) {
    return static_cast<int>(output_raw(network, accumulator, side_to_move, kernel) / kOutputDivisor);
}

int evaluate_position(const Network& network, const Position& position, KernelKind kernel) {
    Accumulator accumulator;
    refresh_accumulator(network, position, accumulator, kernel);
    return evaluate(network, accumulator, position.side_to_move(), kernel);
}

void save_network(std::ostream& out, const Network& network) {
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
        weight = static_cast<std::int32_t>(read_u32(in));
    for (auto& weight : network.feature_bias)
        weight = static_cast<std::int32_t>(read_u32(in));
    for (auto& weight : network.output_weights)
        weight = static_cast<std::int32_t>(read_u32(in));
    network.output_bias = static_cast<std::int32_t>(read_u32(in));
    return network;
}

NnueEvaluator::NnueEvaluator(const Network& network) : network_(network) {}

int NnueEvaluator::evaluate(const Position& position) const {
    return kadoka::yukimura::evaluate_position(network_, position);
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

ChoiceResult choose_move(const Network& network, const Position& position, std::int64_t time_limit_ms) {
    const TimeProfile profile = profile_for_time(time_limit_ms);
    const NnueEvaluator evaluator(network);
    const alpha_beta::AlphaBetaSearch search(evaluator);
    alpha_beta::SearchOptions options;
    options.max_depth = profile.max_depth;
    options.time_limit_ms = profile.time_limit_ms;
    const alpha_beta::SearchResult result = search.search(position, options);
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
    while (static_cast<int>(samples.size()) < count) {
        Position position = Position::startpos();
        bool terminal = false;
        for (int ply = 0; ply < plies; ++ply) {
            const auto legal = shogi::generate_legal_moves(position);
            if (legal.empty()) {
                terminal = true;
                break;
            }
            position = position.after_move(legal[rng() % legal.size()]);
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
    if (options.epochs <= 0 || options.output_shift <= 0 || options.feature_shift <= 0) {
        throw std::invalid_argument("epochs and shifts must be positive");
    }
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

AdoptionReport judge_adoption(const int wins, const int losses, const int draws) {
    if (wins < 0 || losses < 0 || draws < 0)
        throw std::invalid_argument("judge_adoption: 対局数は0以上である必要があります");

    // 95% 信頼区間の z 値（両側 95% の正規分布の分位点）。
    constexpr double kZ95 = 1.96;
    // 採否の境界（同等の得点率）。
    constexpr double kBoundary = 0.5;

    AdoptionReport report{};
    report.games = wins + losses + draws;
    if (report.games == 0)
        return report;

    // 得点は勝ち 1、引き分け 0.5、負け 0。標本平均と標本の二乗平均から分散を求める。
    const double n = static_cast<double>(report.games);
    const double mean = (wins + 0.5 * draws) / n;
    const double mean_square = (wins + 0.25 * draws) / n;
    const double variance = std::max(0.0, mean_square - mean * mean);
    const double half_width = kZ95 * std::sqrt(variance / n);

    report.score_rate = mean;
    report.lower = mean - half_width;
    report.upper = mean + half_width;

    // 局数が最低局数に届かない結果は、採否の根拠にしない。
    if (report.games < kMinAdoptionGames)
        return report;

    if (report.lower > kBoundary)
        report.verdict = AdoptionVerdict::kAdopt;
    else if (report.upper < kBoundary)
        report.verdict = AdoptionVerdict::kReject;
    else
        report.verdict = AdoptionVerdict::kUndecided;
    return report;
}

} // namespace kadoka::yukimura
