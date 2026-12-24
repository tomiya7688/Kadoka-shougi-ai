#undef NDEBUG
#include "kadoka/pure_knn/knn_predictor.hpp"

#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

using namespace kadoka::pure_knn;

namespace {

/*
{
  "責務": { "make_sample": "1 次元の訓練データを作る" },
  "引数": {
    "x": "特徴の値",
    "target": "根視点の報酬",
    "game_id": "対局 ID"
  },
  "戻り値": { "sample": "作った訓練データ" }
}
*/
KnnSample make_sample(double x, double target, std::uint64_t game_id) {
    KnnSample sample;
    sample.features = {x};
    sample.target = target;
    sample.game_id = game_id;
    return sample;
}

/*
{
  "責務": { "near": "2 つの実数が許容誤差以内に一致するかを判定する" },
  "引数": {
    "lhs": "比較する一方の値",
    "rhs": "比較するもう一方の値"
  },
  "戻り値": { "equal": "差が 1e-9 以内なら true" }
}
*/
bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) < 1e-9;
}

/*
{
  "責務": { "test_default_config": "既定の k と epsilon が仕様どおりであることを確かめる" },
  "処理": ["k が 16、epsilon が 1e-6 であることを確認する"]
}
*/
void test_default_config() {
    const KnnConfig config;
    assert(config.k == 16);
    assert(near(config.epsilon, 1e-6));
}

/*
{
  "責務": { "test_empty_index_falls_back": "索引が空、または除外後に空なら静的評価へ fallback する" },
  "処理": [
    "空の索引は has_index=false を返す",
    "唯一の件の対局 ID を除外すると has_index=false を返す"
  ]
}
*/
void test_empty_index_falls_back() {
    const KnnPredictor empty({}, KnnConfig{});
    const std::vector<double> query{0.0};
    assert(empty.size() == 0);
    assert(!empty.predict(query).has_index);

    std::vector<KnnSample> one;
    one.push_back(make_sample(1.0, 0.5, 7));
    const KnnPredictor single(one, KnnConfig{});
    const KnnPrediction excluded = single.predict(std::vector<double>{1.0}, std::uint64_t{7});
    assert(!excluded.has_index);
    assert(excluded.neighbors_used == 0);
}

/*
{
  "責務": { "test_exact_match_uses_group_mean": "標準化後の距離 0 の群があれば、近傍数に関係なくその群の平均を使う" },
  "処理": [
    "同じ特徴の 2 件（報酬 0.2 と 0.6）の平均 0.4 を返す",
    "k=1 でも完全一致群を優先し、exact_match を true にする"
  ]
}
*/
void test_exact_match_uses_group_mean() {
    std::vector<KnnSample> samples;
    samples.push_back(make_sample(0.0, 0.2, 1));
    samples.push_back(make_sample(0.0, 0.6, 2));
    samples.push_back(make_sample(10.0, -1.0, 3));
    KnnConfig config;
    config.k = 1;
    const KnnPredictor predictor(samples, config);
    const KnnPrediction prediction = predictor.predict(std::vector<double>{0.0});
    assert(prediction.has_index);
    assert(prediction.exact_match);
    assert(prediction.neighbors_used == 2);
    assert(near(prediction.value, 0.4));
}

/*
{
  "責務": { "test_k_limits_neighbors": "k 近傍のみを使い、k より遠い件は使わない" },
  "処理": ["k=2 で近い 2 件のみを使い、遠い 1 件（報酬 -1）を含まない結果を確かめる"]
}
*/
void test_k_limits_neighbors() {
    std::vector<KnnSample> samples;
    samples.push_back(make_sample(0.0, 0.5, 1));
    samples.push_back(make_sample(1.0, 0.5, 2));
    samples.push_back(make_sample(100.0, -1.0, 3));
    KnnConfig config;
    config.k = 2;
    const KnnPredictor predictor(samples, config);
    const KnnPrediction prediction = predictor.predict(std::vector<double>{0.5});
    assert(prediction.has_index);
    assert(!prediction.exact_match);
    assert(prediction.neighbors_used == 2);
    assert(near(prediction.value, 0.5));
}

/*
{
  "責務": { "test_distance_weighting": "距離の逆数（1/(d+epsilon)）で重み付き平均を取る" },
  "処理": [
    "索引は標準化後に -1 と 1 の位置へ来る。問い合わせは 0 から等距離ではないため、非対称な 2 件を用いる",
    "期待値は w1*y1+w2*y2 を w1+w2 で割った値と一致する"
  ]
}
*/
void test_distance_weighting() {
    std::vector<KnnSample> samples;
    samples.push_back(make_sample(0.0, 1.0, 1));
    samples.push_back(make_sample(4.0, -1.0, 2));
    KnnConfig config;
    config.k = 2;
    const KnnPredictor predictor(samples, config);
    const KnnPrediction prediction = predictor.predict(std::vector<double>{1.0});
    assert(prediction.has_index);
    assert(!prediction.exact_match);
    assert(prediction.neighbors_used == 2);

    const double d1 = std::fabs(-0.5 - (-1.0));
    const double d2 = std::fabs(-0.5 - 1.0);
    const double w1 = 1.0 / (d1 + config.epsilon);
    const double w2 = 1.0 / (d2 + config.epsilon);
    const double expected = (w1 * 1.0 + w2 * -1.0) / (w1 + w2);
    assert(near(prediction.value, expected));
    assert(prediction.value > 0.0);
}

/*
{
  "責務": { "test_equal_distance_uses_index_order": "距離が同点の時は索引番号の小さい方を先に採り、k 境界で決まる" },
  "処理": [
    "-1 と 1 の位置に 2 件を置き、原点から等距離にする",
    "k=1 では索引番号の小さい件（報酬 0.5）が選ばれる",
    "並びを入れ替えると、先頭になった件（報酬 -0.5）が選ばれる"
  ]
}
*/
void test_equal_distance_uses_index_order() {
    KnnConfig config;
    config.k = 1;

    std::vector<KnnSample> forward;
    forward.push_back(make_sample(-1.0, 0.5, 1));
    forward.push_back(make_sample(1.0, -0.5, 2));
    const KnnPredictor first(forward, config);
    const KnnPrediction a = first.predict(std::vector<double>{0.0});
    assert(a.has_index);
    assert(near(a.value, 0.5));

    std::vector<KnnSample> reversed;
    reversed.push_back(make_sample(1.0, -0.5, 2));
    reversed.push_back(make_sample(-1.0, 0.5, 1));
    const KnnPredictor second(reversed, config);
    const KnnPrediction b = second.predict(std::vector<double>{0.0});
    assert(b.has_index);
    assert(near(b.value, -0.5));
}

/*
{
  "責務": { "test_sign_flip": "報酬の符号を反転すると予測値も符号が反転する" },
  "処理": ["同じ特徴で報酬を符号反転した索引を作り、予測値が逆符号になることを確かめる"]
}
*/
void test_sign_flip() {
    std::vector<KnnSample> samples;
    samples.push_back(make_sample(0.0, 0.3, 1));
    samples.push_back(make_sample(2.0, -0.7, 2));
    samples.push_back(make_sample(5.0, 0.9, 3));
    std::vector<KnnSample> flipped = samples;
    for (KnnSample& sample : flipped) {
        sample.target = -sample.target;
    }
    const KnnPredictor original(samples, KnnConfig{});
    const KnnPredictor negated(flipped, KnnConfig{});
    const std::vector<double> query{1.5};
    assert(near(original.predict(query).value, -negated.predict(query).value));
}

/*
{
  "責務": { "test_game_exclusion": "問い合わせと同じ対局の件を候補から外し、学習データの漏洩を防ぐ" },
  "処理": ["対局 1 の件を除外すると、残りの件（報酬 -1）だけで予測する"]
}
*/
void test_game_exclusion() {
    std::vector<KnnSample> samples;
    samples.push_back(make_sample(0.0, 1.0, 1));
    samples.push_back(make_sample(0.0, -1.0, 2));
    const KnnPredictor predictor(samples, KnnConfig{});
    const KnnPrediction all = predictor.predict(std::vector<double>{0.0});
    assert(near(all.value, 0.0));
    const KnnPrediction excluded = predictor.predict(std::vector<double>{0.0}, std::uint64_t{1});
    assert(excluded.has_index);
    assert(near(excluded.value, -1.0));
}

/*
{
  "責務": { "test_constant_feature_is_safe": "分散 0 の特徴でも NaN にならず、尺度 1 として扱う" },
  "処理": ["2 次元目が全件で同じ値でも、予測値が有限であることを確かめる"]
}
*/
void test_constant_feature_is_safe() {
    std::vector<KnnSample> samples;
    KnnSample a;
    a.features = {0.0, 3.0};
    a.target = 0.25;
    a.game_id = 1;
    KnnSample b;
    b.features = {1.0, 3.0};
    b.target = -0.25;
    b.game_id = 2;
    samples.push_back(a);
    samples.push_back(b);
    const KnnPredictor predictor(samples, KnnConfig{});
    const KnnPrediction prediction = predictor.predict(std::vector<double>{0.0, 3.0});
    assert(prediction.has_index);
    assert(std::isfinite(prediction.value));
    assert(near(prediction.value, 0.25));
}

/*
{
  "責務": { "test_deterministic": "同じ索引と問い合わせなら、何度呼んでも同じ結果を返す" },
  "処理": ["同じ問い合わせを 3 回予測し、値と根拠が一致することを確かめる"]
}
*/
void test_deterministic() {
    std::vector<KnnSample> samples;
    for (std::uint64_t i = 0; i < 20; ++i) {
        samples.push_back(make_sample(static_cast<double>(i % 7), static_cast<double>(i % 3) - 1.0, i));
    }
    const KnnPredictor predictor(samples, KnnConfig{});
    const std::vector<double> query{3.5};
    const KnnPrediction first = predictor.predict(query);
    for (int round = 0; round < 3; ++round) {
        const KnnPrediction again = predictor.predict(query);
        assert(again.value == first.value);
        assert(again.neighbors_used == first.neighbors_used);
        assert(again.exact_match == first.exact_match);
    }
}

/*
{
  "責務": { "test_invalid_inputs_are_rejected": "不正な設定・訓練データ・問い合わせを例外で拒否する" },
  "処理": [
    "k=0、epsilon=0、報酬 1.5、次元の不一致、索引と違う次元の問い合わせを拒否する"
  ]
}
*/
void test_invalid_inputs_are_rejected() {
    KnnConfig zero_k;
    zero_k.k = 0;
    bool thrown = false;
    try {
        const KnnPredictor bad({make_sample(0.0, 0.0, 1)}, zero_k);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);

    KnnConfig zero_eps;
    zero_eps.epsilon = 0.0;
    thrown = false;
    try {
        const KnnPredictor bad({make_sample(0.0, 0.0, 1)}, zero_eps);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);

    thrown = false;
    try {
        const KnnPredictor bad({make_sample(0.0, 1.5, 1)}, KnnConfig{});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);

    KnnSample two_dim;
    two_dim.features = {0.0, 1.0};
    two_dim.target = 0.0;
    thrown = false;
    try {
        const KnnPredictor bad({make_sample(0.0, 0.0, 1), two_dim}, KnnConfig{});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);

    const KnnPredictor ok({make_sample(0.0, 0.0, 1)}, KnnConfig{});
    thrown = false;
    try {
        (void)ok.predict(std::vector<double>{0.0, 1.0});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);
}

} /* namespace */

int main() {
    test_default_config();
    test_empty_index_falls_back();
    test_exact_match_uses_group_mean();
    test_k_limits_neighbors();
    test_distance_weighting();
    test_equal_distance_uses_index_order();
    test_sign_flip();
    test_game_exclusion();
    test_constant_feature_is_safe();
    test_deterministic();
    test_invalid_inputs_are_rejected();
    return 0;
}
