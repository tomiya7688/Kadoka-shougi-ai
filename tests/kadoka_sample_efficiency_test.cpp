#include "kadoka/pretrain/sample_efficiency.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::pretrain::compare_pretraining;
using kadoka::pretrain::CurvePoint;
using kadoka::pretrain::mean_score;
using kadoka::pretrain::PretrainComparison;
using kadoka::pretrain::samples_to_reach;

/* {
   "責務": {"require": "Releaseでも回帰条件を評価し、失敗理由を報告する"},
   "処理": ["1: 条件が偽なら例外を送出する"],
   "引数": {"condition": "期待条件", "message": "失敗理由"},
   "戻り値": [],
   "エラー": {"runtime_error": "期待条件が偽の場合"}
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
   "責務": {"near": "2つの実数が許容誤差内で等しいかを判定する"},
   "処理": ["1: 差の絶対値が許容誤差以下かを返す"],
   "引数": {"actual": "実際の値", "expected": "期待値"},
   "戻り値": {"ok": "許容誤差内なら真"}
} */
bool near(const double actual, const double expected) {
    return std::fabs(actual - expected) < 1e-9;
}

/* {
   "責務": {"expect_invalid_argument": "不正な入力が invalid_argument で拒否されることを確認する"},
   "処理": ["1: 関数を呼ぶ", "2: invalid_argument が送出されたことを確認する"],
   "引数": {"name": "検査名", "action": "不正入力で呼ぶ処理"},
   "戻り値": [],
   "エラー": {"runtime_error": "拒否されない、または別の例外が送出された場合"}
} */
template <typename Action> void expect_invalid_argument(const std::string& name, Action action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, name + " must be rejected with invalid_argument");
}

/* {
   "責務": {"test_samples_to_reach": "目標に初めて届いた点のサンプル数を正しく返し、届かない時は無しを返すことを確認する"},
   "処理": ["1: 届く目標と届かない目標で結果を比べる"],
   "引数": {},
   "戻り値": []
} */
void test_samples_to_reach() {
    const std::vector<CurvePoint> curve{{10, 0.1}, {20, 0.5}, {30, 0.7}};
    require(samples_to_reach(curve, 0.5) == std::optional<std::uint64_t>(20), "first point at or above target");
    require(samples_to_reach(curve, 0.1) == std::optional<std::uint64_t>(10), "first point may match exactly");
    require(!samples_to_reach(curve, 0.9).has_value(), "unreached target must be nullopt");
}

/* {
   "責務": {"test_mean_score": "サンプル数の軸で重み付けした台形平均が期待どおりになることを確認する"},
   "処理": ["1: 一定の曲線と、間隔の違う曲線の平均を比べる"],
   "引数": {},
   "戻り値": []
} */
void test_mean_score() {
    require(near(mean_score(std::vector<CurvePoint>{{0, 0.0}, {10, 1.0}}), 0.5), "linear ramp mean");
    // 区間 [0,10] の面積10、区間 [10,30] の面積40。合計50を幅30で割る。
    require(near(mean_score(std::vector<CurvePoint>{{0, 1.0}, {10, 1.0}, {30, 3.0}}), 5.0 / 3.0),
            "weighted by sample span");
}

/* {
   "責務": {"test_compare_pretraining": "サンプル効率比と平均・最後のスコアの差が期待どおりになることを確認する"},
   "処理": ["1: 両方が目標に届く比較の値を確かめる", "2: pretrained が0で届く時は比が無しになることを確かめる"],
   "引数": {},
   "戻り値": []
} */
void test_compare_pretraining() {
    const std::vector<CurvePoint> scratch{{0, 0.0}, {100, 0.4}, {200, 0.8}};
    const std::vector<CurvePoint> pretrained{{0, 0.2}, {50, 0.6}, {200, 0.9}};
    const PretrainComparison result = compare_pretraining(scratch, pretrained, 0.6);
    require(result.scratch_samples == std::optional<std::uint64_t>(200), "scratch reaches target at 200");
    require(result.pretrained_samples == std::optional<std::uint64_t>(50), "pretrained reaches target at 50");
    require(result.sample_ratio.has_value() && near(*result.sample_ratio, 4.0), "sample ratio is 200 / 50");
    // scratch の平均は (20 + 60) / 200 = 0.4、pretrained は (20 + 112.5) / 200 = 0.6625。
    require(near(result.mean_score_gain, 0.2625), "mean score gain");
    require(near(result.final_score_gain, 0.1), "final score gain");

    const PretrainComparison immediate =
        compare_pretraining(scratch, std::vector<CurvePoint>{{0, 0.7}, {10, 0.8}}, 0.5);
    require(immediate.pretrained_samples == std::optional<std::uint64_t>(0), "pretrained reaches at zero samples");
    require(!immediate.sample_ratio.has_value(), "ratio is withheld when pretrained needs zero samples");

    const PretrainComparison missed = compare_pretraining(scratch, pretrained, 0.95);
    require(!missed.scratch_samples.has_value() && !missed.pretrained_samples.has_value(),
            "unreached target gives no samples");
    require(!missed.sample_ratio.has_value(), "ratio needs both curves to reach the target");
}

/* {
   "責務": {"test_invalid_inputs_are_rejected": "空の曲線、サンプル数の非増加、非有限の値を invalid_argument で拒否することを確認する"},
   "処理": ["1: 各不正入力を関数に渡し、拒否されることを確かめる"],
   "引数": {},
   "戻り値": []
} */
void test_invalid_inputs_are_rejected() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const std::vector<CurvePoint> empty;
    const std::vector<CurvePoint> single{{0, 0.5}};
    const std::vector<CurvePoint> unordered{{10, 0.1}, {10, 0.2}};
    const std::vector<CurvePoint> not_finite{{0, 0.1}, {10, nan}};
    const std::vector<CurvePoint> valid{{0, 0.1}, {10, 0.2}};

    expect_invalid_argument("empty curve", [&] { (void)samples_to_reach(empty, 0.5); });
    expect_invalid_argument("non-increasing samples", [&] { (void)samples_to_reach(unordered, 0.5); });
    expect_invalid_argument("non-finite score", [&] { (void)samples_to_reach(not_finite, 0.5); });
    expect_invalid_argument("non-finite target", [&] { (void)samples_to_reach(valid, nan); });
    expect_invalid_argument("single point mean", [&] { (void)mean_score(single); });
    expect_invalid_argument("compare with single point", [&] { (void)compare_pretraining(single, valid, 0.1); });
}

} // namespace

/* {
   "責務": {"main": "学習曲線の比較テストを順に実行する"},
   "処理": ["1: 各検査を実行する", "2: 1件でも失敗すれば終了コードを1にする"],
   "引数": {},
   "戻り値": {"exit_code": "全件成功で0、失敗で1"}
} */
int main() {
    try {
        test_samples_to_reach();
        test_mean_score();
        test_compare_pretraining();
        test_invalid_inputs_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_sample_efficiency_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_sample_efficiency_test passed\n";
    return 0;
}
