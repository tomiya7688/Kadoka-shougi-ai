#include "kadoka/hypernet_adapter/hypernet_adapter.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::hypernet_adapter {
namespace {

/*
{
  "責務": { "checked_feature_dim": "次元の加算と積が size_t に収まることを確かめる" },
  "引数": { "config": "検査する次元" },
  "戻り値": { "features": "条件特徴量の次元" },
  "エラー": { "invalid_argument": "次元が0または桁あふれする時" }
}
*/
std::size_t checked_feature_dim(const AdapterConfig& config) {
    constexpr auto max = std::numeric_limits<std::size_t>::max();
    if (config.opponent_dim == 0 || config.opening_family_count == 0 || config.target_dim == 0 ||
        config.opponent_dim > max - 4 || config.opening_family_count > max - 4 - config.opponent_dim)
        throw std::invalid_argument("hypernet adapter dimensions are invalid or overflow");
    const auto features = config.opponent_dim + config.opening_family_count + 4;
    if (config.target_dim > max / features)
        throw std::invalid_argument("hypernet adapter dimensions overflow");
    return features;
}

/*
{
  "責務": { "require_finite": "値が有限の数であることを確かめる" },
  "処理": ["有限でない値を例外で拒否する"],
  "引数": { "value": "確かめる値", "message": "失敗時の理由" },
  "戻り値": "なし",
  "エラー": { "invalid_argument": "値が NaN または無限大の時" }
}
*/
void require_finite(const double value, const char* message) {
    if (!std::isfinite(value))
        throw std::invalid_argument(message);
}

/*
{
  "責務": { "require_unit_range": "値が0以上1以下の有限値であることを確かめる" },
  "引数": { "value": "確かめる値", "message": "失敗時の理由" },
  "エラー": { "invalid_argument": "値が範囲外、または有限でない時" },
  "処理": ["値が有限で指定範囲内か検査する"],
  "戻り値": "なし"
}
*/
void require_unit_range(const double value, const char* message) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(message);
}

/*
{
  "責務": { "require_vector": "列が期待の長さで、全要素が有限であることを確かめる" },
  "引数": { "values": "確かめる列", "expected": "期待する長さ", "message": "失敗時の理由" },
  "エラー": { "invalid_argument": "長さが違う、または要素が有限でない時" },
  "処理": ["列の長さと各要素の有限性を検査する"],
  "戻り値": "なし"
}
*/
void require_vector(std::span<const double> values, const std::size_t expected, const char* message) {
    if (values.size() != expected)
        throw std::invalid_argument(message);
    for (const double value : values)
        require_finite(value, message);
}

/*
{
  "責務": { "dot": "2つの列の内積を、先頭から順に足して求める" },
  "引数": { "left": "左の列", "right": "右の列（左と同じ長さ）" },
  "戻り値": { "product": "内積" },
  "処理": ["対応する要素の積を加算する"]
}
*/
double dot(std::span<const double> left, std::span<const double> right) {
    double sum = 0.0;
    for (std::size_t i = 0; i < left.size(); ++i)
        sum += left[i] * right[i];
    return sum;
}

/*
{
  "責務": { "encode_condition": "次元の設定に従って条件を特徴量の列へ変換する。adapter と routing の両方が使う" },
  "処理": [
    "相手埋め込みの長さを確かめる",
    "局面段階・リスク・計算予算が0以上1以下か確かめる",
    "定跡系統の番号が範囲内か確かめる",
    "相手埋め込み、局面段階、定跡系統のone-hot、リスク、計算予算、定数1の順に並べる"
  ],
  "引数": { "config": "次元の設定", "condition": "変換する条件" },
  "戻り値": { "features": "feature_dim 個の特徴量" },
  "エラー": { "invalid_argument": "長さ・範囲・有限値のいずれかが不正な時" },
  "補足": ["定跡系統は one-hot で並べ、系統ごとの違いを線形モデルで表せるようにする"]
}
*/
std::vector<double> encode_condition(const AdapterConfig& config, const ConditionVector& condition) {
    if (condition.opponent_embedding.size() != config.opponent_dim)
        throw std::invalid_argument("opponent embedding length does not match the config");
    for (const double value : condition.opponent_embedding)
        require_finite(value, "opponent embedding must be finite");
    require_unit_range(condition.game_phase, "game phase must be within [0, 1]");
    require_unit_range(condition.risk_profile, "risk profile must be within [0, 1]");
    require_unit_range(condition.compute_budget, "compute budget must be within [0, 1]");
    if (condition.opening_family >= config.opening_family_count)
        throw std::invalid_argument("opening family is out of range");

    std::vector<double> features;
    features.reserve(config.opponent_dim + 1 + config.opening_family_count + 1 + 1 + 1);
    features.insert(features.end(), condition.opponent_embedding.begin(), condition.opponent_embedding.end());
    features.push_back(condition.game_phase);
    for (std::size_t family = 0; family < config.opening_family_count; ++family)
        features.push_back(family == condition.opening_family ? 1.0 : 0.0);
    features.push_back(condition.risk_profile);
    features.push_back(condition.compute_budget);
    features.push_back(1.0);
    return features;
}

} /* namespace */

HypernetAdapter::HypernetAdapter(AdapterConfig config) : config_(config) {
    if (config_.opponent_dim == 0 || config_.opening_family_count == 0 || config_.target_dim == 0)
        throw std::invalid_argument("hypernet adapter dimensions must be at least 1");
    /* 特徴量の長さは 相手埋め込み + 局面段階 + 定跡系統のone-hot + リスク + 計算予算 + 定数1 */
    feature_dim_ = checked_feature_dim(config_);
    /* 初期値は0。最初の adapter は基盤モデルと同じ挙動になる。 */
    parameters_.assign(config_.target_dim * feature_dim_, 0.0);
}

const AdapterConfig& HypernetAdapter::config() const noexcept {
    return config_;
}

std::size_t HypernetAdapter::feature_dim() const noexcept {
    return feature_dim_;
}

std::size_t HypernetAdapter::parameter_count() const noexcept {
    return parameters_.size();
}

std::size_t HypernetAdapter::memory_bytes() const noexcept {
    return parameters_.size() * sizeof(double);
}

std::span<const double> HypernetAdapter::parameters() const noexcept {
    return parameters_;
}

void HypernetAdapter::load_parameters(std::span<const double> parameters) {
    /* 要素数と有限性を先に確かめ、失敗時は生成行列を変えない */
    require_vector(parameters, parameters_.size(),
                   "adapter parameters must match target_dim x feature_dim and be finite");
    std::copy(parameters.begin(), parameters.end(), parameters_.begin());
}

namespace {

/* 保存テキストのヘッダー行。形式を変える時は版を上げる */
constexpr std::string_view kAdapterTextHeader = "kadoka.hypernet_adapter.v1";

/*
{
  "責務": { "next_line": "テキストから次の行を取り出し、読み位置を次の行の先頭へ進める" },
  "引数": { "text": "読むテキスト", "pos": "読み位置（呼び出し後は次の行の先頭）" },
  "戻り値": { "line": "改行を除いた行" },
  "エラー": { "invalid_argument": "行が LF で終わっていない時" },
  "処理": ["次のLF区切り行を取り出して位置を進める"]
}
*/
std::string_view next_line(std::string_view text, std::size_t& pos) {
    const std::size_t end = text.find('\n', pos);
    if (end == std::string_view::npos)
        throw std::invalid_argument("hypernet adapter text must end every line with LF");
    const std::string_view line = text.substr(pos, end - pos);
    pos = end + 1;
    return line;
}

/*
{
  "責務": { "parse_size_field": "「キー=10進数」の行から値を読む" },
  "引数": { "line": "読む行", "key": "期待するキー" },
  "戻り値": { "value": "読んだ非負整数" },
  "エラー": { "invalid_argument": "キーが違う、数字以外を含む、または桁あふれの時" },
  "処理": ["指定キーの10進整数を検査して読む"]
}
*/
std::size_t parse_size_field(std::string_view line, std::string_view key) {
    const std::string prefix = std::string(key) + "=";
    if (line.size() <= prefix.size() || line.substr(0, prefix.size()) != prefix)
        throw std::invalid_argument("hypernet adapter text has an unexpected field");
    std::size_t value = 0;
    for (const char c : line.substr(prefix.size())) {
        if (c < '0' || c > '9')
            throw std::invalid_argument("hypernet adapter text has a non-decimal number");
        const auto digit = static_cast<std::size_t>(c - '0');
        if (value > (std::numeric_limits<std::size_t>::max() - digit) / 10)
            throw std::invalid_argument("hypernet adapter text has an overflowing number");
        value = value * 10 + digit;
    }
    return value;
}

/*
{
  "責務": { "parse_hex_double": "16進表記（%a）の浮動小数を、全文字を使って読む" },
  "引数": { "token": "読む1行の文字列（先頭は - か 0 のみ）" },
  "戻り値": { "value": "読んだ有限の値" },
  "エラー": { "invalid_argument": "形式が不正、途中で切れている、または NaN や無限大の時" },
  "処理": ["16進の有限浮動小数点値を読む"]
}
*/
double parse_hex_double(std::string_view token) {
    const bool negative = token.starts_with('-');
    if (negative)
        token.remove_prefix(1);
    if (!token.starts_with("0x"))
        throw std::invalid_argument("hypernet adapter text must use hexadecimal values");
    token.remove_prefix(2);
    if (token.empty() || token.find('p') == std::string_view::npos)
        throw std::invalid_argument("hypernet adapter text has an invalid value");
    double value = 0.0;
    const auto result = std::from_chars(token.data(), token.data() + token.size(), value, std::chars_format::hex);
    if (result.ec != std::errc{} || result.ptr != token.data() + token.size() || !std::isfinite(value) || value < 0.0)
        throw std::invalid_argument("hypernet adapter text has an invalid value");
    return negative ? -value : value;
}

} /* namespace */

std::string serialize_adapter(const HypernetAdapter& adapter) {
    const AdapterConfig& config = adapter.config();
    std::string text;
    text += kAdapterTextHeader;
    text += '\n';
    text += "opponent_dim=" + std::to_string(config.opponent_dim) + '\n';
    text += "opening_family_count=" + std::to_string(config.opening_family_count) + '\n';
    text += "target_dim=" + std::to_string(config.target_dim) + '\n';
    text += "parameter_count=" + std::to_string(adapter.parameter_count()) + '\n';

    /* 16進表記にすると、読込後も値が1ビットも変わらない */
    char buffer[64];
    for (const double value : adapter.parameters()) {
        const auto result = std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::hex);
        if (result.ec != std::errc{})
            throw std::runtime_error("failed to format a hypernet adapter parameter");
        const bool negative = buffer[0] == '-';
        if (negative)
            text += '-';
        text += "0x";
        text.append(buffer + (negative ? 1 : 0), result.ptr);
        text += '\n';
    }
    return text;
}

HypernetAdapter deserialize_adapter(std::string_view text) {
    std::size_t pos = 0;
    if (next_line(text, pos) != kAdapterTextHeader)
        throw std::invalid_argument("unknown hypernet adapter text header");

    AdapterConfig config;
    config.opponent_dim = parse_size_field(next_line(text, pos), "opponent_dim");
    config.opening_family_count = parse_size_field(next_line(text, pos), "opening_family_count");
    config.target_dim = parse_size_field(next_line(text, pos), "target_dim");
    const std::size_t count = parse_size_field(next_line(text, pos), "parameter_count");

    /* 確保の前に次元と要素数を確かめる。巨大な次元で大量の領域を取らないため */
    if (config.opponent_dim == 0 || config.opening_family_count == 0 || config.target_dim == 0)
        throw std::invalid_argument("hypernet adapter dimensions must be at least 1");
    const std::size_t feature_dim = checked_feature_dim(config);
    if (count != config.target_dim * feature_dim)
        throw std::invalid_argument("parameter_count does not match the dimensions");
    /* 1行は少なくとも「0\n」の2文字なので、残りの文字数で要素数の上限を確かめる */
    if (count > (text.size() - pos) / 2)
        throw std::invalid_argument("hypernet adapter text is shorter than parameter_count");

    std::vector<double> parameters;
    parameters.reserve(count);
    for (std::size_t i = 0; i < count; ++i)
        parameters.push_back(parse_hex_double(next_line(text, pos)));
    if (pos != text.size())
        throw std::invalid_argument("hypernet adapter text has trailing data");

    HypernetAdapter adapter(config);
    adapter.load_parameters(parameters);
    return adapter;
}

std::vector<double> HypernetAdapter::encode(const ConditionVector& condition) const {
    return encode_condition(config_, condition);
}

std::vector<double> HypernetAdapter::generate(const ConditionVector& condition) const {
    const std::vector<double> features = encode(condition);
    std::vector<double> adapter(config_.target_dim, 0.0);
    for (std::size_t row = 0; row < config_.target_dim; ++row) {
        const std::span<const double> weights(parameters_.data() + row * feature_dim_, feature_dim_);
        adapter[row] = dot(weights, features);
    }
    return adapter;
}

double HypernetAdapter::score(const ConditionVector& condition, std::span<const double> base_weights,
                              std::span<const double> move_features) const {
    require_vector(base_weights, config_.target_dim, "base weights length does not match target_dim");
    require_vector(move_features, config_.target_dim, "move features length does not match target_dim");
    const std::vector<double> adapter = generate(condition);
    double sum = 0.0;
    for (std::size_t i = 0; i < config_.target_dim; ++i)
        sum += (base_weights[i] + adapter[i]) * move_features[i];
    return sum;
}

double HypernetAdapter::update(const ConditionVector& condition, std::span<const double> base_weights,
                               std::span<const double> move_features, const double target, const double learning_rate) {
    require_vector(base_weights, config_.target_dim, "base weights length does not match target_dim");
    require_vector(move_features, config_.target_dim, "move features length does not match target_dim");
    require_finite(target, "target must be finite");
    if (!std::isfinite(learning_rate) || learning_rate < 0.0)
        throw std::invalid_argument("learning rate must be finite and non-negative");

    const std::vector<double> features = encode(condition);
    const double error = score(condition, base_weights, move_features) - target;

    /* 正規化LMS: 特徴量のノルムの積で割るため、入力の大きさに関係なく1歩の大きさが揃う。 */
    require_finite(error, "score error must be finite");
    double feature_scale = 0.0;
    double move_scale = 0.0;
    for (double value : features)
        feature_scale = std::max(feature_scale, std::abs(value));
    for (double value : move_features)
        move_scale = std::max(move_scale, std::abs(value));
    if (move_scale == 0.0 || learning_rate == 0.0 || error == 0.0)
        return error;

    double feature_norm = 0.0;
    double move_norm = 0.0;
    for (double value : features) {
        const double scaled = value / feature_scale;
        feature_norm += scaled * scaled;
    }
    for (double value : move_features) {
        const double scaled = value / move_scale;
        move_norm += scaled * scaled;
    }
    const double step = ((learning_rate * error / feature_norm / move_norm) / feature_scale) / move_scale;
    require_finite(step, "update exceeds finite range");
    auto updated = parameters_;
    for (std::size_t row = 0; row < config_.target_dim; ++row) {
        for (std::size_t column = 0; column < feature_dim_; ++column) {
            const auto index = row * feature_dim_ + column;
            updated[index] -= step * (move_features[row] / move_scale) * (features[column] / feature_scale);
            require_finite(updated[index], "updated parameters must be finite");
        }
    }
    parameters_.swap(updated);
    return error;
}

FullModelRouter::FullModelRouter(AdapterConfig config, std::vector<ConditionVector> prototypes,
                                 std::vector<std::vector<double>> models)
    : config_(config) {
    if (config_.opponent_dim == 0 || config_.opening_family_count == 0 || config_.target_dim == 0)
        throw std::invalid_argument("hypernet adapter dimensions must be at least 1");
    if (prototypes.empty() || prototypes.size() != models.size())
        throw std::invalid_argument("prototypes and models must be non-empty and have the same count");
    for (const auto& model : models) {
        if (model.size() != config_.target_dim)
            throw std::invalid_argument("model length does not match target_dim");
        for (const double value : model)
            require_finite(value, "model weights must be finite");
    }
    prototype_features_.reserve(prototypes.size());
    for (const auto& prototype : prototypes)
        prototype_features_.push_back(encode_condition(config_, prototype));
    models_ = std::move(models);
}

std::size_t FullModelRouter::route(const ConditionVector& condition) const {
    const std::vector<double> features = encode_condition(config_, condition);
    std::size_t best = 0;
    double scale = 1.0;
    for (double value : features)
        scale = std::max(scale, std::abs(value));
    for (const auto& prototype : prototype_features_)
        for (double value : prototype)
            scale = std::max(scale, std::abs(value));
    double best_distance = std::numeric_limits<double>::infinity();
    for (std::size_t index = 0; index < prototype_features_.size(); ++index) {
        double distance = 0.0;
        for (std::size_t column = 0; column < features.size(); ++column) {
            const double diff = features[column] / scale - prototype_features_[index][column] / scale;
            distance = std::hypot(distance, diff);
        }
        /* 距離が同じなら登録順で先のモデルを残す（厳密に小さい時だけ入れ替える）。 */
        if (distance < best_distance) {
            best_distance = distance;
            best = index;
        }
    }
    return best;
}

double FullModelRouter::score(const ConditionVector& condition, std::span<const double> move_features) const {
    require_vector(move_features, config_.target_dim, "move features length does not match target_dim");
    return dot(models_[route(condition)], move_features);
}

std::size_t FullModelRouter::memory_bytes() const noexcept {
    return models_.size() * config_.target_dim * sizeof(double);
}

std::size_t FullModelRouter::model_count() const noexcept {
    return models_.size();
}

ComparisonReport compare_memory_and_speed(const HypernetAdapter& adapter, const FullModelRouter& router,
                                          std::span<const double> base_weights, std::span<const double> move_features,
                                          std::span<const ConditionVector> conditions, std::size_t repeats) {
    if (conditions.empty() || repeats == 0)
        throw std::invalid_argument("conditions must be non-empty and repeats must be at least 1");

    ComparisonReport report;
    report.adapter_bytes = adapter.memory_bytes();
    report.routing_bytes = router.memory_bytes();
    const double calls = static_cast<double>(conditions.size() * repeats);

    /* adapter の計測: 条件ごとに生成とスコア計算を行う。 */
    const auto adapter_start = std::chrono::steady_clock::now();
    for (std::size_t round = 0; round < repeats; ++round)
        for (const auto& condition : conditions)
            report.checksum += adapter.score(condition, base_weights, move_features);
    const auto adapter_end = std::chrono::steady_clock::now();
    report.adapter_ns_per_score =
        static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(adapter_end - adapter_start).count()) /
        calls;

    /* routing の計測: 同じ条件で最も近いモデルを選んでスコアを計算する。 */
    const auto routing_start = std::chrono::steady_clock::now();
    for (std::size_t round = 0; round < repeats; ++round)
        for (const auto& condition : conditions)
            report.checksum += router.score(condition, move_features);
    const auto routing_end = std::chrono::steady_clock::now();
    report.routing_ns_per_score =
        static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(routing_end - routing_start).count()) /
        calls;
    return report;
}

namespace {

/*
{
  "責務": { "games_of": "対局結果の件数から対局数を求める" },
  "引数": { "tally": "対局結果の件数" },
  "戻り値": { "games": "勝ち・引き分け・負けの合計" },
  "処理": ["対局件数を桁あふれ検査付きで合計する"]
}
*/
std::size_t games_of(const StrengthTally& tally) {
    constexpr auto max = std::numeric_limits<std::size_t>::max();
    if (tally.draws > max - tally.wins || tally.losses > max - tally.wins - tally.draws)
        throw std::invalid_argument("game count overflows");
    return tally.wins + tally.draws + tally.losses;
}

/*
{
  "責務": { "score_rate_of": "対局結果の件数から得点率を求める。対局数は1以上であること" },
  "引数": { "tally": "対局結果の件数" },
  "戻り値": { "rate": "(勝ち + 0.5 × 引き分け) ÷ 対局数" },
  "処理": ["勝ちと引き分けから得点率を計算する"]
}
*/
double score_rate_of(const StrengthTally& tally) {
    const double games = static_cast<double>(games_of(tally));
    return (static_cast<double>(tally.wins) + 0.5 * static_cast<double>(tally.draws)) / games;
}
} /* namespace */

StrengthReport compare_strength(const StrengthTally& adapter, const StrengthTally& routing) {
    if (games_of(adapter) == 0 || games_of(routing) == 0)
        throw std::invalid_argument("both sides must have at least one game");

    StrengthReport report;
    report.adapter_games = games_of(adapter);
    report.routing_games = games_of(routing);
    report.adapter_score_rate = score_rate_of(adapter);
    report.routing_score_rate = score_rate_of(routing);
    report.score_rate_difference = report.adapter_score_rate - report.routing_score_rate;
    return report;
}

} /* namespace kadoka::hypernet_adapter */
