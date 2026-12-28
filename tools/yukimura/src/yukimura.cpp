#include "kadoka/yukimura/yukimura.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/yukimura/search.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <istream>
#include <ostream>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#if (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
#define KADOKA_YUKIMURA_AVX2_PATH 1
#include <immintrin.h>
#else
#define KADOKA_YUKIMURA_AVX2_PATH 0
#endif

namespace kadoka::yukimura {

namespace {

using shogi::Color;
using shogi::Move;
using shogi::Piece;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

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
//   責務: [output_raw_scalar: 出力層の内積（スケール前）をスカラーの int64 で求める（基準の経路）],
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

#if KADOKA_YUKIMURA_AVX2_PATH
// {
//   責務: [output_raw_avx2: output_raw_scalar と同じ値を AVX2 で求める],
//   処理: [1: 8 要素ずつ 0〜kActivationMax に丸める（min/max）] [2: 偶数・奇数の 32bit 要素を _mm256_mul_epi32 で 64bit の積にする]
//   [3: 64bit の和を 4 レーンに足し、最後に横に足してバイアスを足す],
//   引数: [network: 重み] [accumulator: 隠れ層の値] [side_to_move: 手番],
//   戻り値: [raw: output_raw_scalar と完全に一致する値],
//   副作用: [なし],
//   エラー: [なし（AVX2 の対応は呼び出し側が simd_available で確かめる）]
// }
__attribute__((target("avx2"))) std::int64_t output_raw_avx2(const Network& network, const Accumulator& accumulator,
                                                             Color side_to_move) {
    const int own = color_index(side_to_move);
    const int other = 1 - own;
    const __m256i zero = _mm256_setzero_si256();
    const __m256i top = _mm256_set1_epi32(kActivationMax);
    __m256i total = _mm256_setzero_si256();
    for (int side = 0; side < 2; ++side) {
        const int view = side == 0 ? own : other;
        const int weight_offset = side == 0 ? 0 : kHidden;
        for (int base = 0; base < kHidden; base += 8) {
            __m256i act = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(accumulator.values[view].data() + base));
            act = _mm256_min_epi32(_mm256_max_epi32(act, zero), top);
            const __m256i weight = _mm256_loadu_si256(
                reinterpret_cast<const __m256i*>(network.output_weights.data() + weight_offset + base));
            // 偶数番目の要素の積（下位 32bit を符号付きで掛ける）
            const __m256i even = _mm256_mul_epi32(act, weight);
            // 奇数番目の要素を下位 32bit に移してから掛ける
            const __m256i odd = _mm256_mul_epi32(_mm256_srli_epi64(act, 32), _mm256_srli_epi64(weight, 32));
            total = _mm256_add_epi64(total, _mm256_add_epi64(even, odd));
        }
    }
    alignas(32) std::int64_t lanes[4];
    _mm256_store_si256(reinterpret_cast<__m256i*>(lanes), total);
    return network.output_bias + lanes[0] + lanes[1] + lanes[2] + lanes[3];
}
#endif

// {
//   責務: [output_raw: 利用できる経路（AVX2 かスカラー）で出力層の内積を求める],
//   処理: [1: AVX2 が使えて use_simd が true なら AVX2 の経路を使う] [2: それ以外はスカラーの経路を使う],
//   引数: [network: 重み] [accumulator: 隠れ層の値] [side_to_move: 手番] [use_simd: AVX2 を使ってよいか],
//   戻り値: [raw: kOutputDivisor で割る前の値（経路によらず同じ値）],
//   副作用: [なし]
// }
std::int64_t output_raw(const Network& network, const Accumulator& accumulator, Color side_to_move, bool use_simd) {
#if KADOKA_YUKIMURA_AVX2_PATH
    if (use_simd && simd_available())
        return output_raw_avx2(network, accumulator, side_to_move);
#endif
    (void)use_simd;
    return output_raw_scalar(network, accumulator, side_to_move);
}

// {
//   責務: [scale_output: 出力層の内積を評価値にする],
//   処理: [1: kOutputDivisor で割る] [2: ±kEvalLimit に収める],
//   引数: [raw: 出力層の内積],
//   戻り値: [score: 評価値],
//   副作用: [なし]
// }
int scale_output(std::int64_t raw) {
    return static_cast<int>(std::clamp<std::int64_t>(raw / kOutputDivisor, -kEvalLimit, kEvalLimit));
}

// {
//   責務: [read_weight: 重み1個を読み、範囲を確かめる],
//   引数: [in: 読み込み元],
//   戻り値: [weight: 読んだ重み],
//   副作用: [in を読む],
//   エラー: [途中で切れている、絶対値が kWeightLimit を超えるなら std::runtime_error]
// }
std::int32_t read_weight(std::istream& in);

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

std::int32_t read_weight(std::istream& in) {
    const auto weight = static_cast<std::int32_t>(read_u32(in));
    if (weight < -kWeightLimit || weight > kWeightLimit)
        throw std::runtime_error("network weight is out of range");
    return weight;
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
    const double prediction =
        static_cast<double>(output_raw(network, accumulator, sample.position.side_to_move(), true)) /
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

// {
//   責務: [simd_available: AVX2 の経路を使えるかを CPU の機能から判定する],
//   処理: [1: x86 の GCC/Clang なら組み込み判定で avx2 を調べる] [2: それ以外は false],
//   引数: [なし],
//   戻り値: [available: AVX2 が使えるなら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool simd_available() {
#if KADOKA_YUKIMURA_AVX2_PATH
    static const bool available = __builtin_cpu_supports("avx2") != 0;
    return available;
#else
    return false;
#endif
}

int evaluate(const Network& network, const Accumulator& accumulator, Color side_to_move) {
    return scale_output(output_raw(network, accumulator, side_to_move, true));
}

int evaluate_scalar(const Network& network, const Accumulator& accumulator, Color side_to_move) {
    return scale_output(output_raw_scalar(network, accumulator, side_to_move));
}

int evaluate_position(const Network& network, const Position& position) {
    Accumulator accumulator;
    refresh_accumulator(network, position, accumulator);
    return evaluate(network, accumulator, position.side_to_move());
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

// {
//   責務: [band_config: 応答時間の帯から探索の設定を作る],
//   処理: [1: 帯の深さを使う] [2: 時間上限を締切にする] [3: 締切の6割を次の深さを始めない目安にする（仮値 #305）],
//   引数: [profile: 帯],
//   戻り値: [config: 探索の設定]
// }
static SearchConfig band_config(const TimeProfile& profile) {
    SearchConfig config;
    config.max_depth = profile.max_depth;
    config.hard_time_ms = profile.time_limit_ms;
    config.soft_time_ms = std::max<std::int64_t>(1, profile.time_limit_ms * 6 / 10); // 仮値 #305
    return config;
}

ChoiceResult choose_move(const Network& network, const Position& position, std::int64_t time_limit_ms,
                         std::optional<std::int64_t> node_limit, const std::atomic<bool>* cancel) {
    const TimeProfile profile = profile_for_time(time_limit_ms);
    SearchConfig config = band_config(profile);
    config.cancel = cancel;
    if (node_limit)
        config.node_limit = *node_limit;
    ChoiceResult result = search_move(network, position, config);
    result.profile = profile.name;
    return result;
}

std::vector<Position> make_fixed_positions(std::uint32_t seed, int count, int plies) {
    if (count <= 0 || plies <= 0)
        throw std::invalid_argument("count and plies must be positive");
    std::mt19937 rng(seed);
    std::vector<Position> positions;
    // 合法手が尽きた局面は捨てて、件数をそろえるまで作り直す。
    while (static_cast<int>(positions.size()) < count) {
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
        positions.push_back(position);
    }
    return positions;
}

BenchmarkReport run_fixed_position_benchmark(const Network& network, std::uint32_t seed, int count, int plies,
                                             std::int64_t time_limit_ms, std::optional<std::int64_t> node_limit) {
    if (time_limit_ms <= 0)
        throw std::invalid_argument("time_limit_ms must be positive");
    const std::vector<Position> positions = make_fixed_positions(seed, count, plies);

    BenchmarkReport report;
    report.entries.reserve(positions.size());
    long long depth_sum = 0;
    for (const Position& position : positions) {
        const auto start = std::chrono::steady_clock::now();
        const ChoiceResult choice = choose_move(network, position, time_limit_ms, node_limit);
        const auto elapsed = std::chrono::steady_clock::now() - start;
        const std::int64_t elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count();

        report.entries.push_back(BenchmarkEntry{choice.depth_reached, choice.nodes, elapsed_us});
        depth_sum += choice.depth_reached;
        report.total_nodes += choice.nodes;
        report.total_elapsed_us += elapsed_us;
    }
    // positions は count 件（1 以上）なので 0 除算は起きない。
    report.mean_depth = static_cast<double>(depth_sum) / static_cast<double>(positions.size());
    if (report.total_elapsed_us > 0)
        report.nodes_per_second =
            static_cast<double>(report.total_nodes) * 1000000.0 / static_cast<double>(report.total_elapsed_us);
    return report;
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
            const std::int64_t raw = output_raw(network, accumulator, stm, true);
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

// {
//   責務: [judge_comparison: 新版の対局結果を勝率の95%信頼区間で判定する（Issue #305 の統計判定の規則）],
//   処理: [1: 件数が負なら拒否する] [2: 対局数が 0 なら局数不足として返す] [3: 勝率と Wilson の95%信頼区間を求める]
//   [4: 対局数が kMinComparisonGames 未満なら局数不足] [5: 区間の下限が0.5を超えれば新版が良い、上限が0.5未満なら新版が悪い、それ以外は決められない],
//   引数: [wins: 新版の勝ち数] [draws: 引き分け数] [losses: 新版の負け数],
//   戻り値: [judgement: 集計・区間・判定],
//   副作用: [なし],
//   エラー: [いずれかの件数が負なら std::invalid_argument]
// }
ComparisonJudgement judge_comparison(const int wins, const int draws, const int losses) {
    if (wins < 0 || draws < 0 || losses < 0)
        throw std::invalid_argument("comparison counts must not be negative");

    ComparisonJudgement judgement;
    judgement.games = wins + draws + losses;
    if (judgement.games == 0) {
        judgement.verdict = ComparisonVerdict::insufficient_games;
        return judgement;
    }

    // 95% の両側に対応する標準正規分布の分位点。
    constexpr double z = 1.959963984540054;
    const double n = static_cast<double>(judgement.games);
    const double p = (static_cast<double>(wins) + 0.5 * static_cast<double>(draws)) / n;
    const double z2 = z * z;
    const double denominator = 1.0 + z2 / n;
    const double center = (p + z2 / (2.0 * n)) / denominator;
    const double half_width = z * std::sqrt(p * (1.0 - p) / n + z2 / (4.0 * n * n)) / denominator;

    judgement.win_rate = p;
    judgement.ci_low = std::max(0.0, center - half_width);
    judgement.ci_high = std::min(1.0, center + half_width);

    if (judgement.games < kMinComparisonGames)
        judgement.verdict = ComparisonVerdict::insufficient_games;
    else if (judgement.ci_low > 0.5)
        judgement.verdict = ComparisonVerdict::new_better;
    else if (judgement.ci_high < 0.5)
        judgement.verdict = ComparisonVerdict::new_worse;
    else
        judgement.verdict = ComparisonVerdict::undecided;
    return judgement;
}

MatchTally play_same_compute_match(const Network& new_network, const Network& old_network,
                                   const MatchOptions& options) {
    if (options.games < 2 || options.games % 2 != 0)
        throw std::invalid_argument("games must be a positive even number");
    if (options.opening_plies <= 0 || options.max_plies <= 0 || options.time_limit_ms <= 0 || options.node_limit <= 0)
        throw std::invalid_argument("match limits must be positive");

    const std::vector<Position> openings = make_fixed_positions(options.seed, options.games / 2, options.opening_plies);
    MatchTally tally;
    for (const Position& opening : openings) {
        for (const Color new_color : {Color::Black, Color::White}) {
            std::vector<Position> history{opening};
            std::optional<Color> winner;
            for (int ply = 0;; ++ply) {
                const Position& position = history.back();
                if (shogi::generate_legal_moves(position).empty()) {
                    winner = shogi::opposite(position.side_to_move());
                    break;
                }
                if (ply == options.max_plies)
                    break;
                const bool new_side = position.side_to_move() == new_color;
                SearchConfig config = band_config(profile_for_time(options.time_limit_ms));
                config.node_limit = options.node_limit;
                config.features = new_side ? options.new_features : options.old_features;
                config.cancel = options.cancel;
                config.history.assign(history.begin(), history.end() - 1);
                const ChoiceResult choice = search_move(new_side ? new_network : old_network, position, config);
                if (options.cancel != nullptr && options.cancel->load())
                    return tally;
                // 合法手がある局面では search_move は必ず手を返す。
                Position next = position.after_move(*choice.best_move);
                history.push_back(std::move(next));
                const shogi::RepetitionStatus status = shogi::adjudicate_repetition(history).status;
                if (status == shogi::RepetitionStatus::None)
                    continue;
                if (status == shogi::RepetitionStatus::BlackLosesPerpetualCheck)
                    winner = Color::White;
                else if (status == shogi::RepetitionStatus::WhiteLosesPerpetualCheck)
                    winner = Color::Black;
                break;
            }
            if (!winner)
                ++tally.draws;
            else if (*winner == new_color)
                ++tally.wins;
            else
                ++tally.losses;
        }
    }
    return tally;
}

OfficialManifest yukimura_manifest() {
    return OfficialManifest{kYukimuraId, "雪の村の死神ユキムラ", kNetworkVersion,
                            "疎特徴NNUE（整数）と反復深化αβ（応答時間の帯で深さを変える）", true};
}

} // namespace kadoka::yukimura
