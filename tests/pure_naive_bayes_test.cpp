#include "kadoka/naive_bayes/naive_bayes.hpp"

/*
{
  "責務": "Naive Bayes の平滑化・対数正規化・未知 bin・評価値の符号・決定性・入力検査を、合成 fixture で検証する（Issue #481）",
  "依存": ["標準ライブラリと kadoka_shogi_pure_naive_bayes"]
}
*/

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::pure_naive_bayes::FeatureSchema;
using kadoka::pure_naive_bayes::kUnknownBin;
using kadoka::pure_naive_bayes::NaiveBayesModel;
using kadoka::pure_naive_bayes::Outcome;
using kadoka::pure_naive_bayes::Posterior;
using kadoka::pure_naive_bayes::TrainingSample;

int g_failures = 0;

/*
{
  "責務": { "expect": "条件が偽なら失敗を数えて表示する" },
  "引数": { "condition": "検査する条件", "message": "失敗時の表示" }
}
*/
void expect(bool condition, const std::string& message) {
    if (!condition) {
        ++g_failures;
        std::cerr << "FAILED: " << message << "\n";
    }
}

/*
{
  "責務": { "near": "2 つの実数が許容差以内に一致するかを返す" },
  "引数": { "a": "値 1", "b": "値 2", "tolerance": "許容差" },
  "戻り値": { "close": "一致していれば true" }
}
*/
bool near(double a, double b, double tolerance = 1e-12) {
    return std::fabs(a - b) <= tolerance;
}

/*
{
  "責務": { "sums_to_one": "事後確率の和が 1 で、各値が [0,1] と有限かを返す" },
  "引数": { "p": "検査する事後確率" },
  "戻り値": { "ok": "条件を満たせば true" }
}
*/
bool sums_to_one(const Posterior& p) {
    const bool finite = std::isfinite(p.win) && std::isfinite(p.draw) && std::isfinite(p.loss);
    const bool in_range =
        p.win >= 0.0 && p.win <= 1.0 && p.draw >= 0.0 && p.draw <= 1.0 && p.loss >= 0.0 && p.loss <= 1.0;
    return finite && in_range && near(p.win + p.draw + p.loss, 1.0, 1e-9);
}

/*
{
  "責務": { "make_sample": "特徴と結果から学習サンプルを作る" },
  "引数": { "features": "特徴の bin 値", "outcome": "結果" },
  "戻り値": { "sample": "学習サンプル" }
}
*/
TrainingSample make_sample(std::vector<std::uint32_t> features, Outcome outcome) {
    TrainingSample sample;
    sample.features = std::move(features);
    sample.outcome = outcome;
    return sample;
}

/*
{
  "責務": { "test_schema_validation": "空の schema と bin 数 0 を拒否することを確かめる" },
  "処理": ["空の特徴 schema を train に渡し例外を確かめる", "bin 数 0 を train に渡し例外を確かめる"]
}
*/
void test_schema_validation() {
    bool threw_empty = false;
    try {
        (void)NaiveBayesModel::train(FeatureSchema{}, {});
    } catch (const std::invalid_argument&) {
        threw_empty = true;
    }
    expect(threw_empty, "空の特徴 schema は拒否する");

    bool threw_zero = false;
    try {
        FeatureSchema schema;
        schema.bin_counts = {2, 0};
        (void)NaiveBayesModel::train(schema, {});
    } catch (const std::invalid_argument&) {
        threw_zero = true;
    }
    expect(threw_zero, "bin 数 0 の特徴は拒否する");
}

/*
{
  "責務": { "test_laplace_hand_computed": "1 局面だけの学習で、Laplace 平滑化の値を手計算と比べる" },
  "処理": [
    "勝ち 1 件、bin 0 の特徴 1 つ（bin 数 2）で学習する",
    "事前確率は 0.5、0.25、0.25。尤度は勝ちが 2/4、引分と負けが 1/3",
    "正規化すると勝ち 0.6、引分 0.2、負け 0.2 になる"
  ]
}
*/
void test_laplace_hand_computed() {
    FeatureSchema schema;
    schema.bin_counts = {2};
    const NaiveBayesModel model = NaiveBayesModel::train(schema, {make_sample({0}, Outcome::Win)});

    const Posterior p = model.predict({0});
    expect(near(p.win, 0.6), "勝ちの事後確率が手計算の 0.6 と一致する");
    expect(near(p.draw, 0.2), "引分の事後確率が手計算の 0.2 と一致する");
    expect(near(p.loss, 0.2), "負けの事後確率が手計算の 0.2 と一致する");
    expect(near(p.value(), 0.4), "評価値は勝ち引く負けの 0.4 になる");
    expect(model.sample_count() == 1, "学習局面数が 1 になる");
}

/*
{
  "責務": { "test_synthetic_fixture": "bin ごとに結果が決まる合成データで、事後確率が結果の偏りに従うことを確かめる" },
  "処理": [
    "bin 0 は勝ち、bin 1 は負けの局面だけを学習する",
    "bin 0 の評価は勝ち寄り、bin 1 の評価は負け寄りになる",
    "評価値は符号が逆になる"
  ]
}
*/
void test_synthetic_fixture() {
    FeatureSchema schema;
    schema.bin_counts = {2};
    std::vector<TrainingSample> samples;
    for (int i = 0; i < 20; ++i) {
        samples.push_back(make_sample({0}, Outcome::Win));
        samples.push_back(make_sample({1}, Outcome::Loss));
    }
    const NaiveBayesModel model = NaiveBayesModel::train(schema, samples);

    const Posterior win_side = model.predict({0});
    const Posterior loss_side = model.predict({1});
    expect(sums_to_one(win_side), "勝ち寄りの事後確率は和が 1 になる");
    expect(sums_to_one(loss_side), "負け寄りの事後確率は和が 1 になる");
    expect(win_side.value() > 0.5, "bin 0 は評価値が正で大きい");
    expect(loss_side.value() < -0.5, "bin 1 は評価値が負で大きい");
    expect(near(win_side.value(), -loss_side.value(), 1e-12), "反対の bin は評価値の符号が反転する");
}

/*
{
  "責務": { "test_zero_frequency": "学習で一度も出ていない組み合わせでも、確率が 0 にならないことを確かめる" },
  "処理": [
    "勝ちだけを学習し、引分と負けの bin 1 は頻度 0 にする",
    "bin 1 の予測も正の確率で、和が 1 になる"
  ]
}
*/
void test_zero_frequency() {
    FeatureSchema schema;
    schema.bin_counts = {2};
    const NaiveBayesModel model = NaiveBayesModel::train(schema, {make_sample({0}, Outcome::Win)});

    const Posterior p = model.predict({1});
    expect(sums_to_one(p), "頻度 0 の bin でも和が 1 になる");
    expect(p.win > 0.0 && p.draw > 0.0 && p.loss > 0.0, "頻度 0 の bin で確率が 0 にならない");
}

/*
{
  "責務": { "test_unknown_bin": "学習で見ていない値を未知 bin として扱えることを確かめる" },
  "処理": [
    "kUnknownBin で予測し、既知の値と同様に有限で和が 1 の確率を返すことを確かめる",
    "未知 bin は学習中に出ていないので、事前確率に近い値になることを確かめる"
  ]
}
*/
void test_unknown_bin() {
    FeatureSchema schema;
    schema.bin_counts = {3};
    std::vector<TrainingSample> samples;
    for (int i = 0; i < 10; ++i) {
        samples.push_back(make_sample({0}, Outcome::Win));
    }
    const NaiveBayesModel model = NaiveBayesModel::train(schema, samples);

    const Posterior unknown = model.predict({kUnknownBin});
    expect(sums_to_one(unknown), "未知 bin の予測は和が 1 になる");
    expect(unknown.win < 1.0 && unknown.loss > 0.0, "未知 bin は勝ちに偏りきらない");
}

/*
{
  "責務": { "test_extreme_small_probability": "特徴数が多くても対数空間で NaN や 0 に潰れないことを確かめる" },
  "処理": [
    "2000 個の特徴が全て強い証拠を持つ学習データで学習する",
    "逆の証拠の入力で予測し、有限で和が 1 の確率を返すことを確かめる"
  ]
}
*/
void test_extreme_small_probability() {
    const std::size_t feature_count = 2000;
    FeatureSchema schema;
    schema.bin_counts.assign(feature_count, 2);

    std::vector<std::uint32_t> win_features(feature_count, 0);
    std::vector<std::uint32_t> loss_features(feature_count, 1);
    std::vector<TrainingSample> samples;
    for (int i = 0; i < 50; ++i) {
        samples.push_back(make_sample(win_features, Outcome::Win));
        samples.push_back(make_sample(loss_features, Outcome::Loss));
    }
    const NaiveBayesModel model = NaiveBayesModel::train(schema, samples);

    const Posterior p = model.predict(win_features);
    expect(sums_to_one(p), "多数の特徴があっても事後確率は有限で和が 1 になる");
    expect(p.win > 0.99, "強い証拠の方向に確率が寄る");
    expect(near(p.value(), p.win - p.loss, 1e-12), "評価値は win と loss の差に一致する");
}

/*
{
  "責務": { "test_label_swap_negates_value": "勝ちと負けのラベルを入れ替えた学習で評価値の符号が反転することを確かめる" },
  "処理": [
    "同じ特徴の学習データで、勝ちと負けを入れ替えたモデルを作る",
    "同じ入力の評価値が符号反転していることを確かめる"
  ]
}
*/
void test_label_swap_negates_value() {
    FeatureSchema schema;
    schema.bin_counts = {2, 3};
    std::vector<TrainingSample> samples = {
        make_sample({0, 1}, Outcome::Win),  make_sample({0, 2}, Outcome::Win), make_sample({1, 1}, Outcome::Loss),
        make_sample({1, 0}, Outcome::Draw), make_sample({0, 0}, Outcome::Win),
    };
    std::vector<TrainingSample> swapped = samples;
    for (TrainingSample& sample : swapped) {
        if (sample.outcome == Outcome::Win) {
            sample.outcome = Outcome::Loss;
        } else if (sample.outcome == Outcome::Loss) {
            sample.outcome = Outcome::Win;
        }
    }

    const NaiveBayesModel original = NaiveBayesModel::train(schema, samples);
    const NaiveBayesModel flipped = NaiveBayesModel::train(schema, swapped);
    const std::vector<std::vector<std::uint32_t>> inputs = {{0, 0}, {1, 2}, {kUnknownBin, 1}};
    for (const auto& input : inputs) {
        const double a = original.predict(input).value();
        const double b = flipped.predict(input).value();
        expect(near(a, -b, 1e-12), "ラベルを入れ替えると評価値の符号が反転する");
    }
}

/*
{
  "責務": { "test_empty_training_is_uniform": "学習データが空なら、どの入力でも一様分布になることを確かめる" },
  "処理": ["空の学習データで学習し、予測が 1/3 ずつになることを確かめる"]
}
*/
void test_empty_training_is_uniform() {
    FeatureSchema schema;
    schema.bin_counts = {2};
    const NaiveBayesModel model = NaiveBayesModel::train(schema, {});
    const Posterior p = model.predict({1});
    const double third = 1.0 / 3.0;
    expect(near(p.win, third) && near(p.draw, third) && near(p.loss, third), "空の学習データは一様分布になる");
    expect(near(p.value(), 0.0), "一様分布の評価値は 0 になる");
}

/*
{
  "責務": { "test_determinism": "同じ学習データと入力なら、学習と予測の結果が完全に一致することを確かめる" },
  "処理": ["同じデータで 2 回学習し、同じ入力の予測を比べる"]
}
*/
void test_determinism() {
    FeatureSchema schema;
    schema.bin_counts = {4, 4};
    std::vector<TrainingSample> samples;
    for (std::uint32_t i = 0; i < 30; ++i) {
        samples.push_back(make_sample({i % 4, (i * 3) % 4}, i % 3 == 0 ? Outcome::Win : Outcome::Loss));
    }
    const NaiveBayesModel first = NaiveBayesModel::train(schema, samples);
    const NaiveBayesModel second = NaiveBayesModel::train(schema, samples);
    const Posterior a = first.predict({2, 1});
    const Posterior b = second.predict({2, 1});
    expect(a.win == b.win && a.draw == b.draw && a.loss == b.loss, "同じ学習データなら予測は完全に一致する");
}

/*
{
  "責務": { "test_input_validation": "特徴数の不一致と既知 bin の範囲外を例外にすることを確かめる" },
  "処理": [
    "学習サンプルの特徴数が違えば例外にする",
    "予測の特徴数が違えば例外にする",
    "既知 bin の範囲外は例外にする（未知 bin は例外にしない）"
  ]
}
*/
void test_input_validation() {
    FeatureSchema schema;
    schema.bin_counts = {2, 2};

    bool threw_sample = false;
    try {
        (void)NaiveBayesModel::train(schema, {make_sample({0}, Outcome::Win)});
    } catch (const std::invalid_argument&) {
        threw_sample = true;
    }
    expect(threw_sample, "学習サンプルの特徴数の不一致は拒否する");

    const NaiveBayesModel model = NaiveBayesModel::train(schema, {make_sample({0, 1}, Outcome::Win)});
    bool threw_predict = false;
    try {
        (void)model.predict({0});
    } catch (const std::invalid_argument&) {
        threw_predict = true;
    }
    expect(threw_predict, "予測の特徴数の不一致は拒否する");

    bool threw_range = false;
    try {
        (void)model.predict({2, 0});
    } catch (const std::invalid_argument&) {
        threw_range = true;
    }
    expect(threw_range, "既知 bin の範囲外は拒否する");

    bool accepted_unknown = true;
    try {
        (void)model.predict({kUnknownBin, kUnknownBin});
    } catch (const std::invalid_argument&) {
        accepted_unknown = false;
    }
    expect(accepted_unknown, "未知 bin は受け入れる");
}

} // namespace

int main() {
    test_schema_validation();
    test_laplace_hand_computed();
    test_synthetic_fixture();
    test_zero_frequency();
    test_unknown_bin();
    test_extreme_small_probability();
    test_label_swap_negates_value();
    test_empty_training_is_uniform();
    test_determinism();
    test_input_validation();

    if (g_failures != 0) {
        std::cerr << g_failures << " 件の検査が失敗した\n";
        return 1;
    }
    std::cout << "pure_naive_bayes_test: all checks passed\n";
    return 0;
}
