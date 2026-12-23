#include "kadoka/nnue/incremental_linear_eval.hpp"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <vector>

namespace {

using kadoka::nnue::FeatureDelta;
using kadoka::nnue::IncrementalLinearEval;
using kadoka::nnue::LinearEvalWeights;
using kadoka::nnue::UpdateStatus;

/*
{
  "責務": "expect: 失敗した契約検証を例外としてテスト失敗へ変換する",
  "引数": { "condition": "成立を期待する条件", "message": "失敗時の理由" },
  "処理": ["条件が偽なら例外を送出する"],
  "戻り値": "なし",
  "副作用": ["なし"],
  "エラー": ["条件が偽なら std::runtime_error を送出する"]
}
*/
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": "make_weights: 特徴量数と定数項を指定した線形評価の重みを作る。重みは番号から決まる固定の値にする",
  "引数": { "feature_count": "特徴量の総数", "bias": "定数項" },
  "処理": ["番号に応じた決まった値（-300から300の範囲）を重みにする"],
  "戻り値": "作った重み",
  "副作用": ["なし"],
  "補足": ["重みの値は学習で決まる値ではなく、検査用の固定値である（学習基盤は未実装、Issue #244）"]
}
*/
LinearEvalWeights make_weights(std::size_t feature_count, std::int32_t bias) {
    LinearEvalWeights weights;
    weights.bias = bias;
    for (std::size_t i = 0; i < feature_count; ++i) {
        const std::int32_t value = static_cast<std::int32_t>((i * 37) % 601) - 300;
        weights.feature_weights.push_back(static_cast<std::int16_t>(value));
    }
    return weights;
}

/*
{
  "責務": "next_random: 決定的な線形合同法で次の乱数を返す。テストを毎回同じ列で再現するため",
  "引数": { "state": "乱数の内部状態（更新される）" },
  "処理": ["線形合同法で状態を更新し、上位ビットを返す"],
  "戻り値": "32ビットの乱数",
  "副作用": ["引数の状態を更新する"]
}
*/
std::uint32_t next_random(std::uint64_t& state) {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<std::uint32_t>(state >> 33);
}

/*
{
  "責務": "test_add_remove_matches_full: 加算と減算を混ぜた列で、各段の差分更新が全計算と一致することを検査する",
  "処理": ["有効な集合を参照用に別管理する", "ランダムに加算か減算を選び、結果を全計算と比べる"],
  "戻り値": "なし",
  "副作用": ["なし"],
  "エラー": ["不一致があれば例外を送出する"]
}
*/
void test_add_remove_matches_full() {
    const std::size_t count = 64;
    const LinearEvalWeights weights = make_weights(count, 12);
    IncrementalLinearEval evaluator(weights);
    expect(evaluator.reset({}) == UpdateStatus::Ok, "空の初期化に失敗");
    std::vector<bool> reference(count, false);
    std::uint64_t state = 7;
    for (int step = 0; step < 2000; ++step) {
        const std::uint32_t feature = next_random(state) % count;
        UpdateStatus status;
        if (reference[feature]) {
            status = evaluator.remove(feature);
            reference[feature] = false;
        } else {
            status = evaluator.add(feature);
            reference[feature] = true;
        }
        expect(status == UpdateStatus::Ok, "加算・減算が失敗した");
        std::vector<std::uint32_t> active;
        for (std::size_t i = 0; i < count; ++i) {
            if (reference[i]) {
                active.push_back(static_cast<std::uint32_t>(i));
            }
        }
        expect(evaluator.active_features() == active, "有効な特徴量の集合が一致しない");
        expect(evaluator.evaluate() == kadoka::nnue::evaluate_full(weights, active),
               "差分更新と全計算の評価値が一致しない");
    }
}

/*
{
  "責務": "test_full_value: 全計算が重みの和と定数項の和に一致することを検査する",
  "処理": ["既知の特徴量の和を手で計算し、評価値と比べる"],
  "戻り値": "なし",
  "副作用": ["なし"],
  "エラー": ["不一致があれば例外を送出する"]
}
*/
void test_full_value() {
    LinearEvalWeights weights;
    weights.feature_weights = {5, -7, 100, 0};
    weights.bias = -3;
    const auto value = kadoka::nnue::evaluate_full(weights, {0, 2, 3});
    expect(value.has_value() && *value == 5 + 100 + 0 - 3, "全計算の値が重みの和と一致しない");
    expect(kadoka::nnue::evaluate_full(weights, {}) == std::optional<std::int32_t>(-3),
           "空の集合の評価値が定数項と一致しない");
}

/*
{
  "責務": "test_error_states_are_unchanged: 失敗した加算・減算・差分適用で状態が変わらないことを検査する",
  "処理": ["範囲外・既に有効・無効・重複を順に与え、状態を変えないことを確かめる"],
  "戻り値": "なし",
  "副作用": ["なし"],
  "エラー": ["状態が変わったら例外を送出する"]
}
*/
void test_error_states_are_unchanged() {
    const LinearEvalWeights weights = make_weights(8, 0);
    IncrementalLinearEval evaluator(weights);
    expect(evaluator.reset({1, 3}) == UpdateStatus::Ok, "初期化に失敗");
    const auto before = evaluator.active_features();
    const auto sum_before = evaluator.raw_sum();

    expect(evaluator.add(8) == UpdateStatus::FeatureOutOfRange, "範囲外の加算の判定が違う");
    expect(evaluator.add(3) == UpdateStatus::AlreadyActive, "既に有効な加算の判定が違う");
    expect(evaluator.remove(2) == UpdateStatus::NotActive, "無効な減算の判定が違う");
    expect(evaluator.reset({1, 1}) == UpdateStatus::DuplicateFeature, "重複した初期化の判定が違う");

    // 途中に不正な番号を含む差分は、正しい前半も適用せずに失敗する。
    FeatureDelta bad;
    bad.added = {4, 5};
    bad.removed = {1, 6};
    expect(evaluator.apply(bad) == UpdateStatus::NotActive, "差分の無効な削除の判定が違う");
    expect(evaluator.active_features() == before, "失敗した差分で有効な集合が変わった");
    expect(evaluator.raw_sum() == sum_before, "失敗した差分で累積値が変わった");
}

/*
{
  "責務": "test_apply_delta: 正しい差分を一括適用すると、逐次の加算・減算と同じ結果になることを検査する",
  "処理": ["差分を適用して有効な集合を確かめ、全計算と比べる"],
  "戻り値": "なし",
  "副作用": ["なし"],
  "エラー": ["結果が違えば例外を送出する"]
}
*/
void test_apply_delta() {
    const LinearEvalWeights weights = make_weights(16, -20);
    IncrementalLinearEval evaluator(weights);
    expect(evaluator.reset({0, 5, 9}) == UpdateStatus::Ok, "初期化に失敗");
    FeatureDelta delta;
    delta.removed = {5};
    delta.added = {2, 14};
    expect(evaluator.apply(delta) == UpdateStatus::Ok, "正しい差分の適用に失敗");
    const std::vector<std::uint32_t> expected = {0, 2, 9, 14};
    expect(evaluator.active_features() == expected, "差分適用後の有効な集合が違う");
    expect(evaluator.evaluate() == kadoka::nnue::evaluate_full(weights, expected), "差分適用後の評価値が全計算と違う");
}

/*
{
  "責務": "test_output_overflow: 評価値が int32 を超える場合に nullopt を返すことを検査する",
  "処理": ["int16 の最大値の重みを多数有効にし、int32 を超える値で nullopt になることを確かめる"],
  "戻り値": "なし",
  "副作用": ["なし"],
  "エラー": ["範囲内で nullopt になれば例外を送出する"]
}
*/
void test_output_overflow() {
    LinearEvalWeights weights;
    weights.feature_weights.assign(200000, 32767);
    weights.bias = 0;
    std::vector<std::uint32_t> all;
    for (std::uint32_t i = 0; i < 200000; ++i) {
        all.push_back(i);
    }
    expect(!kadoka::nnue::evaluate_full(weights, all).has_value(), "int32 超過が nullopt にならない");
    IncrementalLinearEval evaluator(weights);
    expect(evaluator.reset(all) == UpdateStatus::Ok, "大きな初期化に失敗");
    expect(!evaluator.evaluate().has_value(), "差分評価器の int32 超過が nullopt にならない");
}

/*
{
  "責務": "test_verify_incremental: 検査関数が一致する列では matches を返し、不一致と失敗を区別することを確かめる",
  "処理": ["正しい差分列で matches を確かめる", "無効な差分で failed_step と status を確かめる"],
  "戻り値": "なし",
  "副作用": ["なし"],
  "エラー": ["判定が違えば例外を送出する"]
}
*/
void test_verify_incremental() {
    const LinearEvalWeights weights = make_weights(10, 4);
    std::vector<FeatureDelta> good(2);
    good[0].added = {1, 2};
    good[1].removed = {1};
    good[1].added = {7};
    const auto ok = kadoka::nnue::verify_incremental(weights, {0}, good);
    expect(ok.matches && ok.status == UpdateStatus::Ok, "一致する差分列が matches にならない");

    std::vector<FeatureDelta> bad(2);
    bad[0].added = {1};
    bad[1].removed = {3};
    const auto ng = kadoka::nnue::verify_incremental(weights, {0}, bad);
    expect(!ng.matches && ng.failed_step == 1 && ng.status == UpdateStatus::NotActive, "無効な差分の判定が違う");

    const auto init_ng = kadoka::nnue::verify_incremental(weights, {10}, {});
    expect(!init_ng.matches && init_ng.failed_step == 0 && init_ng.status == UpdateStatus::FeatureOutOfRange,
           "初期状態の失敗の判定が違う");
}

/*
{
  "責務": "test_invalid_weights_throw: 特徴量が空の重みを拒否することを検査する",
  "処理": ["空の重みで評価器を作り、例外になることを確かめる"],
  "戻り値": "なし",
  "副作用": ["なし"],
  "エラー": ["例外にならなければ例外を送出する"]
}
*/
void test_invalid_weights_throw() {
    bool thrown = false;
    try {
        IncrementalLinearEval evaluator(LinearEvalWeights{});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    expect(thrown, "空の重みが拒否されない");
}

} // namespace

/*
{
  "責務": "main: 差分更新の線形評価の純粋部分の検査を順に実行する",
  "処理": ["各検査を実行し、失敗があれば理由を表示して非0を返す"],
  "戻り値": "成功なら0、失敗なら1",
  "副作用": ["失敗時は標準エラーへ理由を出す"],
  "エラー": ["検査の例外は捕まえて失敗として返す"]
}
*/
int main() {
    try {
        test_full_value();
        test_add_remove_matches_full();
        test_error_states_are_unchanged();
        test_apply_delta();
        test_output_overflow();
        test_verify_incremental();
        test_invalid_weights_throw();
    } catch (const std::exception& error) {
        std::cerr << "nnue_family_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
