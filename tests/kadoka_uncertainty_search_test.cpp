#include "kadoka/uncertainty_search/uncertainty_budget.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <vector>

/*
{
  "責務": "条件が false ならテストを失敗させる",
  "処理": ["条件を検査し、偽なら例外を送出する"],
  "引数": { "condition": "検証条件", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら std::runtime_error"
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": "関数が std::invalid_argument で拒否することを検証する",
  "処理": ["関数を呼び、invalid_argument が出ることを確認する"],
  "引数": { "callable": "検証する呼び出し" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "例外が出なければ std::runtime_error"
}
*/
template <typename Callable> void expect_invalid(Callable callable) {
    try {
        callable();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid input should be rejected");
}

/*
{
  "責務": "不確かさに比例する配分、非負性、予算以下、不正入力の拒否を検査する",
  "処理": [
    "比例する整数配分と端数の扱いを確認する",
    "合計 0 と零の候補を確認する",
    "配分の検査で超過、負、非有限を拒否することを確認する",
    "不正な不確かさを拒否することを確認する"
  ],
  "引数": {},
  "戻り値": { "code": "成功なら 0" },
  "副作用": "標準出力へ結果を表示する",
  "エラー": "検査に失敗すると例外を送出し、終了コードは非 0"
}
*/
int main() {
    using kadoka::uncertainty_search::allocate_by_uncertainty;
    using kadoka::uncertainty_search::validate_allocation;
    const double inf = std::numeric_limits<double>::infinity();
    const double nan = std::numeric_limits<double>::quiet_NaN();

    // 不確かさ 1:2:1 は予算 400 を 100:200:100 へ比例配分する
    const auto even = allocate_by_uncertainty({1.0, 2.0, 1.0}, 400);
    check(even == std::vector<std::uint64_t>({100, 200, 100}), "proportional allocation");

    // 端数は床関数で切り捨て、合計は予算以下に収まる
    const auto odd = allocate_by_uncertainty({1.0, 1.0, 1.0}, 10);
    check(odd == std::vector<std::uint64_t>({3, 3, 3}), "floored allocation");
    check(std::accumulate(odd.begin(), odd.end(), std::uint64_t{0}) <= 10, "sum within budget");

    // 不確かさを定数倍しても配分は変わらない（比例）
    check(allocate_by_uncertainty({0.5, 1.0, 0.5}, 400) == even, "scale invariance");

    // 不確かさが 0 の候補は 0、全て 0 なら全候補 0
    check(allocate_by_uncertainty({0.0, 3.0}, 90) == std::vector<std::uint64_t>({0, 90}), "zero candidate");
    check(allocate_by_uncertainty({0.0, 0.0}, 90) == std::vector<std::uint64_t>({0, 0}), "all zero");

    // 予算 0 は全て 0
    check(allocate_by_uncertainty({1.0, 2.0}, 0) == std::vector<std::uint64_t>({0, 0}), "zero budget");

    // 大きな予算でも合計は予算以下
    const auto large = allocate_by_uncertainty({0.1, 0.7, 0.3, 0.9}, 1'000'000'007ULL);
    check(std::accumulate(large.begin(), large.end(), std::uint64_t{0}) <= 1'000'000'007ULL, "large budget");

    // 配分結果は検査を通る
    validate_allocation({100.0, 200.0, 100.0}, 400.0);
    validate_allocation({0.0, 0.0}, 0.0);
    validate_allocation({}, 0.0);

    // 予算超過、負、非有限は拒否する
    expect_invalid([] { validate_allocation({300.0, 101.0}, 400.0); });
    expect_invalid([] { validate_allocation({-1.0, 5.0}, 400.0); });
    expect_invalid([=] { validate_allocation({inf, 1.0}, 400.0); });
    expect_invalid([=] { validate_allocation({nan}, 400.0); });
    expect_invalid([=] { validate_allocation({1.0}, nan); });
    expect_invalid([=] { validate_allocation({1.0}, -1.0); });

    // 不確かさの空、負、非有限、合計の非有限は拒否する
    expect_invalid([] { (void)allocate_by_uncertainty({}, 10); });
    expect_invalid([] { (void)allocate_by_uncertainty({1.0, -0.5}, 10); });
    expect_invalid([=] { (void)allocate_by_uncertainty({1.0, nan}, 10); });
    expect_invalid([=] { (void)allocate_by_uncertainty({inf}, 10); });
    expect_invalid([] { (void)allocate_by_uncertainty({1e308, 1e308}, 10); });

    // 順位が明確な候補（首位の下端より上端が低い）には探索量を使わない
    using kadoka::uncertainty_search::allocate_racing_budget;
    using kadoka::uncertainty_search::select_ambiguous_candidates;
    const auto clear = select_ambiguous_candidates({10.0, 5.0, 1.0}, {1.0, 1.0, 1.0});
    check(clear == std::vector<bool>({false, false, false}), "clear ranking is not ambiguous");
    check(allocate_racing_budget({10.0, 5.0, 1.0}, {1.0, 1.0, 1.0}, 100) == std::vector<std::uint64_t>({0, 0, 0}),
          "clear ranking gets no budget");

    // 首位と 2 位の区間が重なる候補だけに配分し、区間の外の候補は 0 のままにする
    const std::vector<double> close_scores{10.0, 9.5, 1.0};
    const std::vector<double> close_radii{1.0, 1.0, 0.5};
    check(select_ambiguous_candidates(close_scores, close_radii) == std::vector<bool>({true, true, false}),
          "overlapping leader and rival are ambiguous");
    const auto racing = allocate_racing_budget(close_scores, close_radii, 100);
    check(racing == std::vector<std::uint64_t>({50, 50, 0}), "budget goes to ambiguous candidates");

    // 同じ入力を全候補へ均等に配る場合と比べ、探索量を受け取る候補数が減る
    std::size_t receivers = 0;
    for (const auto units : racing)
        receivers += units > 0 ? 1 : 0;
    check(receivers < close_scores.size(), "fewer candidates receive budget than uniform");

    // 端の接触（等号）は重なるとみなす
    check(select_ambiguous_candidates({10.0, 8.0}, {1.0, 1.0}) == std::vector<bool>({true, true}),
          "touching interval counts as overlap");
    check(select_ambiguous_candidates({10.0, 7.9}, {1.0, 1.0}) == std::vector<bool>({false, false}),
          "separated interval is not ambiguous");

    // 候補が 1 件なら比べる相手がないため不確かではない
    check(select_ambiguous_candidates({3.0}, {5.0}) == std::vector<bool>({false}), "single candidate");

    // 同値は先頭を首位とし、両方とも不確かとする
    check(select_ambiguous_candidates({5.0, 5.0}, {1.0, 1.0}) == std::vector<bool>({true, true}), "tie");

    // 不確かな候補の半幅が全て 0 なら配分は 0
    check(allocate_racing_budget({10.0, 9.5}, {0.0, 0.0}, 100) == std::vector<std::uint64_t>({0, 0}),
          "zero radii get no budget");

    // 打ち切り規則: 不確かな候補があり上限未満なら続行、無い・上限到達で停止（#284 仮の上限）
    using kadoka::uncertainty_search::kDefaultMaxRacingRounds;
    using kadoka::uncertainty_search::should_continue_racing;
    check(should_continue_racing({true, false}, 0, kDefaultMaxRacingRounds), "continue below cap");
    check(!should_continue_racing({false, false}, 0, kDefaultMaxRacingRounds), "stop when nothing ambiguous");
    check(!should_continue_racing({true, false}, kDefaultMaxRacingRounds, kDefaultMaxRacingRounds), "stop at cap");
    check(!should_continue_racing({true}, 5, 3), "stop above cap");

    // 不正入力（上限 0、判定の空）は拒否する
    expect_invalid([] { (void)should_continue_racing({true}, 0, 0); });
    expect_invalid([] { (void)should_continue_racing({}, 0, 1); });

    // 不正入力（件数の不一致、空、非有限、負の半幅）は拒否する
    expect_invalid([] { (void)select_ambiguous_candidates({}, {}); });
    expect_invalid([] { (void)select_ambiguous_candidates({1.0, 2.0}, {1.0}); });
    expect_invalid([=] { (void)select_ambiguous_candidates({nan, 1.0}, {1.0, 1.0}); });
    expect_invalid([=] { (void)select_ambiguous_candidates({1.0, inf}, {1.0, 1.0}); });
    expect_invalid([] { (void)select_ambiguous_candidates({1.0, 2.0}, {1.0, -1.0}); });
    expect_invalid([=] { (void)allocate_racing_budget({1.0, 2.0}, {1.0, nan}, 10); });

    std::cout << "kadoka_uncertainty_search_test: ok\n";
    return 0;
}
