#include "kadoka/learned_compute/win_rate_judge.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>

using kadoka::learned_compute::judge_win_rate;
using kadoka::learned_compute::PairedResultCounts;
using kadoka::learned_compute::WinRateJudgement;

/*
{
  "責務": {
    "check": "条件がfalseならテストを失敗させる"
  },
  "処理": [
    "1: 条件が偽なら例外を投げる"
  ],
  "引数": {
    "condition": "検証条件",
    "message": "失敗理由"
  },
  "戻り値": {},
  "副作用": {},
  "エラー": {
    "runtime_error": "条件が偽"
  }
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "near": "2つの実数が許容誤差以内で一致するかを判定する"
  },
  "処理": [
    "1: 差の絶対値が許容誤差以下なら真を返す"
  ],
  "引数": {
    "actual": "実際の値",
    "expected": "期待する値",
    "tolerance": "許容誤差"
  },
  "戻り値": {
    "near": "許容誤差以内ならtrue"
  },
  "副作用": {},
  "エラー": {}
}
*/
bool near(const double actual, const double expected, const double tolerance) {
    return std::fabs(actual - expected) <= tolerance;
}

/*
{
  "責務": {
    "test_known_values": "既知のWilson区間と判定を検証する"
  },
  "処理": [
    "1: 10勝0敗の下限が約0.7225で基準を上回ることを確かめる",
    "2: 5勝5敗が基準を上回らないことを確かめる",
    "3: 600勝400敗（n=1000）の下限が約0.5693で基準を上回ることを確かめる",
    "4: 引き分けだけの対局は得点率0.5として扱うことを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "標準出力へ結果を書かない",
  "エラー": {
    "runtime_error": "期待と異なる結果"
  }
}
*/
void test_known_values() {
    const WinRateJudgement sweep = judge_win_rate(PairedResultCounts{10, 0, 0});
    check(sweep.games == 10, "games must be the sum of results");
    check(near(sweep.score_rate, 1.0, 1e-12), "all wins must give score 1");
    check(near(sweep.wilson_lower_bound, 0.7225, 1e-3), "Wilson lower bound for 10-0 is wrong");
    check(sweep.wilson_upper_bound <= 1.0, "upper bound must not exceed 1");
    check(sweep.higher_than_baseline, "10-0 must be judged higher than baseline");

    const WinRateJudgement even = judge_win_rate(PairedResultCounts{5, 0, 5});
    check(near(even.score_rate, 0.5, 1e-12), "5-5 must give score 0.5");
    check(!even.higher_than_baseline, "5-5 must not be judged higher than baseline");

    const WinRateJudgement large = judge_win_rate(PairedResultCounts{600, 0, 400});
    check(near(large.score_rate, 0.6, 1e-12), "600-400 must give score 0.6");
    check(near(large.wilson_lower_bound, 0.5693, 1e-3), "Wilson lower bound for 600-400 is wrong");
    check(large.higher_than_baseline, "600-400 must be judged higher than baseline");

    const WinRateJudgement draws = judge_win_rate(PairedResultCounts{0, 10, 0});
    check(near(draws.score_rate, 0.5, 1e-12), "draws must count as half a point");
    check(!draws.higher_than_baseline, "all draws must not be judged higher than baseline");
}

/*
{
  "責務": {
    "test_interval_properties": "信頼区間の性質（範囲・点推定を含む・勝ち数に対する単調性）を検証する"
  },
  "処理": [
    "1: 下限と上限が0から1の範囲にあり、得点率を含むことを確かめる",
    "2: 同じ対局数で勝ち数を増やすと得点率と下限が増えることを確かめる",
    "3: 対局数を増やすと同じ得点率でも下限が上がることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {
    "runtime_error": "性質が成り立たない"
  }
}
*/
void test_interval_properties() {
    double previous_lower = -1.0;
    for (std::uint64_t wins = 0; wins <= 20; ++wins) {
        const WinRateJudgement judgement = judge_win_rate(PairedResultCounts{wins, 0, 20 - wins});
        check(judgement.wilson_lower_bound >= 0.0 && judgement.wilson_upper_bound <= 1.0,
              "interval must stay within [0, 1]");
        check(judgement.wilson_lower_bound <= judgement.score_rate + 1e-12 &&
                  judgement.score_rate <= judgement.wilson_upper_bound + 1e-12,
              "interval must contain the score rate");
        check(judgement.wilson_lower_bound > previous_lower, "lower bound must increase with wins");
        previous_lower = judgement.wilson_lower_bound;
    }

    const WinRateJudgement small = judge_win_rate(PairedResultCounts{6, 0, 4});
    const WinRateJudgement large = judge_win_rate(PairedResultCounts{600, 0, 400});
    check(near(small.score_rate, large.score_rate, 1e-12), "test setup: score rates must match");
    check(large.wilson_lower_bound > small.wilson_lower_bound,
          "more games with the same rate must raise the lower bound");
}

/*
{
  "責務": {
    "test_invalid_input": "対局数0と大きすぎる入力が拒否されることを検証する"
  },
  "処理": [
    "1: 全て0の対局数で例外が出ることを確かめる",
    "2: 2^53を超える勝ち数で例外が出ることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {
    "runtime_error": "不正な入力が受理された"
  }
}
*/
void test_invalid_input() {
    bool zero_rejected = false;
    try {
        (void)judge_win_rate(PairedResultCounts{0, 0, 0});
    } catch (const std::invalid_argument&) {
        zero_rejected = true;
    }
    check(zero_rejected, "zero games must be rejected");

    bool large_rejected = false;
    try {
        (void)judge_win_rate(PairedResultCounts{std::uint64_t{1} << 53 | 1U, 0, 0});
    } catch (const std::invalid_argument&) {
        large_rejected = true;
    }
    check(large_rejected, "game counts above 2^53 must be rejected");
}

/*
{
  "責務": {
    "main": "判定関数の既知値・性質・不正入力の試験を順に実行する"
  },
  "処理": [
    "1: 各試験を実行する",
    "2: 失敗があれば理由を標準エラーへ出して1を返す"
  ],
  "引数": {},
  "戻り値": {
    "exit_code": "全試験が成功すれば0、失敗すれば1"
  },
  "副作用": "失敗時に標準エラーへ書く",
  "エラー": {}
}
*/
int main() {
    try {
        test_known_values();
        test_interval_properties();
        test_invalid_input();
    } catch (const std::exception& error) {
        std::cerr << "learned_compute_win_rate_judge_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
