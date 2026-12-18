#include "kadoka/yuki/yuki_nnue.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#if defined(__x86_64__)
#include <immintrin.h>
#endif

namespace kadoka::yuki {

using shogi::Color;
using shogi::Move;
using shogi::Piece;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

namespace {

/*
{
  "責務": {
    "kind_index": "駒種を、玉を除いた0..12の番号にする"
  },
  "処理": [
    "駒種を、玉を除いた0..12の番号にする"
  ],
  "引数": {
    "type": "駒種"
  },
  "戻り値": {
    "値": "番号。玉・空は -1"
  }
}
*/
int kind_index(PieceType type) noexcept {
    const int value = static_cast<int>(type);
    if (value >= 1 && value <= 7)
        return value - 1;
    if (value >= 9 && value <= 14)
        return value - 2;
    return -1;
}

/*
{
  "責務": {
    "unpromoted": "成駒を成る前の駒種へ戻す"
  },
  "処理": [
    "成駒を成る前の駒種へ戻す"
  ],
  "引数": {
    "type": "駒種"
  },
  "戻り値": {
    "値": "成る前の駒種"
  }
}
*/
PieceType unpromoted(PieceType type) noexcept {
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

/*
{
  "責務": {
    "oriented_square": "升を見る側の向きの0..80の番号にする（後手は180度回す）"
  },
  "処理": [
    "升を見る側の向きの0..80の番号にする（後手は180度回す）"
  ],
  "引数": {
    "square": "升",
    "viewer": "見る側"
  },
  "戻り値": {
    "値": "番号"
  }
}
*/
int oriented_square(Square square, Color viewer) noexcept {
    const int file = viewer == Color::Black ? square.file : 10 - square.file;
    const int rank = viewer == Color::Black ? square.rank : 10 - square.rank;
    return (rank - 1) * 9 + (file - 1);
}

/*
{
  "責務": {
    "find_king": "盤から指定した色の玉の升を探す"
  },
  "処理": [
    "盤から指定した色の玉の升を探す"
  ],
  "引数": {
    "position": "局面",
    "color": "色"
  },
  "戻り値": {
    "値": "升。無ければ無効な升"
  }
}
*/
Square find_king(const Position& position, Color color) noexcept {
    for (int rank = 1; rank <= 9; ++rank) {
        for (int file = 1; file <= 9; ++file) {
            const Square sq{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            const Piece& piece = position.at(sq);
            if (piece.type == PieceType::King && piece.color == color)
                return sq;
        }
    }
    return Square{};
}

/*
{
  "責務": {
    "splitmix": "擬似乱数（splitmix64）を1つ進める"
  },
  "処理": [
    "擬似乱数（splitmix64）を1つ進める"
  ],
  "引数": {
    "state": "状態"
  },
  "戻り値": {
    "値": "乱数"
  }
}
*/
std::uint64_t splitmix(std::uint64_t& state) noexcept {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": {
    "MiniJson": "重みファイルの JSON を読む最小の読み取り器（整数・文字列・配列・オブジェクトのみ）"
  }
}
*/
struct MiniJson {
    std::string_view text;
    std::size_t pos{0};

    /*
    {
      "責務": {
        "skip": "空白を読み飛ばす"
      },
      "処理": [
        "空白を読み飛ばす"
      ],
      "引数": {},
      "戻り値": []
    }
    */
    void skip() {
        while (pos < text.size() && std::isspace(static_cast<unsigned char>(text[pos])))
            ++pos;
    }
    /*
    {
      "責務": {
        "expect": "次の文字を確かめて読み進める"
      },
      "処理": [
        "次の文字を確かめて読み進める"
      ],
      "引数": {
        "ch": "期待する文字"
      },
      "戻り値": [],
      "エラー": {
        "expect": "違えば NnueError"
      }
    }
    */
    void expect(char ch) {
        skip();
        if (pos >= text.size() || text[pos] != ch)
            throw NnueError(std::string("JSON に '") + ch + "' が必要です");
        ++pos;
    }
    /*
    {
      "責務": {
        "accept": "次の文字が ch なら読み進めて true を返す"
      },
      "処理": [
        "次の文字が ch なら読み進めて true を返す"
      ],
      "引数": {
        "ch": "文字"
      },
      "戻り値": {
        "値": "読んだら true"
      }
    }
    */
    bool accept(char ch) {
        skip();
        if (pos < text.size() && text[pos] == ch) {
            ++pos;
            return true;
        }
        return false;
    }
    /*
    {
      "責務": {
        "read_string": "文字列を読む（エスケープは扱わない）"
      },
      "処理": [
        "文字列を読む（エスケープは扱わない）"
      ],
      "引数": {},
      "戻り値": {
        "値": "文字列"
      }
    }
    */
    std::string read_string() {
        expect('"');
        const std::size_t start = pos;
        while (pos < text.size() && text[pos] != '"') {
            if (text[pos] == '\\')
                throw NnueError("重みファイルの文字列にエスケープは使えません");
            ++pos;
        }
        if (pos >= text.size())
            throw NnueError("文字列が閉じていません");
        std::string out(text.substr(start, pos - start));
        ++pos;
        return out;
    }
    /*
    {
      "責務": {
        "read_int": "整数を読む"
      },
      "処理": [
        "整数を読む"
      ],
      "引数": {},
      "戻り値": {
        "値": "値"
      },
      "エラー": {
        "read_int": "整数でなければ NnueError"
      }
    }
    */
    std::int64_t read_int() {
        skip();
        std::int64_t value = 0;
        const char* first = text.data() + pos;
        const char* last = text.data() + text.size();
        const auto [ptr, ec] = std::from_chars(first, last, value);
        if (ec != std::errc{})
            throw NnueError("整数を読めません");
        pos += static_cast<std::size_t>(ptr - first);
        return value;
    }
    /*
    {
      "責務": {
        "read_int_array": "整数の配列を読んで out へ追加する"
      },
      "処理": [
        "整数の配列を読んで out へ追加する"
      ],
      "引数": {
        "out": "追加先",
        "low": "下限",
        "high": "上限"
      },
      "戻り値": []
    }
    */
    void read_int_array(std::vector<std::int64_t>& out, std::int64_t low, std::int64_t high) {
        expect('[');
        if (accept(']'))
            return;
        while (true) {
            skip();
            if (pos < text.size() && text[pos] == '[') {
                read_int_array(out, low, high);
            } else {
                const std::int64_t value = read_int();
                if (value < low || value > high)
                    throw NnueError("重みが int16 の範囲外です");
                out.push_back(value);
            }
            if (accept(']'))
                return;
            expect(',');
        }
    }
};

} // namespace

Network parse_network(std::string_view json_text) {
    MiniJson json{json_text};
    std::map<std::string, std::vector<std::int64_t>> arrays;
    std::map<std::string, std::int64_t> ints;
    std::string format;
    json.expect('{');
    if (!json.accept('}')) {
        while (true) {
            const std::string key = json.read_string();
            json.expect(':');
            json.skip();
            if (json.pos >= json_text.size())
                throw NnueError("JSON が途中で終わっています");
            const char head = json_text[json.pos];
            if (head == '"') {
                const std::string value = json.read_string();
                if (key == "format")
                    format = value;
            } else if (head == '[') {
                std::vector<std::int64_t> values;
                json.read_int_array(values, -32768, 32767);
                arrays[key] = std::move(values);
            } else {
                ints[key] = json.read_int();
            }
            if (json.accept('}'))
                break;
            json.expect(',');
        }
    }
    if (format != kNnueFormat)
        throw NnueError(std::string("format が ") + kNnueFormat + " ではありません");
    for (const char* key : {"feature_count", "hidden_size", "qa", "output_bias"}) {
        if (!ints.count(key))
            throw NnueError(std::string("項目がありません: ") + key);
    }
    for (const char* key : {"feature_weights", "feature_bias", "output_weights"}) {
        if (!arrays.count(key))
            throw NnueError(std::string("項目がありません: ") + key);
    }
    Network net;
    const std::int64_t feature_count = ints["feature_count"];
    const std::int64_t hidden = ints["hidden_size"];
    if (feature_count < 1 || feature_count > 10000000)
        throw NnueError("feature_count が範囲外です");
    if (hidden < 1 || hidden > kMaxHidden)
        throw NnueError("hidden_size が 1〜256 の範囲外です");
    if (ints["qa"] < 1 || ints["qa"] > 32767)
        throw NnueError("qa が 1〜32767 の範囲外です");
    if (ints["output_bias"] < INT32_MIN || ints["output_bias"] > INT32_MAX)
        throw NnueError("output_bias が範囲外です");
    net.feature_count = static_cast<int>(feature_count);
    net.hidden_size = static_cast<int>(hidden);
    net.qa = static_cast<int>(ints["qa"]);
    net.output_bias = static_cast<std::int32_t>(ints["output_bias"]);
    const auto to16 = [](const std::vector<std::int64_t>& src) {
        std::vector<std::int16_t> dst(src.size());
        std::transform(src.begin(), src.end(), dst.begin(),
                       [](std::int64_t v) { return static_cast<std::int16_t>(v); });
        return dst;
    };
    if (arrays["feature_weights"].size() != static_cast<std::size_t>(feature_count * hidden))
        throw NnueError("feature_weights の要素数が feature_count x hidden_size ではありません");
    if (arrays["feature_bias"].size() != static_cast<std::size_t>(hidden))
        throw NnueError("feature_bias の長さが不正です");
    if (arrays["output_weights"].size() != static_cast<std::size_t>(hidden))
        throw NnueError("output_weights の長さが不正です");
    net.feature_weights = to16(arrays["feature_weights"]);
    net.feature_bias = to16(arrays["feature_bias"]);
    net.output_weights = to16(arrays["output_weights"]);
    return net;
}

Network load_network(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw NnueError("重みファイルを開けません: " + path);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return parse_network(buffer.str());
}

Network make_seeded_network(int hidden_size, int qa, std::uint64_t seed, int range) {
    if (hidden_size < 1 || hidden_size > kMaxHidden || qa < 1 || range < 1 || range > 32767)
        throw NnueError("make_seeded_network の引数が範囲外です");
    Network net;
    net.feature_count = kFeatureCount;
    net.hidden_size = hidden_size;
    net.qa = qa;
    std::uint64_t state = seed;
    const auto draw = [&]() {
        const std::int64_t r = static_cast<std::int64_t>(splitmix(state) % static_cast<std::uint64_t>(2 * range + 1));
        return static_cast<std::int16_t>(r - range);
    };
    net.feature_weights.resize(static_cast<std::size_t>(kFeatureCount) * hidden_size);
    for (auto& w : net.feature_weights)
        w = draw();
    net.feature_bias.assign(static_cast<std::size_t>(hidden_size), static_cast<std::int16_t>(qa / 2));
    net.output_weights.resize(static_cast<std::size_t>(hidden_size));
    for (auto& w : net.output_weights)
        w = draw();
    net.output_bias = 0;
    return net;
}

int king_bucket(Square square, Color viewer) noexcept {
    const int file = viewer == Color::Black ? square.file : 10 - square.file;
    const int rank = viewer == Color::Black ? square.rank : 10 - square.rank;
    return ((file - 1) / 3) * 3 + (rank - 1) / 3;
}

int board_feature_index(Color viewer, int bucket, const Piece& piece, Square square) noexcept {
    const int kind = kind_index(piece.type);
    if (kind < 0 || bucket < 0)
        return -1;
    const int rel = piece.color == viewer ? 0 : 1;
    const int viewer_index = viewer == Color::Black ? 0 : 1;
    return ((((viewer_index * kKingBuckets + bucket) * 2 + rel) * kPieceKinds + kind) * 81) +
           oriented_square(square, viewer);
}

int piece_square_feature_index(const Piece& piece, Square square) noexcept {
    const int kind = kind_index(piece.type);
    if (kind < 0)
        return -1;
    const int color_index = piece.color == Color::Black ? 0 : 1;
    return kPieceSquareBase + (color_index * kPieceKinds + kind) * 81 + (square.rank - 1) * 9 + (square.file - 1);
}

int hand_feature_index(Color owner, PieceType type, int nth) noexcept {
    const int owner_index = owner == Color::Black ? 0 : 1;
    return kBoardFeatures + (owner_index * 7 + (static_cast<int>(type) - 1)) * 18 + (nth - 1);
}

std::vector<int> collect_features(const Position& position) {
    std::vector<int> features;
    const std::array<Square, 2> kings{find_king(position, Color::Black), find_king(position, Color::White)};
    const std::array<int, 2> buckets{kings[0].valid() ? king_bucket(kings[0], Color::Black) : -1,
                                     kings[1].valid() ? king_bucket(kings[1], Color::White) : -1};
    for (int rank = 1; rank <= 9; ++rank) {
        for (int file = 1; file <= 9; ++file) {
            const Square sq{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            const Piece& piece = position.at(sq);
            if (piece.empty())
                continue;
            if (const int psq = piece_square_feature_index(piece, sq); psq >= 0)
                features.push_back(psq);
            for (int v = 0; v < 2; ++v) {
                const int idx = board_feature_index(v == 0 ? Color::Black : Color::White, buckets[v], piece, sq);
                if (idx >= 0)
                    features.push_back(idx);
            }
        }
    }
    for (const Color owner : {Color::Black, Color::White}) {
        for (int t = 1; t <= 7; ++t) {
            const int count = position.hand_count(owner, static_cast<PieceType>(t));
            for (int n = 1; n <= count && n <= 18; ++n)
                features.push_back(hand_feature_index(owner, static_cast<PieceType>(t), n));
        }
    }
    if (position.side_to_move() == Color::White)
        features.push_back(kSideFeature);
    std::sort(features.begin(), features.end());
    return features;
}

namespace simd {

/*
{
  "責務": {
    "add_row_scalar": "累積和へ重みの行を足し引きする（スカラー版。AVX2 版の正解として使う）"
  },
  "処理": [
    "隠れ層の各要素へ sign x 重みを足す"
  ],
  "引数": {
    "acc": "累積和（int32）",
    "row": "重みの行（int16）",
    "n": "隠れ層の幅",
    "sign": "+1 か -1"
  },
  "戻り値": []
}
*/
void add_row_scalar(std::int32_t* acc, const std::int16_t* row, int n, int sign) {
    for (int i = 0; i < n; ++i)
        acc[i] += sign * row[i];
}

/*
{
  "責務": {
    "dot_scalar": "累積和を 0〜qa に切り詰めて出力重みとの内積を求める（スカラー版）"
  },
  "処理": [
    "各要素を clamp して重みを掛け、int64 で足す"
  ],
  "引数": {
    "acc": "累積和",
    "weights": "出力重み（int16）",
    "n": "隠れ層の幅",
    "qa": "切り詰めの上限"
  },
  "戻り値": {
    "値": "内積（int64）"
  }
}
*/
std::int64_t dot_scalar(const std::int32_t* acc, const std::int16_t* weights, int n, int qa) {
    std::int64_t total = 0;
    for (int i = 0; i < n; ++i)
        total += static_cast<std::int64_t>(weights[i]) * std::clamp<std::int32_t>(acc[i], 0, qa);
    return total;
}

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
#define KADOKA_YUKI_HAS_AVX2 1
/*
{
  "責務": {
    "add_row_avx2_impl": "AVX2 で累積和へ重みの行を足し引きする（8 要素ずつ。端数はスカラー）"
  },
  "処理": [
    "int16 の重みを int32 へ拡張して加減算する"
  ],
  "引数": {
    "acc": "累積和",
    "row": "重みの行",
    "n": "隠れ層の幅",
    "sign": "+1 か -1"
  },
  "戻り値": []
}
*/
__attribute__((target("avx2"))) void add_row_avx2_impl(std::int32_t* acc, const std::int16_t* row, int n, int sign) {
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        const __m256i w = _mm256_cvtepi16_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(row + i)));
        const __m256i a = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(acc + i));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(acc + i),
                            sign > 0 ? _mm256_add_epi32(a, w) : _mm256_sub_epi32(a, w));
    }
    for (; i < n; ++i)
        acc[i] += sign * row[i];
}

/*
{
  "責務": {
    "dot_avx2_impl": "AVX2 で累積和を切り詰めて出力重みとの内積を求める（8 要素ずつ。端数はスカラー）"
  },
  "処理": [
    "min/max で 0〜qa に切り詰める",
    "int32 の積（最大 32767 x 32767 で int32 に収まる）を int64 へ広げて足す"
  ],
  "引数": {
    "acc": "累積和",
    "weights": "出力重み",
    "n": "隠れ層の幅",
    "qa": "切り詰めの上限"
  },
  "戻り値": {
    "値": "内積（int64）"
  }
}
*/
__attribute__((target("avx2"))) std::int64_t dot_avx2_impl(const std::int32_t* acc, const std::int16_t* weights, int n,
                                                           int qa) {
    const __m256i zero = _mm256_setzero_si256();
    const __m256i hi = _mm256_set1_epi32(qa);
    __m256i sum = _mm256_setzero_si256();
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(acc + i));
        v = _mm256_min_epi32(_mm256_max_epi32(v, zero), hi);
        const __m256i w = _mm256_cvtepi16_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(weights + i)));
        const __m256i prod = _mm256_mullo_epi32(v, w);
        sum = _mm256_add_epi64(sum, _mm256_cvtepi32_epi64(_mm256_castsi256_si128(prod)));
        sum = _mm256_add_epi64(sum, _mm256_cvtepi32_epi64(_mm256_extracti128_si256(prod, 1)));
    }
    alignas(32) std::int64_t lanes[4];
    _mm256_store_si256(reinterpret_cast<__m256i*>(lanes), sum);
    std::int64_t total = lanes[0] + lanes[1] + lanes[2] + lanes[3];
    for (; i < n; ++i)
        total += static_cast<std::int64_t>(weights[i]) * std::clamp<std::int32_t>(acc[i], 0, qa);
    return total;
}
#endif

bool avx2_available() {
#if defined(KADOKA_YUKI_HAS_AVX2)
    static const bool available = __builtin_cpu_supports("avx2") != 0;
    return available;
#else
    return false;
#endif
}

void add_row_avx2(std::int32_t* acc, const std::int16_t* row, int n, int sign) {
#if defined(KADOKA_YUKI_HAS_AVX2)
    add_row_avx2_impl(acc, row, n, sign);
#else
    add_row_scalar(acc, row, n, sign);
#endif
}

std::int64_t dot_avx2(const std::int32_t* acc, const std::int16_t* weights, int n, int qa) {
#if defined(KADOKA_YUKI_HAS_AVX2)
    return dot_avx2_impl(acc, weights, n, qa);
#else
    return dot_scalar(acc, weights, n, qa);
#endif
}

} // namespace simd

namespace {
// SIMD の使用の切替（既定は、CPU が AVX2 に対応していれば有効）。
std::atomic<bool>& simd_flag() {
    static std::atomic<bool> flag{simd::avx2_available()};
    return flag;
}
} // namespace

bool simd_available() {
    return simd::avx2_available();
}

bool simd_enabled() {
    return simd_flag().load(std::memory_order_relaxed);
}

void set_simd_enabled(bool enabled) {
    simd_flag().store(enabled && simd::avx2_available(), std::memory_order_relaxed);
}

NnueEvaluator::NnueEvaluator(Network network) : network_(std::move(network)) {
    if (network_.hidden_size < 1 || network_.hidden_size > kMaxHidden)
        throw NnueError("hidden_size が範囲外です");
    if (network_.feature_count < kFeatureCount)
        throw NnueError("feature_count が特徴集合より小さいです");
}

void NnueEvaluator::add_row(AccumulatorState& state, int feature, int sign) const {
    const std::int16_t* row =
        network_.feature_weights.data() + static_cast<std::size_t>(feature) * network_.hidden_size;
    if (simd_enabled())
        simd::add_row_avx2(state.values.data(), row, network_.hidden_size, sign);
    else
        simd::add_row_scalar(state.values.data(), row, network_.hidden_size, sign);
}

void NnueEvaluator::toggle_piece(AccumulatorState& state, const Piece& piece, Square square, int sign) const {
    if (const int psq = piece_square_feature_index(piece, square); psq >= 0)
        add_row(state, psq, sign);
    for (int v = 0; v < 2; ++v) {
        const int idx = board_feature_index(v == 0 ? Color::Black : Color::White,
                                            state.king_bucket[static_cast<std::size_t>(v)], piece, square);
        if (idx >= 0)
            add_row(state, idx, sign);
    }
}

void NnueEvaluator::refresh(const Position& position, AccumulatorState& state) const {
    for (int i = 0; i < network_.hidden_size; ++i)
        state.values[static_cast<std::size_t>(i)] = network_.feature_bias[static_cast<std::size_t>(i)];
    const Square bk = find_king(position, Color::Black);
    const Square wk = find_king(position, Color::White);
    state.king_bucket = {bk.valid() ? king_bucket(bk, Color::Black) : -1,
                         wk.valid() ? king_bucket(wk, Color::White) : -1};
    for (const int feature : collect_features(position))
        add_row(state, feature, +1);
}

bool NnueEvaluator::apply_move(const Position& before, const Move& move, const Position& after,
                               AccumulatorState& state) const {
    const Color mover = before.side_to_move();
    const int mover_index = mover == Color::Black ? 0 : 1;
    if (!move.is_drop()) {
        const Piece moving = before.at(*move.from);
        if (moving.type == PieceType::King) {
            const int new_bucket = king_bucket(move.to, mover);
            if (new_bucket != state.king_bucket[static_cast<std::size_t>(mover_index)]) {
                refresh(after, state);
                return true;
            }
        }
    }
    if (move.is_drop()) {
        const Piece dropped{move.drop_piece, mover};
        toggle_piece(state, dropped, move.to, +1);
        const int old_count = before.hand_count(mover, move.drop_piece);
        if (old_count >= 1 && old_count <= 18)
            add_row(state, hand_feature_index(mover, move.drop_piece, old_count), -1);
    } else {
        const Piece moving = before.at(*move.from);
        const Piece captured = before.at(move.to);
        toggle_piece(state, moving, *move.from, -1);
        if (!captured.empty()) {
            toggle_piece(state, captured, move.to, -1);
            const PieceType hand_type = unpromoted(captured.type);
            const int new_count = after.hand_count(mover, hand_type);
            if (new_count >= 1 && new_count <= 18)
                add_row(state, hand_feature_index(mover, hand_type, new_count), +1);
        }
        toggle_piece(state, after.at(move.to), move.to, +1);
    }
    // 手番の特徴は「後手番のとき有効」。着手で必ず反転する。
    add_row(state, kSideFeature, mover == Color::Black ? +1 : -1);
    return false;
}

void NnueEvaluator::toggle_side(AccumulatorState& state, Color current_side) const {
    add_row(state, kSideFeature, current_side == Color::Black ? +1 : -1);
}

std::int64_t NnueEvaluator::raw_score(const AccumulatorState& state) const {
    const std::int64_t dot =
        simd_enabled()
            ? simd::dot_avx2(state.values.data(), network_.output_weights.data(), network_.hidden_size, network_.qa)
            : simd::dot_scalar(state.values.data(), network_.output_weights.data(), network_.hidden_size, network_.qa);
    return network_.output_bias + dot;
}

int NnueEvaluator::evaluate_cp(const AccumulatorState& state, Color side) const {
    const std::int64_t raw = raw_score(state);
    const std::int64_t half = network_.qa / 2;
    std::int64_t cp = (raw >= 0 ? raw + half : raw - half) / network_.qa;
    cp = std::clamp<std::int64_t>(cp, -100000, 100000);
    return static_cast<int>(side == Color::Black ? cp : -cp);
}

} // namespace kadoka::yuki
