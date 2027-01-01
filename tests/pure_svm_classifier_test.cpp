#undef NDEBUG
#include "kadoka/svm/svm_classifier.hpp"

#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

using namespace kadoka::shogi::svm;

namespace {

/*
{
  "責務": { "expect_throws": "関数が指定の例外型を投げることを確かめる" },
  "引数": { "body": "確かめる処理" },
  "副作用": { "状態": "例外が出なければ assert で停止する" }
}
*/
template <typename Exception, typename Body> void expect_throws(Body body) {
    bool thrown = false;
    try {
        body();
    } catch (const Exception&) {
        thrown = true;
    }
    assert(thrown);
}

/*
{
  "責務": { "separable_rows": "勝ち（+1）と負け（-1）が線形に分かれる固定の合成データを作る（#479）" },
  "処理": [
    "第 0 列は勝ちで約 +2、負けで約 -2 の値に、決まった小さなずれを足す",
    "第 1 列は勝敗と無関係な決まったずれ、第 2 列は全行で同じ定数（定数列の試験用）"
  ],
  "引数": { "count": "行数。偶数であること" },
  "戻り値": { "data": "行の列と、ラベルの列の組" }
}
*/
std::pair<std::vector<std::vector<double>>, std::vector<int>> separable_rows(std::size_t count) {
    std::vector<std::vector<double>> rows;
    std::vector<int> labels;
    for (std::size_t i = 0; i < count; ++i) {
        const bool win = i % 2 == 0;
        const double jitter = 0.1 * static_cast<double>((i * 7) % 5) - 0.2;
        const double side = 0.3 * static_cast<double>((i * 3) % 7) - 0.9;
        rows.push_back({(win ? 2.0 : -2.0) + jitter, side, 5.0});
        labels.push_back(win ? 1 : -1);
    }
    return {rows, labels};
}

/*
{
  "責務": { "test_separable_data_is_classified": "分かれるデータで、学習行と未見の行の判別が正しく、符号が勝敗と一致することを確かめる（#479）" },
  "処理": ["学習行の判別値の符号と、学習データに無い行の符号を確かめる"]
}
*/
void test_separable_data_is_classified() {
    const auto [rows, labels] = separable_rows(40);
    LinearClassifierPreset preset;
    LinearClassifierReport report;
    const LinearSvmClassifier classifier = train_linear_svm(rows, labels, preset, &report);

    for (std::size_t i = 0; i < rows.size(); ++i) {
        const double value = classifier.decision_value(rows[i]);
        assert((value > 0.0) == (labels[i] > 0));
    }
    assert(classifier.decision_value({2.5, 0.0, 5.0}) > 0.0);
    assert(classifier.decision_value({-2.5, 0.0, 5.0}) < 0.0);
    assert(report.train_rows == 40);
    assert(report.positive_rows == 20);
    assert(report.negative_rows == 20);
    assert(report.epochs_run == preset.epochs);
    assert(report.updates > 0);
}

/*
{
  "責務": { "test_same_seed_gives_same_model": "同じ行・ラベル・seed なら重みと bias が完全に一致することを確かめる（#479）" },
  "処理": ["2 回学習し、重みと bias を比べる"]
}
*/
void test_same_seed_gives_same_model() {
    const auto [rows, labels] = separable_rows(30);
    LinearClassifierPreset preset;
    preset.seed = 7;
    const LinearSvmClassifier first = train_linear_svm(rows, labels, preset);
    const LinearSvmClassifier second = train_linear_svm(rows, labels, preset);
    assert(first.bias == second.bias);
    assert(first.weights.size() == second.weights.size());
    for (std::size_t j = 0; j < first.weights.size(); ++j) {
        assert(first.weights[j] == second.weights[j]);
    }
}

/*
{
  "責務": { "test_constant_column_gets_zero_weight": "全行で同じ列の重みが 0 のままになることを確かめる（#479）" },
  "処理": ["第 2 列（定数列）の重みが 0 であることを確かめる"]
}
*/
void test_constant_column_gets_zero_weight() {
    const auto [rows, labels] = separable_rows(20);
    const LinearSvmClassifier classifier = train_linear_svm(rows, labels, LinearClassifierPreset{});
    assert(classifier.weights.size() == 3);
    assert(classifier.weights[2] == 0.0);
    assert(classifier.inference_terms() == 3);
}

/*
{
  "責務": { "test_weights_stay_inside_pegasos_ball": "学習後の |w| が 1/sqrt(lambda) 以下に収まることを確かめる（#479）" },
  "処理": ["極端に小さい lambda でも射影で半径を超えないことを確かめる"]
}
*/
void test_weights_stay_inside_pegasos_ball() {
    const auto [rows, labels] = separable_rows(20);
    LinearClassifierPreset preset;
    preset.lambda = 1e-2;
    const LinearSvmClassifier classifier = train_linear_svm(rows, labels, preset);
    double norm_squared = 0.0;
    for (const double value : classifier.weights) {
        norm_squared += value * value;
    }
    const double radius = 1.0 / std::sqrt(preset.lambda);
    assert(std::sqrt(norm_squared) <= radius + 1e-9);
}

/*
{
  "責務": { "test_training_reduces_hinge_loss": "学習後の平均 hinge 損失が、重み 0 の判別器（損失は常にマージン）より小さいことを確かめる（#479）" },
  "処理": ["マージンを 1 として、学習前後の平均 hinge 損失を比べる"]
}
*/
void test_training_reduces_hinge_loss() {
    const auto [rows, labels] = separable_rows(40);
    LinearClassifierPreset preset;
    const LinearSvmClassifier trained = train_linear_svm(rows, labels, preset);

    LinearSvmClassifier zero;
    zero.standardizer.fit(rows);
    zero.weights.assign(3, 0.0);
    zero.bias = 0.0;

    const double before = mean_hinge_loss(zero, rows, labels, preset.margin);
    const double after = mean_hinge_loss(trained, rows, labels, preset.margin);
    assert(std::abs(before - preset.margin) < 1e-12);
    assert(after < before);
}

/*
{
  "責務": { "test_invalid_inputs_are_rejected": "不正な入力と不正な preset が std::invalid_argument で拒否されることを確かめる（#479）" },
  "処理": ["空の行、件数の不一致、ラベルの不正、正負の片方だけ、preset の不正、行数の上限を確かめる"]
}
*/
void test_invalid_inputs_are_rejected() {
    const auto data = separable_rows(10);
    const auto& rows = data.first;
    const auto& labels = data.second;
    const LinearClassifierPreset preset;

    expect_throws<std::invalid_argument>([&] { train_linear_svm({}, {}, preset); });
    expect_throws<std::invalid_argument>(
        [&] { train_linear_svm(rows, std::vector<int>(labels.begin(), labels.end() - 1), preset); });

    std::vector<int> zero_label = labels;
    zero_label[0] = 0;
    expect_throws<std::invalid_argument>([&] { train_linear_svm(rows, zero_label, preset); });

    const std::vector<int> all_positive(rows.size(), 1);
    expect_throws<std::invalid_argument>([&] { train_linear_svm(rows, all_positive, preset); });

    LinearClassifierPreset bad_lambda = preset;
    bad_lambda.lambda = 0.0;
    expect_throws<std::invalid_argument>([&] { train_linear_svm(rows, labels, bad_lambda); });

    LinearClassifierPreset bad_margin = preset;
    bad_margin.margin = -1.0;
    expect_throws<std::invalid_argument>([&] { train_linear_svm(rows, labels, bad_margin); });

    LinearClassifierPreset no_epochs = preset;
    no_epochs.epochs = 0;
    expect_throws<std::invalid_argument>([&] { train_linear_svm(rows, labels, no_epochs); });

    LinearClassifierPreset small_limit = preset;
    small_limit.max_train_rows = 5;
    expect_throws<std::invalid_argument>([&] { train_linear_svm(rows, labels, small_limit); });

    const LinearSvmClassifier classifier = train_linear_svm(rows, labels, preset);
    expect_throws<std::invalid_argument>([&] { static_cast<void>(classifier.decision_value({1.0, 2.0})); });
}

} // namespace

int main() {
    test_separable_data_is_classified();
    test_same_seed_gives_same_model();
    test_constant_column_gets_zero_weight();
    test_weights_stay_inside_pegasos_ball();
    test_training_reduces_hinge_loss();
    test_invalid_inputs_are_rejected();
    return 0;
}
