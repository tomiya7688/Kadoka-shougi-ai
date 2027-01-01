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

    // racing の淘汰: 最良の下限より上限が低い候補だけを外し、同点は残す
    using kadoka::uncertainty_search::contested_candidates;
    check(contested_candidates({4.0, 3.0, 1.0}, {0.5, 0.5, 0.5}) == std::vector<bool>({true, true, false}),
          "racing eliminates separated candidate and keeps ties");
    check(contested_candidates({2.0}, {0.0}) == std::vector<bool>({true}), "single candidate is contested");
    check(contested_candidates({1.0, 1.0}, {0.0, 0.0}) == std::vector<bool>({true, true}), "equal candidates");
    check(contested_candidates({0.0, 10.0}, {100.0, 0.0}) == std::vector<bool>({true, true}), "wide radius keeps all");

    // 空、件数不一致、非有限、半幅の負は拒否する
    expect_invalid([] { (void)contested_candidates({}, {}); });
    expect_invalid([] { (void)contested_candidates({1.0, 2.0}, {0.5}); });
    expect_invalid([] { (void)contested_candidates({1.0}, {-0.1}); });
    expect_invalid([=] { (void)contested_candidates({nan}, {0.1}); });
    expect_invalid([=] { (void)contested_candidates({1.0}, {inf}); });
    expect_invalid([] { (void)contested_candidates({1e308, 1.0}, {1e308, 0.0}); });

    std::cout << "kadoka_uncertainty_search_test: ok\n";
    return 0;
}
