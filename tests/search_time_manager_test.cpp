#include "kadoka/search_time_manager/search_time_manager.hpp"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::search_time_manager;

/* {
  "責務": "[require: 条件が偽なら失敗理由つきで例外を送出する]",
  "引数": "[condition: 期待条件] [message: 失敗理由]",
  "戻り値": "[なし]",
  "エラー": "[期待条件が偽なら runtime_error]"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "[test_budget_bounds: 思考時間が残り時間と安全余裕を超えず、soft が hard を超えないことを確かめる]",
  "処理": "[1: 残り時間の複数の値について begin を呼ぶ] [2: hard が残り時間から安全余裕を引いた値以下であることを確かめる] [3: soft が 0 以上 hard 以下であることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[条件が偽なら runtime_error]"
} */
void test_budget_bounds() {
    const TimeManagerConfig config{};
    for (const std::int64_t remaining : {0, 10, 50, 51, 1000, 10000, 600000}) {
        for (const double complexity : {0.0, 0.5, 1.0}) {
            const TimeBudget budget = begin(remaining, complexity, config);
            const std::int64_t usable = remaining > config.safety_margin_ms ? remaining - config.safety_margin_ms : 0;
            require(budget.hard_ms >= 0 && budget.hard_ms <= usable, "hard は安全余裕を引いた時間以下にする");
            require(budget.soft_ms >= 0 && budget.soft_ms <= budget.hard_ms, "soft は 0 以上 hard 以下にする");
        }
    }
}

/* {
  "責務": "[test_zero_budget_when_margin_consumes_time: 残り時間が安全余裕以下なら思考時間を0にすることを確かめる]",
  "処理": "[1: 残り時間が安全余裕と同じ時の予算を求める] [2: soft と hard が 0 であることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[条件が偽なら runtime_error]"
} */
void test_zero_budget_when_margin_consumes_time() {
    const TimeManagerConfig config{};
    const TimeBudget budget = begin(config.safety_margin_ms, 0.5, config);
    require(budget.soft_ms == 0 && budget.hard_ms == 0, "安全余裕以下の残り時間では思考時間を0にする");
}

/* {
  "責務": "[test_complexity_extends_soft: 複雑な局面ほど soft が伸び、hard は変わらないことを確かめる]",
  "処理": "[1: 複雑度0と1で begin を呼ぶ] [2: 複雑度1の soft が大きいことを確かめる] [3: hard が同じであることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[条件が偽なら runtime_error]"
} */
void test_complexity_extends_soft() {
    const TimeManagerConfig config{};
    const TimeBudget simple = begin(30000, 0.0, config);
    const TimeBudget complex = begin(30000, 1.0, config);
    require(complex.soft_ms > simple.soft_ms, "複雑な局面では soft を伸ばす");
    require(complex.hard_ms == simple.hard_ms, "複雑度は hard を変えない");
}

/* {
  "責務": "[test_continue_decisions: 経過時間と信頼度に応じて継続・停止の判断が正しいことを確かめる]",
  "処理": "[1: soft 未満では信頼度が高くても継続する] [2: soft 以上で信頼度が閾値未満なら hard まで継続する] [3: soft 以上で信頼度が閾値以上なら信頼度で終了する] [4: hard 以上なら信頼度に関係なく終了する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[条件が偽なら runtime_error]"
} */
void test_continue_decisions() {
    const TimeManagerConfig config{};
    const TimeBudget budget{100, 300};
    require(should_continue(budget, 99, 1.0, config) == TimeDecision::Continue, "soft 未満は継続する");
    require(should_continue(budget, 100, 0.1, config) == TimeDecision::Continue, "soft 以上で信頼度が低ければ継続する");
    require(should_continue(budget, 150, 0.8, config) == TimeDecision::StopSoftConfident,
            "soft 以上で閾値以上の信頼度なら終了する");
    require(should_continue(budget, 299, 0.79, config) == TimeDecision::Continue, "閾値の直前は hard まで継続する");
    require(should_continue(budget, 300, 0.0, config) == TimeDecision::StopHardDeadline,
            "hard 以上は信頼度が低くても終了する");
    require(should_continue(budget, 300, 1.0, config) == TimeDecision::StopHardDeadline,
            "hard 以上は信頼度が高くても終了する");
}

/* {
  "責務": "[test_rejects_invalid_input: 範囲外の入力と設定を std::invalid_argument で拒否することを確かめる]",
  "処理": "[1: 負の残り時間・範囲外の複雑度・範囲外の信頼度・soft が hard を超える予算・範囲外の設定を順に渡す] [2: いずれも拒否されることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[拒否されない入力があれば runtime_error]"
} */
void test_rejects_invalid_input() {
    const TimeManagerConfig config{};
    bool rejected = false;

    rejected = false;
    try {
        (void)begin(-1, 0.5, config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "負の残り時間を拒否する");

    rejected = false;
    try {
        (void)begin(1000, 1.5, config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "複雑度が 1 を超えるものを拒否する");

    rejected = false;
    try {
        (void)should_continue(TimeBudget{100, 300}, -1, 0.5, config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "負の経過時間を拒否する");

    rejected = false;
    try {
        (void)should_continue(TimeBudget{100, 300}, 10, 1.1, config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "信頼度が 1 を超えるものを拒否する");

    rejected = false;
    try {
        (void)should_continue(TimeBudget{300, 100}, 10, 0.5, config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "soft が hard を超える予算を拒否する");

    rejected = false;
    TimeManagerConfig bad{};
    bad.expected_moves_left = 0.5;
    try {
        (void)begin(1000, 0.5, bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "残りの手数の見込みが 1 未満の設定を拒否する");
}

} /* namespace */

int main() {
    try {
        test_budget_bounds();
        test_zero_budget_when_margin_consumes_time();
        test_complexity_extends_soft();
        test_continue_decisions();
        test_rejects_invalid_input();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
