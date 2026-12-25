#include "kadoka/self_predictive/self_predictive.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::self_predictive;

// {
//   責務: [require: 失敗条件を Release でも評価し、違反なら例外を送出する],
//   処理: [1: 条件が偽なら runtime_error を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽なら runtime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [near: 2つの浮動小数が許容誤差内で等しいかを判定する],
//   処理: [1: 差の絶対値を許容誤差と比べる],
//   引数: [lhs: 比較値] [rhs: 比較値],
//   戻り値: [same: 許容誤差内なら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-12;
}

// {
//   責務: [expect_throw: 関数が invalid_argument を送出することを確認する],
//   処理: [1: 関数を呼ぶ] [2: invalid_argument なら成功とする] [3: 送出しなければ失敗とする],
//   引数: [label: 検査名] [call: 呼び出す処理],
//   戻り値: [],
//   エラー: [期待の例外が出ない場合は runtime_error]
// }
template <typename Callable> void expect_throw(const std::string& label, Callable call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("例外が出るべき検査で出なかった: " + label);
}

// {
//   責務: [test_squared_error: 予測の二乗誤差と不正入力を検証する],
//   処理: [1: 既知の値の二乗和を確認する] [2: 長さ不一致・空・非有限値を拒否することを確認する],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検査が失敗すれば runtime_error]
// }
void test_squared_error() {
    const std::vector<double> predicted{1.0, 2.0};
    const std::vector<double> target{0.0, 0.0};
    require(near(squared_prediction_error(predicted, target), 5.0), "二乗和が5にならない");
    require(near(squared_prediction_error(target, target), 0.0), "同一ベクトルの損失が0にならない");

    const std::vector<double> shorter{0.0};
    expect_throw("長さ不一致", [&] { static_cast<void>(squared_prediction_error(predicted, shorter)); });
    const std::vector<double> empty;
    expect_throw("空", [&] { static_cast<void>(squared_prediction_error(empty, empty)); });
    const std::vector<double> nan_values{std::numeric_limits<double>::quiet_NaN(), 0.0};
    expect_throw("NaN", [&] { static_cast<void>(squared_prediction_error(nan_values, target)); });
}

// {
//   責務: [test_ema_update: 指数移動平均の更新式と境界値、不正入力を検証する],
//   処理: [1: 既知の値で更新式を確認する] [2: decay 0 と 1 の境界を確認する] [3: 繰り返しでオンライン値へ近づくことを確認する] [4: 不正な減衰率と長さ不一致で値を変えないことを確認する],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検査が失敗すれば runtime_error]
// }
void test_ema_update() {
    // decay 0.5 なら中点へ寄る
    std::vector<double> target{0.0, 0.0};
    const std::vector<double> online{1.0, 2.0};
    ema_update(target, online, 0.5);
    require(near(target[0], 0.5) && near(target[1], 1.0), "decay 0.5 の更新が一致しない");

    // decay 1 は目標を動かさない
    std::vector<double> frozen{3.0, -1.0};
    ema_update(frozen, online, 1.0);
    require(near(frozen[0], 3.0) && near(frozen[1], -1.0), "decay 1 で目標が動いた");

    // decay 0 はオンライン値の複製になる
    std::vector<double> copied{3.0, -1.0};
    ema_update(copied, online, 0.0);
    require(near(copied[0], 1.0) && near(copied[1], 2.0), "decay 0 でオンライン値の複製にならない");

    // 既定値で繰り返すと、オンライン値へ近づく
    std::vector<double> slow{0.0};
    const std::vector<double> constant{1.0};
    for (int i = 0; i < 2000; ++i)
        ema_update(slow, constant, kDefaultTargetDecay);
    require(std::abs(slow[0] - 1.0) < 1e-6, "繰り返し更新でオンライン値へ近づかない");

    // 不正な減衰率と長さ不一致は例外になり、目標は変わらない
    std::vector<double> guard{5.0, 6.0};
    expect_throw("decay > 1", [&] { ema_update(guard, online, 1.5); });
    expect_throw("decay < 0", [&] { ema_update(guard, online, -0.1); });
    expect_throw("decay が NaN", [&] { ema_update(guard, online, std::numeric_limits<double>::quiet_NaN()); });
    const std::vector<double> shorter{1.0};
    expect_throw("長さ不一致", [&] { ema_update(guard, shorter, 0.5); });
    require(near(guard[0], 5.0) && near(guard[1], 6.0), "例外後に目標が変わった");
}

// {
//   責務: [test_collapse: 次元ごとの分散の平均と崩壊判定、不正入力を検証する],
//   処理: [1: 既知の分散の平均を確認する] [2: 全行が同一なら崩壊と判定することを確認する] [3: 散らばった表現は崩壊しないと判定することを確認する] [4: 不正な次元・行数・下限を拒否することを確認する],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検査が失敗すれば runtime_error]
// }
void test_collapse() {
    // 行 (0,0), (1,0), (2,0) の次元0の母分散は 2/3、次元1は0。平均は 1/3
    const std::vector<double> rows{0.0, 0.0, 1.0, 0.0, 2.0, 0.0};
    require(near(mean_dimension_variance(rows, 2), 1.0 / 3.0), "平均分散が 1/3 にならない");
    require(!is_collapsed(rows, 2, 0.1), "散らばった表現を崩壊と判定した");

    // 全行が同一なら平均分散は 0 で、正の下限を下回る
    const std::vector<double> same{0.5, -0.5, 0.5, -0.5, 0.5, -0.5};
    require(near(mean_dimension_variance(same, 2), 0.0), "同一表現の分散が0にならない");
    require(is_collapsed(same, 2, kDefaultVarianceFloor), "同一表現を崩壊と判定しなかった");

    expect_throw("次元0", [&] { static_cast<void>(mean_dimension_variance(rows, 0)); });
    expect_throw("長さが次元の倍数でない", [&] { static_cast<void>(mean_dimension_variance(rows, 4)); });
    const std::vector<double> one_row{1.0, 2.0};
    expect_throw("1行", [&] { static_cast<void>(mean_dimension_variance(one_row, 2)); });
    expect_throw("下限が負", [&] { static_cast<void>(is_collapsed(rows, 2, -1.0)); });
    const std::vector<double> with_inf{std::numeric_limits<double>::infinity(), 0.0, 1.0, 0.0};
    expect_throw("無限大", [&] { static_cast<void>(mean_dimension_variance(with_inf, 2)); });
}

// {
//   責務: [test_temporal_and_outcome: 時間的一貫性の損失と将来結果の交差エントロピーを検証する],
//   処理: [1: 同向き・逆向きの負のコサイン類似度を確認する] [2: 不正入力を拒否することを確認する] [3: 既知の交差エントロピーと不正分布の拒否を確認する],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検査が失敗すれば runtime_error]
// }
void test_temporal_and_outcome() {
    // 同じ向き（スケールだけ違う）なら -1、逆向きなら 1、直交なら 0
    const std::vector<double> a{1.0, 2.0, 2.0};
    const std::vector<double> scaled{2.0, 4.0, 4.0};
    const std::vector<double> reversed{-1.0, -2.0, -2.0};
    const std::vector<double> ortho_x{1.0, 0.0};
    const std::vector<double> ortho_y{0.0, 1.0};
    require(near(temporal_consistency_loss(a, scaled), -1.0), "同じ向きの損失が-1にならない");
    require(near(temporal_consistency_loss(a, reversed), 1.0), "逆向きの損失が1にならない");
    require(near(temporal_consistency_loss(ortho_x, ortho_y), 0.0), "直交の損失が0にならない");

    // 空・長さ不一致・ノルム0・非有限値を拒否する
    const std::vector<double> zero{0.0, 0.0, 0.0};
    const std::vector<double> nan_value{std::numeric_limits<double>::quiet_NaN(), 1.0, 1.0};
    expect_throw("損失: 空", [&] { static_cast<void>(temporal_consistency_loss({}, {})); });
    expect_throw("損失: 長さ不一致", [&] { static_cast<void>(temporal_consistency_loss(a, ortho_x)); });
    expect_throw("損失: 目標のノルム0", [&] { static_cast<void>(temporal_consistency_loss(a, zero)); });
    expect_throw("損失: 予測のノルム0", [&] { static_cast<void>(temporal_consistency_loss(zero, a)); });
    expect_throw("損失: NaN", [&] { static_cast<void>(temporal_consistency_loss(nan_value, a)); });

    // 予測が一様 (0.5, 0.5) で目標が (1, 0) のとき、交差エントロピーは log 2
    const std::vector<double> uniform{0.5, 0.5};
    const std::vector<double> win{1.0, 0.0};
    const std::vector<double> mixed{0.25, 0.75};
    require(near(future_outcome_cross_entropy(uniform, win), std::log(2.0)), "既知の交差エントロピーが一致しない");
    // 予測と目標が一致するとき、交差エントロピーは目標のエントロピーに等しい
    const double entropy = -(0.25 * std::log(0.25) + 0.75 * std::log(0.75));
    require(near(future_outcome_cross_entropy(mixed, mixed), entropy),
            "自己交差エントロピーがエントロピーに一致しない");

    // 不正な分布を拒否する
    const std::vector<double> not_sum_one{0.5, 0.4};
    const std::vector<double> has_zero{0.0, 1.0};
    const std::vector<double> negative_target{1.5, -0.5};
    expect_throw("分布: 空", [&] { static_cast<void>(future_outcome_cross_entropy({}, {})); });
    const std::vector<double> one_entry{1.0};
    expect_throw("分布: 長さ不一致", [&] { static_cast<void>(future_outcome_cross_entropy(uniform, one_entry)); });
    expect_throw("分布: 予測に0", [&] { static_cast<void>(future_outcome_cross_entropy(has_zero, win)); });
    expect_throw("分布: 目標に負", [&] { static_cast<void>(future_outcome_cross_entropy(uniform, negative_target)); });
    expect_throw("分布: 予測の総和が1でない",
                 [&] { static_cast<void>(future_outcome_cross_entropy(not_sum_one, win)); });
    expect_throw("分布: 目標の総和が1でない",
                 [&] { static_cast<void>(future_outcome_cross_entropy(uniform, not_sum_one)); });
}

// {
//   責務: [test_auxiliary_targets: 合法手の二値交差エントロピーとマスク付きトークンの交差エントロピーを検証する],
//   処理: [1: 既知の値で一致を確認する] [2: 境界と不正入力を拒否することを確認する],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [検証に失敗すると runtime_error]
// }
void test_auxiliary_targets() {
    // 全行動の確率が0.5なら、合法数に依らず log 2 になる（平均のため）
    const std::vector<double> half{0.5, 0.5, 0.5, 0.5};
    const std::vector<std::size_t> two_legal{0, 2};
    require(near(legal_action_bce(half, two_legal), std::log(2.0)), "一様な合法手の損失が log 2 にならない");
    // 合法手の予測が1に近く非合法の予測が0に近いとき、損失は小さい
    const std::vector<double> sharp{0.999, 0.001};
    const std::vector<std::size_t> first_legal{0};
    require(legal_action_bce(sharp, first_legal) < 0.01, "合法手を正しく予測した時の損失が小さくならない");
    // 合法手がなければ全て非合法として扱う
    const std::vector<std::size_t> none{};
    require(near(legal_action_bce(half, none), -std::log(0.5)), "非合法のみの既知の損失が一致しない");

    // 不正な合法手の集合を拒否する
    const std::vector<std::size_t> out_of_range{4};
    const std::vector<std::size_t> duplicated{1, 1};
    const std::vector<double> edge{1.0, 0.5};
    expect_throw("合法手: 予測が空", [&] { static_cast<void>(legal_action_bce({}, none)); });
    expect_throw("合法手: 添字が範囲外", [&] { static_cast<void>(legal_action_bce(half, out_of_range)); });
    expect_throw("合法手: 添字が重複", [&] { static_cast<void>(legal_action_bce(half, duplicated)); });
    expect_throw("合法手: 確率が1", [&] { static_cast<void>(legal_action_bce(edge, none)); });

    // マスク付きトークン: 2位置・語彙3。位置0の正解は語彙1、位置1の正解は語彙2
    const std::vector<double> probs{0.2, 0.5, 0.3, 0.1, 0.1, 0.8};
    const std::vector<std::size_t> targets{1, 2};
    const std::vector<std::size_t> both{0, 1};
    const std::vector<std::size_t> only_first{0};
    const double expected_both = -(std::log(0.5) + std::log(0.8)) / 2.0;
    require(near(masked_token_cross_entropy(probs, 3, targets, both), expected_both),
            "マスク付きトークンの平均が既知の値と一致しない");
    require(near(masked_token_cross_entropy(probs, 3, targets, only_first), -std::log(0.5)),
            "マスク位置が1つの損失が一致しない");

    // 不正入力を拒否する
    const std::vector<double> bad_sum{0.2, 0.5, 0.4, 0.1, 0.1, 0.8};
    const std::vector<double> zero_prob{0.0, 0.5, 0.5, 0.1, 0.1, 0.8};
    const std::vector<std::size_t> bad_target{3, 2};
    const std::vector<std::size_t> bad_position{2};
    const std::vector<std::size_t> duplicate_position{0, 0};
    const std::vector<std::size_t> empty{};
    expect_throw("マスク: 語彙数0", [&] { static_cast<void>(masked_token_cross_entropy(probs, 0, targets, both)); });
    expect_throw("マスク: 長さが語彙数の倍数でない",
                 [&] { static_cast<void>(masked_token_cross_entropy(probs, 4, targets, both)); });
    expect_throw("マスク: 目標の数が位置数と違う",
                 [&] { static_cast<void>(masked_token_cross_entropy(probs, 3, only_first, both)); });
    expect_throw("マスク: 目標が語彙外",
                 [&] { static_cast<void>(masked_token_cross_entropy(probs, 3, bad_target, both)); });
    expect_throw("マスク: 総和が1でない",
                 [&] { static_cast<void>(masked_token_cross_entropy(bad_sum, 3, targets, both)); });
    expect_throw("マスク: 確率に0",
                 [&] { static_cast<void>(masked_token_cross_entropy(zero_prob, 3, targets, both)); });
    expect_throw("マスク: マスク位置が空",
                 [&] { static_cast<void>(masked_token_cross_entropy(probs, 3, targets, empty)); });
    expect_throw("マスク: マスク位置が範囲外",
                 [&] { static_cast<void>(masked_token_cross_entropy(probs, 3, targets, bad_position)); });
    expect_throw("マスク: マスク位置が重複",
                 [&] { static_cast<void>(masked_token_cross_entropy(probs, 3, targets, duplicate_position)); });
}

} // namespace

int main() {
    try {
        test_squared_error();
        test_ema_update();
        test_collapse();
        test_temporal_and_outcome();
        test_auxiliary_targets();
    } catch (const std::exception& error) {
        std::cerr << "失敗: " << error.what() << '\n';
        return 1;
    }
    std::cout << "self_predictive_test: OK\n";
    return 0;
}
