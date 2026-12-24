#include "kadoka/hypernet_adapter/hypernet_adapter.hpp"

#include <chrono>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::hypernet_adapter {
namespace {

/*
{
  "責務": { "require_finite": "値が有限の数であることを確かめる" },
  "引数": { "value": "確かめる値", "message": "失敗時の理由" },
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
  "エラー": { "invalid_argument": "値が範囲外、または有限でない時" }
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
  "エラー": { "invalid_argument": "長さが違う、または要素が有限でない時" }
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
  "戻り値": { "product": "内積" }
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
    feature_dim_ = config_.opponent_dim + 1 + config_.opening_family_count + 1 + 1 + 1;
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
    const double norm_product = dot(features, features) * dot(move_features, move_features);
    if (norm_product == 0.0)
        return error;

    const double factor = learning_rate * error / norm_product;
    for (std::size_t row = 0; row < config_.target_dim; ++row) {
        const double row_step = factor * move_features[row];
        for (std::size_t column = 0; column < feature_dim_; ++column)
            parameters_[row * feature_dim_ + column] -= row_step * features[column];
    }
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
    double best_distance = std::numeric_limits<double>::infinity();
    for (std::size_t index = 0; index < prototype_features_.size(); ++index) {
        double distance = 0.0;
        for (std::size_t column = 0; column < features.size(); ++column) {
            const double diff = features[column] - prototype_features_[index][column];
            distance += diff * diff;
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
  "戻り値": { "games": "勝ち・引き分け・負けの合計" }
}
*/
std::size_t games_of(const StrengthTally& tally) {
    return tally.wins + tally.draws + tally.losses;
}

/*
{
  "責務": { "score_rate_of": "対局結果の件数から得点率を求める。対局数は1以上であること" },
  "引数": { "tally": "対局結果の件数" },
  "戻り値": { "rate": "(勝ち + 0.5 × 引き分け) ÷ 対局数" }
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
