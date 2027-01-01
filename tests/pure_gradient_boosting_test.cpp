#undef NDEBUG
#include "kadoka/gradient_boosting/gradient_boosting.hpp"

#include <cassert>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace kadoka::gradient_boosting;

namespace {

/*
{
  "責務": { "discard": "戻り値を捨てる。nodiscard の警告を避け、例外の発生だけを試すため" },
  "引数": { "value": "捨てる値" }
}
*/
template <typename Value> void discard(Value&& value) {
    static_cast<void>(value);
}

/*
{
  "責務": { "expect_throws": "関数が std::exception を投げることを確かめる" },
  "引数": { "action": "試す処理" }
}
*/
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    assert(rejected);
}

/*
{
  "責務": { "make_step_data": "合成 fixture を作る。x0 の段差と x1 の周期で目標値を決める" },
  "処理": ["100 行の格子を作り、y = 2・[x0 > 0.5] + x1 を入れる"],
  "戻り値": { "data": "特徴行列と目標値の組" }
}
*/
std::pair<Matrix, std::vector<double>> make_step_data() {
    Matrix x;
    std::vector<double> y;
    for (int i = 0; i < 100; ++i) {
        const double x0 = i / 100.0;
        const double x1 = (i % 7) / 7.0;
        x.push_back({x0, x1});
        y.push_back((x0 > 0.5 ? 2.0 : 0.0) + x1);
    }
    return {x, y};
}

/*
{
  "責務": { "variance": "目標値の母分散を求める（初期の MSE の基準）" },
  "引数": { "y": "目標値" },
  "戻り値": { "variance": "母分散" }
}
*/
double variance(const std::vector<double>& y) {
    double mean = 0.0;
    for (double value : y) {
        mean += value;
    }
    mean /= static_cast<double>(y.size());
    double sum = 0.0;
    for (double value : y) {
        sum += (value - mean) * (value - mean);
    }
    return sum / static_cast<double>(y.size());
}

/*
{
  "責務": { "test_residual_decreases": "訓練 MSE が木を足すごとに下がり、初期分散より十分小さくなることを確かめる" },
  "処理": [
    "合成 fixture で既定の設定により学習する",
    "訓練 MSE の列が単調非増加であることを確かめる",
    "最終 MSE が分散の 5% 未満であることを確かめる"
  ]
}
*/
void test_residual_decreases() {
    const auto [x, y] = make_step_data();
    GradientBoostingConfig config;
    const GradientBoostingFit fit = fit_gradient_boosting(x, y, {}, {}, config);
    assert(fit.stop_reason == "rounds_exhausted");
    assert(fit.rounds_trained == config.rounds);
    assert(fit.trees_kept == config.rounds);
    assert(fit.train_mse.size() == config.rounds + 1);
    assert(fit.heldout_mse.empty());
    for (std::size_t k = 1; k < fit.train_mse.size(); ++k) {
        assert(fit.train_mse[k] <= fit.train_mse[k - 1] + 1e-12);
    }
    assert(fit.train_mse.back() < 0.05 * variance(y));
}

/*
{
  "責務": { "test_learning_rate_scales_prediction": "shrinkage η が加算予測 base + η Σ tree(x) と第 1 ラウンドの MSE 減少に正しく効くことを確かめる（Issue #478）" },
  "処理": [
    "手で作った 2 本の同一の株（根が x0 <= 0.5 で分岐、葉 1.0 と -2.0）で予測を計算し、式の値と比べる",
    "同じ訓練データで η = 0.05 と 0.5 の 1 ラウンドを学習し、第 1 ラウンドの訓練 MSE が η に応じて下がることを確かめる",
    "η = 0.5 の第 1 ラウンドの MSE は、保存した木と η から求めた値と一致することを確かめる"
  ]
}
*/
void test_learning_rate_scales_prediction() {
    RegressionTree stump;
    stump.nodes.push_back({false, 0, 0.5, 1, 2, 0.0});
    stump.nodes.push_back({true, 0, 0.0, 0, 0, 1.0});
    stump.nodes.push_back({true, 0, 0.0, 0, 0, -2.0});
    const GradientBoostingModel hand(0.25, 0.1, 1, {stump, stump});
    assert(std::fabs(hand.predict({0.2}) - (0.25 + 0.1 * (1.0 + 1.0))) < 1e-12);
    assert(std::fabs(hand.predict({0.9}) - (0.25 + 0.1 * (-2.0 + -2.0))) < 1e-12);

    const auto [x, y] = make_step_data();
    GradientBoostingConfig small;
    small.rounds = 1;
    small.learning_rate = 0.05;
    GradientBoostingConfig large = small;
    large.learning_rate = 0.5;
    const GradientBoostingFit fit_small = fit_gradient_boosting(x, y, {}, {}, small);
    const GradientBoostingFit fit_large = fit_gradient_boosting(x, y, {}, {}, large);
    assert(fit_small.train_mse.size() == 2 && fit_large.train_mse.size() == 2);
    assert(fit_small.train_mse[1] < fit_small.train_mse[0]);
    assert(fit_large.train_mse[1] < fit_small.train_mse[1]);

    /* 保存した木と η から予測を作り直し、記録された第 1 ラウンドの MSE と比べる */
    double sum = 0.0;
    for (std::size_t i = 0; i < x.size(); ++i) {
        const double diff = fit_large.model.predict(x[i]) - y[i];
        sum += diff * diff;
    }
    assert(std::fabs(sum / static_cast<double>(x.size()) - fit_large.train_mse[1]) < 1e-12);
}

/*
{
  "責務": { "test_depth_limit_and_leaf_size": "深さ 0 は定数の木になり、深さ 1 は節 3 個以内になることを確かめる" },
  "処理": [
    "max_depth 0 で全木の節が 1 個であることを確かめる",
    "max_depth 1 で全木の節が 3 個以内であることを確かめる"
  ]
}
*/
void test_depth_limit_and_leaf_size() {
    const auto [x, y] = make_step_data();
    GradientBoostingConfig config;
    config.rounds = 5;
    config.max_depth = 0;
    const GradientBoostingFit constant = fit_gradient_boosting(x, y, {}, {}, config);
    for (const RegressionTree& tree : constant.model.trees()) {
        assert(tree.nodes.size() == 1);
    }
    config.max_depth = 1;
    const GradientBoostingFit stump = fit_gradient_boosting(x, y, {}, {}, config);
    for (const RegressionTree& tree : stump.model.trees()) {
        assert(tree.nodes.size() <= 3);
    }
}

/*
{
  "責務": { "test_early_stopping_keeps_best_trees": "検証 MSE が途絶えたら止まり、残す木数が検証 MSE の最小点になることを確かめる" },
  "処理": [
    "訓練は雑音入り、検証は素の目標値で学習する",
    "残す木数が検証 MSE の最小の添字と一致することを確かめる",
    "早期停止なら残した木数が学習した数より少ないことを確かめる"
  ]
}
*/
void test_early_stopping_keeps_best_trees() {
    const auto [x, clean] = make_step_data();
    std::vector<double> noisy;
    for (std::size_t i = 0; i < clean.size(); ++i) {
        noisy.push_back(clean[i] + (static_cast<int>((i * 37) % 11) - 5) * 0.5);
    }
    Matrix heldout_x;
    std::vector<double> heldout_y;
    for (int i = 0; i < 50; ++i) {
        const double x0 = (i + 0.5) / 50.0;
        const double x1 = (i % 5) / 5.0;
        heldout_x.push_back({x0, x1});
        heldout_y.push_back((x0 > 0.5 ? 2.0 : 0.0) + x1);
    }
    GradientBoostingConfig config;
    config.rounds = 300;
    config.patience = 5;
    const GradientBoostingFit fit = fit_gradient_boosting(x, noisy, heldout_x, heldout_y, config);
    assert(fit.heldout_mse.size() == fit.rounds_trained + 1);
    assert(fit.trees_kept <= fit.rounds_trained);
    std::size_t argmin = 0;
    for (std::size_t k = 1; k < fit.heldout_mse.size(); ++k) {
        if (fit.heldout_mse[k] < fit.heldout_mse[argmin]) {
            argmin = k;
        }
    }
    assert(fit.trees_kept == argmin);
    assert(fit.model.trees().size() == fit.trees_kept);
    if (fit.stop_reason == "early_stopped") {
        assert(fit.rounds_trained < config.rounds);
        assert(fit.trees_kept < fit.rounds_trained);
    }
}

/*
{
  "責務": { "test_constant_target_stops_at_patience": "改善の余地が無い入力は patience 回で止まり、木を残さないことを確かめる" },
  "処理": [
    "全行が同じ目標値で、検証も同じにする",
    "停止理由・学習ラウンド数・残す木数を確かめる"
  ]
}
*/
void test_constant_target_stops_at_patience() {
    Matrix x;
    std::vector<double> y;
    for (int i = 0; i < 20; ++i) {
        x.push_back({static_cast<double>(i), 1.0});
        y.push_back(0.3);
    }
    GradientBoostingConfig config;
    config.rounds = 50;
    config.patience = 3;
    const GradientBoostingFit fit = fit_gradient_boosting(x, y, x, y, config);
    assert(fit.stop_reason == "early_stopped");
    assert(fit.rounds_trained == 3);
    assert(fit.trees_kept == 0);
    assert(std::abs(fit.model.predict({4.0, 1.0}) - 0.3) < 1e-9);
}

/*
{
  "責務": { "test_deterministic": "同じ入力と設定なら学習結果のテキストと予測が完全に一致することを確かめる" },
  "処理": [
    "同じ入力で 2 回学習する",
    "テキストと予測値をビット単位で比べる"
  ]
}
*/
void test_deterministic() {
    const auto [x, y] = make_step_data();
    GradientBoostingConfig config;
    config.rounds = 30;
    const GradientBoostingFit first = fit_gradient_boosting(x, y, {}, {}, config);
    const GradientBoostingFit second = fit_gradient_boosting(x, y, {}, {}, config);
    assert(first.model.serialize() == second.model.serialize());
    for (const std::vector<double>& row : x) {
        assert(first.model.predict(row) == second.model.predict(row));
    }
}

/*
{
  "責務": { "test_serialize_round_trip": "テキスト化と復元で学習順・shrinkage・予測が保たれることを確かめる" },
  "処理": [
    "学習して保存する",
    "復元して初期値・η・木数を比べる",
    "全行の予測を比べる",
    "再保存したテキストが同じことを確かめる"
  ]
}
*/
void test_serialize_round_trip() {
    const auto [x, y] = make_step_data();
    GradientBoostingConfig config;
    config.rounds = 20;
    config.learning_rate = 0.1;
    const GradientBoostingFit fit = fit_gradient_boosting(x, y, {}, {}, config);
    const std::string text = fit.model.serialize();
    const GradientBoostingModel restored = GradientBoostingModel::deserialize(text);
    assert(restored.base() == fit.model.base());
    assert(restored.learning_rate() == 0.1);
    assert(restored.feature_count() == 2);
    assert(restored.trees().size() == fit.model.trees().size());
    for (const std::vector<double>& row : x) {
        assert(restored.predict(row) == fit.model.predict(row));
    }
    assert(restored.serialize() == text);
}

/*
{
  "責務": { "test_rejects_invalid_input": "不正な入力・設定・テキストを拒否することを確かめる" },
  "処理": [
    "空・次元違い・非有限値・η 範囲外・min_leaf と patience の 0 を試す",
    "予測の次元違いと壊れたテキストを試す"
  ]
}
*/
void test_rejects_invalid_input() {
    const auto [x, y] = make_step_data();
    expect_throws([&] { discard(fit_gradient_boosting({}, {}, {}, {}, {})); });
    expect_throws([&] { discard(fit_gradient_boosting(x, std::vector<double>(3, 0.0), {}, {}, {})); });
    Matrix ragged = x;
    ragged[5].push_back(0.0);
    expect_throws([&] { discard(fit_gradient_boosting(ragged, y, {}, {}, {})); });
    Matrix bad = x;
    bad[0][0] = std::nan("");
    expect_throws([&] { discard(fit_gradient_boosting(bad, y, {}, {}, {})); });
    expect_throws([&] { discard(fit_gradient_boosting(x, y, {{0.5, 0.5}}, {}, {})); });

    GradientBoostingConfig config;
    config.learning_rate = 0.0;
    expect_throws([&] { discard(fit_gradient_boosting(x, y, {}, {}, config)); });
    config.learning_rate = 1.5;
    expect_throws([&] { discard(fit_gradient_boosting(x, y, {}, {}, config)); });
    config = GradientBoostingConfig{};
    config.min_leaf = 0;
    expect_throws([&] { discard(fit_gradient_boosting(x, y, {}, {}, config)); });
    config = GradientBoostingConfig{};
    config.patience = 0;
    expect_throws([&] { discard(fit_gradient_boosting(x, y, x, y, config)); });

    const GradientBoostingFit fit = fit_gradient_boosting(x, y, {}, {}, GradientBoostingConfig{});
    expect_throws([&] { discard(fit.model.predict({0.5})); });
    expect_throws([&] { discard(GradientBoostingModel::deserialize("kadoka_gradient_boosting v0\n")); });
    expect_throws([&] { discard(GradientBoostingModel::deserialize(fit.model.serialize() + "extra\n")); });
    std::string truncated = fit.model.serialize();
    truncated.resize(truncated.size() / 2);
    expect_throws([&] { discard(GradientBoostingModel::deserialize(truncated)); });
}

} // namespace

int main() {
    test_residual_decreases();
    test_learning_rate_scales_prediction();
    test_depth_limit_and_leaf_size();
    test_early_stopping_keeps_best_trees();
    test_constant_target_stops_at_patience();
    test_deterministic();
    test_serialize_round_trip();
    test_rejects_invalid_input();
    return 0;
}
