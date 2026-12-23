#include "kadoka/curriculum/adaptive_curriculum.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::curriculum::aggregate_gains;
using kadoka::curriculum::allocate_shares;
using kadoka::curriculum::CurriculumPolicy;
using kadoka::curriculum::GainObservation;
using kadoka::curriculum::SourceGain;

/* {
  "責務": "[require: Releaseでも回帰条件を評価し、失敗理由を報告する]",
  "処理": ["1: 条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": "なし",
  "エラー": "期待条件が偽なら runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "[near: 2つの浮動小数が許容誤差内で等しいかを判定する]",
  "処理": ["1: 差の絶対値を許容誤差と比べる"],
  "引数": {"lhs": "比較値", "rhs": "比較値"},
  "戻り値": "許容誤差内なら true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-9;
}

/* {
  "責務": "[expect_invalid: 関数が invalid_argument を送出することを確認する]",
  "処理": ["1: 関数を実行する", "2: invalid_argument なら成功、それ以外は失敗にする"],
  "引数": {"action": "実行する処理", "message": "失敗理由"},
  "戻り値": "なし",
  "エラー": "送出されなければ runtime_error"
} */
template <typename Action> void expect_invalid(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "[aggregate_gains_means_and_empty: 分布ごとの平均と観測なしの0を検証する]",
  "処理": ["1: 2件の観測の平均を確認する", "2: 観測の無い分布が 0 と 0件になることを確認する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void aggregate_gains_means_and_empty() {
    const std::vector<GainObservation> observations = {{0, 0.2}, {0, 0.4}, {2, -0.1}};
    const auto gains = aggregate_gains(observations, 3);
    require(gains.size() == 3, "集計の要素数が分布数と違う");
    require(near(gains[0].mean_improvement, 0.3) && gains[0].observations == 2, "平均が合わない");
    require(near(gains[1].mean_improvement, 0.0) && gains[1].observations == 0, "観測なしは 0 にする");
    require(near(gains[2].mean_improvement, -0.1) && gains[2].observations == 1, "負の改善量が合わない");
    require(aggregate_gains({}, 2).size() == 2, "空の観測を受け付けない");
}

/* {
  "責務": "[aggregate_gains_rejects_invalid: 不正な添字・非有限値・分布0を拒否することを検証する]",
  "処理": ["1: 範囲外の添字を拒否する", "2: NaN の改善量を拒否する", "3: 分布数 0 を拒否する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されなければ runtime_error"
} */
void aggregate_gains_rejects_invalid() {
    const std::vector<GainObservation> out_of_range = {{5, 0.1}};
    expect_invalid([&] { aggregate_gains(out_of_range, 2); }, "範囲外の添字を拒否しない");
    const std::vector<GainObservation> nan_value = {{0, std::numeric_limits<double>::quiet_NaN()}};
    expect_invalid([&] { aggregate_gains(nan_value, 2); }, "NaN を拒否しない");
    expect_invalid([&] { aggregate_gains({}, 0); }, "分布数 0 を拒否しない");
}

/* {
  "責務": "[allocate_uniform_without_effect: 効きが無ければ均等に配ることを検証する]",
  "処理": ["1: 全分布の効きが 0 以下の場合に均等になることを確認する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void allocate_uniform_without_effect() {
    const std::vector<SourceGain> gains = {{0.0, 0}, {-0.3, 2}, {0.0, 1}, {-0.1, 4}};
    const auto shares = allocate_shares(gains, CurriculumPolicy{0.05, 0.5});
    for (const double share : shares)
        require(near(share, 0.25), "効きが無いのに均等でない");
}

/* {
  "責務": "[allocate_favors_effective_keeps_floor: 効きの良い分布を多く配り、下限と合計1を保つことを検証する]",
  "処理": ["1: 0.3 と 0.1 と負と無観測の4分布で、比例配分と下限を確認する", "2: 合計が 1 であることを確認する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void allocate_favors_effective_keeps_floor() {
    const std::vector<SourceGain> gains = {{0.3, 3}, {0.1, 3}, {-0.2, 3}, {0.0, 0}};
    const auto shares = allocate_shares(gains, CurriculumPolicy{0.05, 0.0});
    // 余り 0.8 を効き 0.3:0.1 で配る。負と無観測は効き 0 のため下限だけになる。
    require(near(shares[0], 0.65), "効きの良い分布の割合が合わない");
    require(near(shares[1], 0.25), "次点の割合が合わない");
    require(near(shares[2], 0.05) && near(shares[3], 0.05), "効きの無い分布が下限にならない");
    double total = 0.0;
    for (const double share : shares) {
        require(share >= 0.05 - 1e-9, "下限を下回った");
        total += share;
    }
    require(near(total, 1.0), "合計が 1 にならない");
}

/* {
  "責務": "[allocate_previous_mixing: 前回配分との慣性による混ぜ方を検証する]",
  "処理": ["1: 慣性 0 は今回の配分、慣性 1 は前回配分をそのまま返すことを確認する", "2: 慣性 0.5 の混ぜ方を確認する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void allocate_previous_mixing() {
    const std::vector<SourceGain> gains = {{0.3, 3}, {0.1, 3}, {0.0, 0}, {0.0, 0}};
    const std::vector<double> previous = {0.1, 0.1, 0.4, 0.4};
    const auto now = allocate_shares(gains, CurriculumPolicy{0.05, 0.0}, previous);
    const auto keep = allocate_shares(gains, CurriculumPolicy{0.05, 1.0}, previous);
    require(near(keep[0], 0.1) && near(keep[2], 0.4), "慣性 1 で前回配分を返さない");
    const auto half = allocate_shares(gains, CurriculumPolicy{0.05, 0.5}, previous);
    for (std::size_t i = 0; i < 4; ++i)
        require(near(half[i], 0.5 * now[i] + 0.5 * previous[i]), "慣性 0.5 の混ぜ方が合わない");
    double total = 0.0;
    for (const double share : half)
        total += share;
    require(near(total, 1.0), "慣性を使っても合計が 1 にならない");
}

/* {
  "責務": "[allocate_rejects_invalid: 不正な方針・集計・前回配分を拒否することを検証する]",
  "処理": ["1: 分布0・下限の合計超過・慣性範囲外を拒否する", "2: 前回配分の要素数違い・下限未満・負値を拒否する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されなければ runtime_error"
} */
void allocate_rejects_invalid() {
    const std::vector<SourceGain> gains = {{0.1, 1}, {0.2, 1}};
    expect_invalid([&] { allocate_shares({}, CurriculumPolicy{}); }, "分布数 0 を拒否しない");
    expect_invalid([&] { allocate_shares(gains, CurriculumPolicy{0.6, 0.0}); }, "下限の合計超過を拒否しない");
    expect_invalid([&] { allocate_shares(gains, CurriculumPolicy{0.05, 1.5}); }, "慣性の範囲外を拒否しない");
    expect_invalid([&] { allocate_shares(gains, CurriculumPolicy{-0.1, 0.0}); }, "負の下限を拒否しない");
    const std::vector<double> short_previous = {0.5};
    expect_invalid([&] { allocate_shares(gains, CurriculumPolicy{}, short_previous); }, "要素数違いを拒否しない");
    const std::vector<double> below_floor = {0.01, 0.99};
    expect_invalid([&] { allocate_shares(gains, CurriculumPolicy{0.05, 0.5}, below_floor); }, "下限未満を拒否しない");
    const std::vector<double> negative = {-0.5, 1.5};
    expect_invalid([&] { allocate_shares(gains, CurriculumPolicy{}, negative); }, "負の前回配分を拒否しない");
}

} // namespace

int main() {
    try {
        aggregate_gains_means_and_empty();
        aggregate_gains_rejects_invalid();
        allocate_uniform_without_effect();
        allocate_favors_effective_keeps_floor();
        allocate_previous_mixing();
        allocate_rejects_invalid();
    } catch (const std::exception& error) {
        std::cerr << "adaptive_curriculum_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "adaptive_curriculum_test passed\n";
    return 0;
}
