#include "kadoka/lyrical_slime/exploration_metrics.hpp"

#include <iostream>
#include <limits>
#include <stdexcept>

using namespace kadoka::lyrical_slime;

namespace {

int g_failures = 0;

/*
{
  "責務": {
    "require": "条件を1件の検証として数え、失敗を行番号つきで標準エラーへ出す"
  },
  "引数": {
    "condition": "検証する条件",
    "text": "条件の文字列",
    "line": "呼び出し行"
  },
  "副作用": "失敗時に標準エラーへ出力し、失敗数を増やす"
}
*/
void require(bool condition, const char* text, int line) {
    if (!condition) {
        ++g_failures;
        std::cerr << "FAILED line " << line << ": " << text << "\n";
    }
}

#define REQUIRE(cond) require((cond), #cond, __LINE__)

/*
{
  "責務": {
    "expect_throws_invalid_argument": "関数がstd::invalid_argumentを投げることを検証する"
  },
  "引数": {
    "action": "検証する処理",
    "line": "呼び出し行"
  },
  "副作用": "期待と違えば失敗数を増やす"
}
*/
template <typename Action> void expect_throws_invalid_argument(Action action, int line) {
    try {
        action();
        require(false, "std::invalid_argument was expected", line);
    } catch (const std::invalid_argument&) {
        require(true, "", line);
    }
}

#define EXPECT_THROWS(expr) expect_throws_invalid_argument([&]() { expr; }, __LINE__)

/*
{
  "責務": {
    "test_search_capacity": "SearchCapacity が評価回数を wall-clock 秒で割った値になることを検証する"
  },
  "処理": [
    "5000 回を 1 秒で割ると 5000 になる",
    "500 回を 0.5 秒で割ると 1000 になる"
  ],
  "副作用": "失敗時に失敗数を増やす"
}
*/
void test_search_capacity() {
    REQUIRE(search_capacity(5000, 1.0) == 5000.0);
    REQUIRE(search_capacity(500, 0.5) == 1000.0);
    REQUIRE(search_capacity(0, 10.0) == 0.0);
}

/*
{
  "責務": {
    "test_search_capacity_rejects_bad_time": "wall-clock 時間が 0 以下や有限でない時に拒否することを検証する"
  },
  "処理": [
    "0 秒、負の秒、NaN、無限大を std::invalid_argument として拒否する"
  ],
  "副作用": "期待と違えば失敗数を増やす"
}
*/
void test_search_capacity_rejects_bad_time() {
    EXPECT_THROWS(search_capacity(1, 0.0));
    EXPECT_THROWS(search_capacity(1, -1.0));
    EXPECT_THROWS(search_capacity(1, std::numeric_limits<double>::quiet_NaN()));
    EXPECT_THROWS(search_capacity(1, std::numeric_limits<double>::infinity()));
}

/*
{
  "責務": {
    "test_exploration_gain": "ExplorationGain が FullRating と RawRating の差になることを検証する"
  },
  "処理": [
    "Full が Raw より高い時は正の値になる",
    "Full が Raw より低い時は負の値になり、符号も保たれる",
    "同じ値なら 0 になる"
  ],
  "副作用": "失敗時に失敗数を増やす"
}
*/
void test_exploration_gain() {
    REQUIRE(exploration_gain(1500.0, 1400.0) == 100.0);
    REQUIRE(exploration_gain(1400.0, 1500.0) == -100.0);
    REQUIRE(exploration_gain(1234.5, 1234.5) == 0.0);
}

/*
{
  "責務": {
    "test_exploration_gain_rejects_non_finite": "レーティングが有限でない時に拒否することを検証する"
  },
  "処理": [
    "NaN と無限大を std::invalid_argument として拒否する"
  ],
  "副作用": "期待と違えば失敗数を増やす"
}
*/
void test_exploration_gain_rejects_non_finite() {
    EXPECT_THROWS(exploration_gain(std::numeric_limits<double>::quiet_NaN(), 0.0));
    EXPECT_THROWS(exploration_gain(0.0, std::numeric_limits<double>::infinity()));
}

} // namespace

/*
{
  "責務": {
    "main": "リリカルスライムの探索量の指標（SearchCapacity と ExplorationGain）の式を検証する"
  },
  "戻り値": "失敗が 0 件なら 0、1 件以上なら 1"
}
*/
int main() {
    test_search_capacity();
    test_search_capacity_rejects_bad_time();
    test_exploration_gain();
    test_exploration_gain_rejects_non_finite();
    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "lyrical_slime_exploration_metrics_test passed\n";
    return 0;
}
