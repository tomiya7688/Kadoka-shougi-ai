#undef NDEBUG
#include "kadoka/amber_forest/amber_forest.hpp"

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

} // namespace

int main() {
    test_wdl_separates_outcomes();
    test_select_move_picks_best_and_ties_to_first();
    test_serialize_round_trip_is_exact();
    test_training_is_deterministic();
    test_invalid_inputs_are_rejected();
    return 0;
}
