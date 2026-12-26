#undef NDEBUG
#include "kadoka/amber_forest/amber_forest.hpp"

#include <atomic>
#include <cassert>
#include <cmath>
#include <cstddef>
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
  "責務": { "test_legal_move_skips_illegal_candidates": "合法フラグが偽の候補を選ばず、同点なら合法な候補の中で添字が小さい候補を選ぶ" }
}
*/
void test_legal_move_skips_illegal_candidates() {
    const AmberForestFit fit = train_amber_forest(make_samples(), small_config());
    // 最大スコアの候補（添字 2）が違法なら、次に良い合法な候補（添字 1）を選ぶ
    const auto picked = fit.model.select_legal_move({{1.0}, {0.0}, {2.0}}, {true, false, true});
    assert(picked.has_value() && *picked == 2);
    const auto without_best = fit.model.select_legal_move({{1.0}, {0.0}, {2.0}}, {true, false, false});
    assert(without_best.has_value() && *without_best == 0);
    assert(!fit.model.select_legal_move({{1.0}, {0.0}}, {false, false}).has_value());
    assert(!fit.model.select_legal_move(Matrix{}, {}).has_value());

    AmberForestSamples flat = make_samples();
    for (double& target : flat.rank_target) {
        target = 0.0;
    }
    const AmberForestFit tie = train_amber_forest(flat, small_config());
    const auto tie_pick = tie.model.select_legal_move({{0.0}, {1.0}, {2.0}}, {false, true, true});
    assert(tie_pick.has_value() && *tie_pick == 1);

    expect_invalid([&] { discard(fit.model.select_legal_move({{1.0}, {0.0}}, {true})); });
}

/*
{
  "責務": { "test_cancel_stops_training": "取消フラグが真なら学習を止め、偽または nullptr なら通常と同じ結果になることを確かめる" }
}
*/
void test_cancel_stops_training() {
    std::atomic<bool> cancelled{true};
    bool thrown = false;
    try {
        discard(train_amber_forest(make_samples(), small_config(), &cancelled));
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    assert(thrown);

    std::atomic<bool> running{false};
    const std::string with_flag = train_amber_forest(make_samples(), small_config(), &running).model.serialize();
    const std::string without_flag = train_amber_forest(make_samples(), small_config()).model.serialize();
    assert(with_flag == without_flag);
}

/*
{
  "責務": { "test_calibration_flattens_and_fits_no_worse_than_identity": "温度 1 は恒等、温度 2 は確率を平らにし、検証で選んだ温度は温度 1 より負の対数尤度が大きくないことを確かめる" }
}
*/
void test_calibration_flattens_and_fits_no_worse_than_identity() {
    const WdlOutput raw{0.9, 0.05, 0.05};
    const WdlOutput identity = apply_calibration(raw, WdlCalibration{1.0});
    assert(std::abs(identity.win - raw.win) < 1e-12);
    assert(std::abs(identity.draw - raw.draw) < 1e-12);
    assert(std::abs(identity.loss - raw.loss) < 1e-12);

    const WdlOutput flat = apply_calibration(raw, WdlCalibration{2.0});
    assert(flat.win < raw.win && flat.draw > raw.draw);
    assert(std::abs(flat.win + flat.draw + flat.loss - 1.0) < 1e-12);

    const AmberForestFit fit = train_amber_forest(make_samples(), small_config());
    const Matrix heldout_x{{0.0}, {1.0}, {0.0}, {1.0}};
    const std::vector<int> heldout_outcome{0, 2, 1, 2};
    const WdlCalibration chosen = fit_wdl_temperature(fit.model, heldout_x, heldout_outcome);
    assert(chosen.temperature >= 0.5 && chosen.temperature <= 2.0);

    const auto negative_log_likelihood = [&](const WdlCalibration& calibration) {
        double loss = 0.0;
        for (std::size_t row = 0; row < heldout_x.size(); ++row) {
            const WdlOutput out = apply_calibration(fit.model.predict_wdl(heldout_x[row]), calibration);
            const double outcome_p = heldout_outcome[row] == 0   ? out.win
                                     : heldout_outcome[row] == 1 ? out.draw
                                                                 : out.loss;
            loss -= std::log(outcome_p);
        }
        return loss;
    };
    assert(negative_log_likelihood(chosen) <= negative_log_likelihood(WdlCalibration{1.0}) + 1e-12);

    expect_invalid([&] { discard(apply_calibration(raw, WdlCalibration{0.0})); });
    expect_invalid([&] { discard(apply_calibration(raw, WdlCalibration{-1.0})); });
    expect_invalid([&] { discard(fit_wdl_temperature(fit.model, Matrix{}, {})); });
    expect_invalid([&] { discard(fit_wdl_temperature(fit.model, heldout_x, {0, 3, 1, 2})); });
}

} // namespace

int main() {
    test_wdl_separates_outcomes();
    test_select_move_picks_best_and_ties_to_first();
    test_serialize_round_trip_is_exact();
    test_training_is_deterministic();
    test_invalid_inputs_are_rejected();
    test_legal_move_skips_illegal_candidates();
    test_cancel_stops_training();
    test_calibration_flattens_and_fits_no_worse_than_identity();
    return 0;
}
