#undef NDEBUG
#include "kadoka/amber_forest/amber_forest.hpp"

#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace kadoka::amber_forest;
using kadoka::gradient_boosting::GradientBoostingConfig;
using kadoka::gradient_boosting::Matrix;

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
  "責務": { "expect_invalid": "関数が std::invalid_argument を投げることを確かめる" },
  "引数": { "action": "実行する処理" },
  "副作用": { "例外": "期待と違う場合は assert で止める" }
}
*/
template <typename Action> void expect_invalid(Action action) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);
}

/*
{
  "責務": { "small_config": "テスト用の小さな木の設定を返す" },
  "戻り値": { "config": "木数 20、η 0.5、深さ 2、葉の最小 1、patience 5 の設定" }
}
*/
GradientBoostingConfig small_config() {
    GradientBoostingConfig config;
    config.rounds = 20;
    config.learning_rate = 0.5;
    config.max_depth = 2;
    config.min_leaf = 1;
    config.patience = 5;
    return config;
}

/*
{
  "責務": { "make_samples": "特徴 0 が 0 なら勝ち、1 なら負けになる WDL と、特徴が大きいほど良い候補順位のデータを作る" },
  "戻り値": { "samples": "訓練データ（検証なし）" }
}
*/
AmberForestSamples make_samples() {
    AmberForestSamples samples;
    for (int i = 0; i < 8; ++i) {
        samples.wdl_x.push_back({0.0});
        samples.wdl_outcome.push_back(0);
        samples.wdl_x.push_back({1.0});
        samples.wdl_outcome.push_back(2);
    }
    for (int i = 0; i < 4; ++i) {
        samples.rank_x.push_back({0.0});
        samples.rank_target.push_back(0.0);
        samples.rank_x.push_back({1.0});
        samples.rank_target.push_back(1.0);
        samples.rank_x.push_back({2.0});
        samples.rank_target.push_back(2.0);
    }
    return samples;
}

/*
{
  "責務": { "test_wdl_separates_outcomes": "WDL の確率が和 1 で、学習した結果の向きに傾くことを確かめる" }
}
*/
void test_wdl_separates_outcomes() {
    const AmberForestFit fit = train_amber_forest(make_samples(), small_config());
    const WdlOutput win_side = fit.model.predict_wdl({0.0});
    const WdlOutput loss_side = fit.model.predict_wdl({1.0});
    assert(std::abs(win_side.win + win_side.draw + win_side.loss - 1.0) < 1e-12);
    assert(std::abs(loss_side.win + loss_side.draw + loss_side.loss - 1.0) < 1e-12);
    assert(win_side.win > win_side.loss);
    assert(loss_side.loss > loss_side.win);
    assert(win_side.win >= 0.0 && win_side.draw >= 0.0 && win_side.loss >= 0.0);
    assert(fit.wdl_fits.size() == 3);
}

/*
{
  "責務": { "test_select_move_picks_best_and_ties_to_first": "順位スコアが最大の候補を選び、同点なら添字が小さい候補を選ぶ" }
}
*/
void test_select_move_picks_best_and_ties_to_first() {
    const AmberForestFit fit = train_amber_forest(make_samples(), small_config());
    assert(fit.model.select_move({{1.0}, {0.0}, {2.0}}) == 2);
    assert(fit.model.select_move({{2.0}, {1.0}}) == 0);

    AmberForestSamples flat = make_samples();
    for (double& target : flat.rank_target) {
        target = 0.0;
    }
    const AmberForestFit tie = train_amber_forest(flat, small_config());
    assert(tie.model.select_move({{0.0}, {1.0}, {2.0}}) == 0);
}

/*
{
  "責務": { "test_serialize_round_trip_is_exact": "テキストへ保存して戻した後、WDL と順位の予測がビット単位で一致することを確かめる" }
}
*/
void test_serialize_round_trip_is_exact() {
    const AmberForestFit fit = train_amber_forest(make_samples(), small_config());
    const std::string text = fit.model.serialize();
    const AmberForestModel restored = AmberForestModel::deserialize(text);
    assert(restored.serialize() == text);
    for (const double x : {0.0, 0.5, 1.0, 2.0}) {
        const WdlOutput before = fit.model.predict_wdl({x});
        const WdlOutput after = restored.predict_wdl({x});
        assert(before.win == after.win && before.draw == after.draw && before.loss == after.loss);
        assert(fit.model.predict_rank({x}) == restored.predict_rank({x}));
    }
}

/*
{
  "責務": { "test_training_is_deterministic": "同じ入力から同じテキストのモデルができることを確かめる" }
}
*/
void test_training_is_deterministic() {
    const std::string first = train_amber_forest(make_samples(), small_config()).model.serialize();
    const std::string second = train_amber_forest(make_samples(), small_config()).model.serialize();
    assert(first == second);
}

/*
{
  "責務": { "test_invalid_inputs_are_rejected": "空の入力、件数の不一致、範囲外の結果、壊れたテキスト、空の候補を拒否することを確かめる" }
}
*/
void test_invalid_inputs_are_rejected() {
    AmberForestSamples empty_wdl = make_samples();
    empty_wdl.wdl_x.clear();
    empty_wdl.wdl_outcome.clear();
    expect_invalid([&] { discard(train_amber_forest(empty_wdl, small_config())); });

    AmberForestSamples mismatch = make_samples();
    mismatch.rank_target.pop_back();
    expect_invalid([&] { discard(train_amber_forest(mismatch, small_config())); });

    AmberForestSamples bad_outcome = make_samples();
    bad_outcome.wdl_outcome[0] = 3;
    expect_invalid([&] { discard(train_amber_forest(bad_outcome, small_config())); });

    const AmberForestFit fit = train_amber_forest(make_samples(), small_config());
    const std::string text = fit.model.serialize();
    expect_invalid([&] { discard(AmberForestModel::deserialize("amber_forest v2\n")); });
    expect_invalid([&] { discard(AmberForestModel::deserialize(text + "extra\n")); });
    expect_invalid([&] { discard(AmberForestModel::deserialize(text.substr(0, text.size() - 1))); });
    expect_invalid([&] { discard(fit.model.select_move(Matrix{})); });
}

/*
{
  "責務": { "test_wdl_temperature": "温度 1 は恒等、温度の適用は和 1 を保ち、校正の温度は尤度を最小にする候補を選ぶ（Issue #559）" },
  "処理": [
    "温度 1 は入力をそのまま返すことを確かめる",
    "温度 4 で一様に近づき、温度 0.25 で尖ることを確かめる",
    "結果に合わせた予測が過信なら、校正の温度は 1 より大きくなることを確かめる"
  ]
}
*/
void test_wdl_temperature() {
    const WdlOutput raw{0.6, 0.3, 0.1};
    const WdlOutput same = apply_wdl_temperature(raw, 1.0);
    assert(std::abs(same.win - 0.6) < 1e-12 && std::abs(same.draw - 0.3) < 1e-12 && std::abs(same.loss - 0.1) < 1e-12);

    const WdlOutput soft = apply_wdl_temperature(raw, 4.0);
    const WdlOutput sharp = apply_wdl_temperature(raw, 0.25);
    assert(std::abs(soft.win + soft.draw + soft.loss - 1.0) < 1e-12);
    assert(std::abs(sharp.win + sharp.draw + sharp.loss - 1.0) < 1e-12);
    assert(sharp.win > raw.win && soft.win < raw.win);

    const WdlOutput zero = apply_wdl_temperature(WdlOutput{0.0, 0.0, 0.0}, 1.0);
    assert(std::abs(zero.win - 1.0 / 3.0) < 1e-12 && std::abs(zero.loss - 1.0 / 3.0) < 1e-12);

    // 予測が結果より自信過剰（常に 0.9 の勝ち）なら、温度は 1 より大きくなる
    std::vector<WdlOutput> heldout;
    std::vector<int> outcome;
    for (int row = 0; row < 20; ++row) {
        heldout.push_back(WdlOutput{0.9, 0.05, 0.05});
        outcome.push_back(row < 12 ? 0 : 2);
    }
    const double temperature = fit_wdl_temperature(heldout, outcome);
    assert(temperature > 1.0);
    assert(fit_wdl_temperature(heldout, outcome) == temperature);
}

/*
{
  "責務": { "test_isotonic_regression": "等張回帰が非減少な階段関数になり、同じ値の行をまとめ、既知の解と一致することを確かめる（Issue #559）" },
  "処理": [
    "スコア 1, 2, 3, 4 の目標 1, 0, 0, 1 は、1/3 の区間と 1 の区間に併合されることを確かめる",
    "同じスコアの行は平均にまとめられることを確かめる",
    "不正な入力を拒否することを確かめる"
  ]
}
*/
void test_isotonic_regression() {
    const IsotonicFit fit = fit_isotonic({1.0, 2.0, 3.0, 4.0}, {1.0, 0.0, 0.0, 1.0});
    assert(fit.knot_score.size() == 2 && fit.knot_value.size() == 2);
    assert(std::abs(fit.knot_value[0] - 1.0 / 3.0) < 1e-12 && std::abs(fit.knot_value[1] - 1.0) < 1e-12);
    assert(std::abs(apply_isotonic(fit, 0.0) - 1.0 / 3.0) < 1e-12);
    assert(std::abs(apply_isotonic(fit, 3.9) - 1.0 / 3.0) < 1e-12);
    assert(std::abs(apply_isotonic(fit, 4.0) - 1.0) < 1e-12);
    assert(std::abs(apply_isotonic(fit, 9.0) - 1.0) < 1e-12);

    // 同じスコアの行は平均にまとめる
    const IsotonicFit tied = fit_isotonic({1.0, 1.0, 2.0}, {0.0, 1.0, 1.0});
    assert(tied.knot_score.size() == 2);
    assert(std::abs(tied.knot_value[0] - 0.5) < 1e-12 && std::abs(tied.knot_value[1] - 1.0) < 1e-12);

    // 任意の入力で値は非減少になる
    const IsotonicFit noisy = fit_isotonic({0.1, 0.5, 0.2, 0.9, 0.7}, {1.0, 0.0, 1.0, 0.0, 1.0});
    double previous = -1.0;
    for (int step = 0; step <= 20; ++step) {
        const double value = apply_isotonic(noisy, step / 20.0);
        assert(value >= previous);
        previous = value;
    }

    expect_invalid([&] { discard(fit_isotonic({}, {})); });
    expect_invalid([&] { discard(fit_isotonic({1.0}, {1.0, 0.0})); });
    expect_invalid([&] { discard(fit_isotonic({std::nan("")}, {1.0})); });
    expect_invalid([&] { discard(apply_isotonic(IsotonicFit{}, 0.0)); });
}

/*
{
  "責務": { "test_wdl_isotonic": "WDL の one-vs-rest 等張回帰が既知の解と一致し、出力の和が 1 になり、不正入力を拒否することを検証する（Issue #559）" },
  "処理": [
    "勝ちと負けを確率で分ける検証データから、既知の階段関数（0.2 で 0、0.6 で 1）を得ることを確かめる",
    "任意の校正の出力が和 1 で 0 以上になることを格子点で確かめる",
    "例外の各場合を確かめる"
  ]
}
*/
void test_wdl_isotonic() {
    // 勝ちは 0.6、負けは 0.6 と見える 4 件ずつの検証データ
    const WdlOutput win_like{0.6, 0.2, 0.2};
    const WdlOutput loss_like{0.2, 0.2, 0.6};
    const std::vector<WdlOutput> heldout = {win_like,  win_like,  win_like,  win_like,
                                            loss_like, loss_like, loss_like, loss_like};
    const std::vector<int> outcome = {0, 0, 0, 0, 2, 2, 2, 2};
    const WdlIsotonicFit fit = fit_wdl_isotonic(heldout, outcome);

    // 既知の解: 勝ちは 0.6 で 1、引き分けは常に 0、負けは 0.6 で 1 になる
    const WdlOutput calibrated = apply_wdl_isotonic(fit, win_like);
    assert(std::abs(calibrated.win - 1.0) < 1e-12);
    assert(std::abs(calibrated.draw) < 1e-12);
    assert(std::abs(calibrated.loss) < 1e-12);

    // 任意の入力で和は 1、各確率は 0 以上 1 以下になる
    const WdlIsotonicFit noisy = fit_wdl_isotonic(
        [] {
            std::vector<WdlOutput> rows;
            for (int i = 0; i < 30; ++i) {
                const double a = (i % 7) / 7.0;
                rows.push_back(WdlOutput{a, (1.0 - a) / 2.0, (1.0 - a) / 2.0});
            }
            return rows;
        }(),
        [] {
            std::vector<int> labels;
            for (int i = 0; i < 30; ++i) {
                labels.push_back(i % 3);
            }
            return labels;
        }());
    for (int step = 0; step <= 10; ++step) {
        for (int other = 0; other <= 10; ++other) {
            const double a = step / 10.0;
            const double b = other / 10.0;
            const WdlOutput raw{a, b, 0.0};
            const WdlOutput out = apply_wdl_isotonic(noisy, raw);
            assert(out.win >= 0.0 && out.draw >= 0.0 && out.loss >= 0.0);
            assert(std::abs(out.win + out.draw + out.loss - 1.0) < 1e-12);
        }
    }

    // 全部が 0 になる校正は一様分布に戻す（0.4, 0.4, 0.2 は既知の解で 0 になる）
    const WdlOutput uniform = apply_wdl_isotonic(fit, WdlOutput{0.4, 0.4, 0.2});
    assert(std::abs(uniform.win - 1.0 / 3.0) < 1e-12 && std::abs(uniform.draw - 1.0 / 3.0) < 1e-12);

    expect_invalid([&] { discard(fit_wdl_isotonic({}, {})); });
    expect_invalid([&] { discard(fit_wdl_isotonic(heldout, {0, 0, 0})); });
    expect_invalid([&] { discard(fit_wdl_isotonic(heldout, {0, 0, 0, 0, 3, 2, 2, 2})); });
    expect_invalid([&] { discard(apply_wdl_isotonic(fit, WdlOutput{-0.1, 0.5, 0.6})); });
    expect_invalid([&] { discard(apply_wdl_isotonic(fit, WdlOutput{std::nan(""), 0.5, 0.5})); });
}

/*
{
  "責務": { "test_select_legal_move": "合法フラグで不合法な最大を飛ばし、同点は添字の小さい合法手を選ぶことを検証する（Issue #559）" },
  "処理": ["合法な候補の最大、同点、不合法な最大の回避、例外の各場合を確かめる"]
}
*/
void test_select_legal_move() {
    // 不合法な最大の候補は選ばない（合法 fallback）
    assert(select_legal_move({0.2, 0.9, 0.5}, {true, false, true}) == 2);
    // 同点の合法候補は添字が小さい方を選ぶ
    assert(select_legal_move({0.7, 0.7, 0.1}, {true, true, true}) == 0);
    assert(select_legal_move({0.9, 0.7, 0.7}, {false, true, true}) == 1);
    // 合法な候補が 1 つだけならそれを選ぶ
    assert(select_legal_move({-3.0, 5.0, 1.0}, {true, false, false}) == 0);

    expect_invalid([&] { discard(select_legal_move({}, {})); });
    expect_invalid([&] { discard(select_legal_move({1.0}, {true, false})); });
    expect_invalid([&] { discard(select_legal_move({1.0, std::nan("")}, {true, true})); });
    expect_invalid([&] { discard(select_legal_move({1.0, 2.0}, {false, false})); });
}

/*
{
  "責務": { "one_split_tree": "特徴 0 の閾値 0.5 で 2 つの葉に分かれる、テスト用の木を返す（Issue #559）" },
  "引数": { "left": "閾値以下の葉の値", "right": "閾値より大きい葉の値" },
  "戻り値": { "tree": "根・葉 2 つの木" }
}
*/
kadoka::gradient_boosting::RegressionTree one_split_tree(double left, double right) {
    kadoka::gradient_boosting::RegressionTree tree;
    kadoka::gradient_boosting::RegressionTree::Node root;
    root.leaf = false;
    root.feature = 0;
    root.threshold = 0.5;
    root.left = 1;
    root.right = 2;
    kadoka::gradient_boosting::RegressionTree::Node left_leaf;
    left_leaf.value = left;
    kadoka::gradient_boosting::RegressionTree::Node right_leaf;
    right_leaf.value = right;
    tree.nodes = {root, left_leaf, right_leaf};
    return tree;
}

/*
{
  "責務": { "test_quantize_amber_forest": "葉の値が 2^-bits の格子に丸まり、丸め誤差が木ごとの上限以下で、構造が変わらず、範囲外を拒否することを検証する（Issue #559）" },
  "処理": [
    "16 ビットの格子に丸めた葉が格子の整数倍であることと、閾値・基準値・η が変わらないことを確かめる",
    "全木の予測の差が 木数 × η × 0.5 × 2^-16 以下であることを、複数の入力で確かめる",
    "ビット数の範囲外、有限でない葉、格子の範囲超えを拒否する"
  ]
}
*/
void test_quantize_amber_forest() {
    const double eta = 0.05;
    const int bits = 16;
    const double step = std::ldexp(1.0, -bits);
    std::vector<kadoka::gradient_boosting::RegressionTree> trees = {
        one_split_tree(0.123456789, -0.987654321),
        one_split_tree(-0.300000007, 0.777777777),
        one_split_tree(1.0e-7, 2.5),
    };
    const kadoka::gradient_boosting::GradientBoostingModel rank(0.3, eta, 1, trees);
    const kadoka::gradient_boosting::GradientBoostingModel win(0.2, eta, 1, trees);
    const kadoka::gradient_boosting::GradientBoostingModel draw(0.2, eta, 1, trees);
    const kadoka::gradient_boosting::GradientBoostingModel loss(0.2, eta, 1, trees);
    const AmberForestModel model(win, draw, loss, rank);

    const AmberForestModel quantized = quantize_amber_forest(model, bits);

    // 葉は格子の整数倍になり、構造（閾値・基準値・η・木数）は変わらない
    const auto& q_rank = quantized.rank();
    assert(q_rank.base() == 0.3);
    assert(q_rank.learning_rate() == eta);
    assert(q_rank.trees().size() == trees.size());
    for (std::size_t t = 0; t < trees.size(); ++t) {
        assert(q_rank.trees()[t].nodes[0].threshold == 0.5);
        for (const std::size_t leaf : {std::size_t{1}, std::size_t{2}}) {
            const double value = q_rank.trees()[t].nodes[leaf].value;
            assert(value * std::ldexp(1.0, bits) == std::round(value * std::ldexp(1.0, bits)));
            assert(std::fabs(value - trees[t].nodes[leaf].value) <= 0.5 * step);
        }
    }

    // 予測の差は木数 × η × 0.5 × 2^-bits 以下
    const double bound = static_cast<double>(trees.size()) * eta * 0.5 * step;
    for (const double x : {-1.0, 0.0, 0.25, 0.5, 0.75, 3.0}) {
        const double before = rank.predict({x});
        const double after = q_rank.predict({x});
        assert(std::fabs(before - after) <= bound + 1e-15);
    }

    // 量子化したモデルも保存と復元が一致する
    const std::string text = quantized.serialize();
    const AmberForestModel restored = AmberForestModel::deserialize(text);
    assert(restored.serialize() == text);

    expect_invalid([&] { discard(quantize_amber_forest(model, 0)); });
    expect_invalid([&] { discard(quantize_amber_forest(model, 31)); });
    // 葉が格子の範囲（2^52 / 2^16）を超える場合は拒否する
    const kadoka::gradient_boosting::GradientBoostingModel huge(0.0, eta, 1, {one_split_tree(1.0e12, 0.0)});
    expect_invalid([&] { discard(quantize_amber_forest(AmberForestModel(huge, huge, huge, huge), bits)); });
    const kadoka::gradient_boosting::GradientBoostingModel nan_leaf(0.0, eta, 1, {one_split_tree(std::nan(""), 0.0)});
    expect_invalid(
        [&] { discard(quantize_amber_forest(AmberForestModel(nan_leaf, nan_leaf, nan_leaf, nan_leaf), bits)); });
}

/*
{
  "責務": { "test_split_heldout_by_group": "同じグループは同じ側に入り、割り当てが決定的で、割合が概ね守られ、不正入力を拒否することを検証する（Issue #559）" },
  "処理": [
    "同じグループ番号の行が同じ割り当てになることを確かめる",
    "同じ入力を 2 回渡して同じ結果になることを確かめる",
    "1000 グループで割合 20 %の検証が 150 以上 250 以下に入ることを確かめる（期待値 200、約 4 標準偏差の範囲）",
    "空の入力と割合の範囲外を拒否する"
  ]
}
*/
void test_split_heldout_by_group() {
    std::vector<std::uint64_t> groups;
    for (std::uint64_t g = 0; g < 1000; ++g) {
        groups.push_back(g);
        groups.push_back(g); // 同じグループの行を 2 つ並べ、同じ側に入ることを確かめる
    }
    const std::vector<bool> first = split_heldout_by_group(groups, 20);
    const std::vector<bool> second = split_heldout_by_group(groups, 20);
    assert(first == second);
    for (std::size_t i = 0; i < groups.size(); i += 2) {
        assert(first[i] == first[i + 1]);
    }
    std::size_t heldout_rows = 0;
    for (const bool value : first) {
        heldout_rows += value ? 1U : 0U;
    }
    // 検証は 2 行ずつ入るため、行数は 2 の倍数で、グループ数 150 から 250 に相当する
    assert(heldout_rows % 2 == 0);
    assert(heldout_rows >= 300 && heldout_rows <= 500);

    expect_invalid([&] { discard(split_heldout_by_group({}, 20)); });
    expect_invalid([&] { discard(split_heldout_by_group({1, 2}, 0)); });
    expect_invalid([&] { discard(split_heldout_by_group({1, 2}, 100)); });
}

} // namespace

int main() {
    test_wdl_separates_outcomes();
    test_select_move_picks_best_and_ties_to_first();
    test_serialize_round_trip_is_exact();
    test_training_is_deterministic();
    test_invalid_inputs_are_rejected();
    test_wdl_temperature();
    test_isotonic_regression();
    test_wdl_isotonic();
    test_select_legal_move();
    test_quantize_amber_forest();
    test_split_heldout_by_group();
    return 0;
}
