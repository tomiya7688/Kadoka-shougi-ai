#include "kadoka/meta_selector/meta_selector.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::meta_selector::BudgetContract;
using kadoka::meta_selector::BudgetMeter;
using kadoka::meta_selector::BudgetStatus;
using kadoka::meta_selector::DecisionContext;
using kadoka::meta_selector::MillisecondClock;
using kadoka::meta_selector::RouteDecision;
using kadoka::meta_selector::RouteReason;
using kadoka::meta_selector::RouteRule;
using kadoka::meta_selector::StrategyRouter;

/*
{
  "責務": {
    "require": "Releaseでも回帰条件を評価し、失敗理由を報告する"
  },
  "処理": [
    "1: 条件が偽なら例外を送出する"
  ],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": {},
  "エラー": {
    "std::runtime_error": "期待条件が偽"
  }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": {
    "FakeClock": "テストで時刻を明示的に進める決定的な時計を作る"
  },
  "フィールド": {
    "now_ms": "現在の時刻（ms）。clockの戻り値と共有する"
  },
  "補足": [
    "時計の関数は now_ms を読むだけで、状態を変えない"
  ]
}
*/
struct FakeClock {
    std::shared_ptr<std::int64_t> now_ms = std::make_shared<std::int64_t>(0);

    /*
    {
      "責務": {
        "clock": "現在の時刻を返す時計を作る"
      },
      "戻り値": {
        "clock": "呼ぶたびに now_ms を返す関数"
      },
      "副作用": {
        "なし": "時計の関数は読むだけ"
      }
    }
    */
    [[nodiscard]] MillisecondClock clock() const {
        auto now = now_ms;
        return [now]() { return std::chrono::milliseconds(*now); };
    }
};

/*
{
  "責務": {
    "make_context": "テスト用の文脈を作る"
  },
  "引数": {
    "game": "ゲーム名",
    "situation": "局面の区分",
    "legal_moves": "合法手数",
    "confidence": "確信度（無ければnullopt）"
  },
  "戻り値": {
    "context": "判断の文脈"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
DecisionContext make_context(const std::string& game, const std::string& situation, std::uint64_t legal_moves,
                             std::optional<double> confidence) {
    DecisionContext context;
    context.game = game;
    context.situation = situation;
    context.legal_move_count = legal_moves;
    context.confidence = confidence;
    return context;
}

/*
{
  "責務": {
    "make_router": "テスト用に、確信度で切り替える3つのルールと代わりのルールを持つ選択器を作る"
  },
  "処理": [
    "1: 確信度0.8以上なら軽い方式を選ぶ",
    "2: 確信度0.4未満なら深い探索を選ぶ",
    "3: 将棋の終盤だけは別の方式を先に選ぶ（先頭のルール）"
  ],
  "戻り値": {
    "router": "テスト用の選択器"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
StrategyRouter make_router() {
    std::vector<RouteRule> rules;
    RouteRule endgame;
    endgame.strategy = "endgame_search";
    endgame.game = "shogi";
    endgame.situation = "endgame";
    rules.push_back(endgame);

    RouteRule confident;
    confident.strategy = "light_policy";
    confident.min_confidence = 0.8;
    rules.push_back(confident);

    RouteRule uncertain;
    uncertain.strategy = "deep_search";
    uncertain.max_confidence = 0.4;
    rules.push_back(uncertain);

    return StrategyRouter(rules, "fixed_fallback");
}

/*
{
  "責務": {
    "test_same_input_same_strategy": "同じ文脈と同じ予算の状態なら、何度呼んでも同じStrategyが選ばれることを確かめる"
  },
  "処理": [
    "1: 同じ入力で3回選ぶ",
    "2: 3回とも同じ名前と理由になることを確かめる"
  ],
  "エラー": {
    "std::runtime_error": "結果が一致しない"
  }
}
*/
void test_same_input_same_strategy() {
    const StrategyRouter router = make_router();
    FakeClock clock;
    const BudgetMeter meter(BudgetContract{}, clock.clock());
    const DecisionContext context = make_context("shogi", "middlegame", 40, 0.9);
    const RouteDecision first = router.route(context, meter);
    for (int i = 0; i < 3; ++i) {
        const RouteDecision again = router.route(context, meter);
        require(again.strategy == first.strategy && again.reason == first.reason, "same input must route the same");
    }
    require(first.strategy == "light_policy", "confident context must pick light_policy");
    require(first.reason == RouteReason::RuleMatched && first.rule_index == std::optional<std::size_t>{1},
            "matched rule index must be reported");
}

/*
{
  "責務": {
    "test_rule_order_and_matching": "ルールは先頭から最初に一致したものが選ばれ、確信度が無い文脈は確信度の範囲に一致しないことを確かめる"
  },
  "処理": [
    "1: 将棋の終盤は先頭のルールが優先されることを確かめる",
    "2: 確信度が低い文脈は深い探索になることを確かめる",
    "3: 確信度が無い文脈は確信度のルールに一致せず、代わりになることを確かめる",
    "4: 別のゲームの終盤はゲームの条件で一致しないことを確かめる"
  ],
  "エラー": {
    "std::runtime_error": "期待と違う選択"
  }
}
*/
void test_rule_order_and_matching() {
    const StrategyRouter router = make_router();
    FakeClock clock;
    const BudgetMeter meter(BudgetContract{}, clock.clock());

    const RouteDecision endgame = router.route(make_context("shogi", "endgame", 10, 0.1), meter);
    require(endgame.strategy == "endgame_search" && endgame.rule_index == std::optional<std::size_t>{0},
            "first matching rule must win even when later rules also match");

    const RouteDecision uncertain = router.route(make_context("chess", "middlegame", 30, 0.2), meter);
    require(uncertain.strategy == "deep_search" && uncertain.reason == RouteReason::RuleMatched,
            "low confidence must pick deep_search");

    const RouteDecision unknown = router.route(make_context("chess", "middlegame", 30, std::nullopt), meter);
    require(unknown.strategy == "fixed_fallback" && unknown.reason == RouteReason::NoRuleMatched,
            "missing confidence must not satisfy confidence rules");
    require(unknown.is_fallback(), "no matching rule must be a fallback");

    const RouteDecision other = router.route(make_context("othello", "endgame", 10, 0.1), meter);
    require(other.strategy == "deep_search", "game and situation filters must not match other games");
}

/*
{
  "責務": {
    "test_time_exhausted_falls_back": "時間上限に達すると、一致するルールがあっても代わりへ回ることを確かめる"
  },
  "処理": [
    "1: 時間上限の前は一致したルールを選ぶ",
    "2: 時間上限に達したら代わりを選ぶ",
    "3: 時計が戻った場合は経過を0とみなし、予算切れにしない（状態は時計から毎回求める）"
  ],
  "エラー": {
    "std::runtime_error": "期待と違う選択"
  }
}
*/
void test_time_exhausted_falls_back() {
    const StrategyRouter router = make_router();
    FakeClock clock;
    *clock.now_ms = 1000;
    BudgetContract contract;
    contract.time_limit = std::chrono::milliseconds(50);
    const BudgetMeter meter(contract, clock.clock());
    const DecisionContext context = make_context("chess", "middlegame", 30, 0.9);

    *clock.now_ms = 1049;
    const RouteDecision before = router.route(context, meter);
    require(before.strategy == "light_policy" && before.reason == RouteReason::RuleMatched,
            "before the time limit the matching rule must be used");

    *clock.now_ms = 1050;
    const RouteDecision after = router.route(context, meter);
    require(after.strategy == "fixed_fallback" && after.reason == RouteReason::TimeExhausted,
            "reaching the time limit must fall back");
    require(meter.status() == BudgetStatus::TimeExhausted, "status must report time_exhausted");

    /* 時計が戻っても経過は0とみなされ、予算切れにならない */
    *clock.now_ms = 500;
    require(meter.status() == BudgetStatus::Available, "a clock moving back must not exhaust the budget");
}

/*
{
  "責務": {
    "test_units_exhausted_falls_back": "計算量の上限に達すると代わりへ回り、飽和加算で桁あふれしないことを確かめる"
  },
  "処理": [
    "1: 上限の手前では一致したルールを選ぶ",
    "2: 上限に達したら代わりを選ぶ",
    "3: 非常に大きい値を足しても桁あふれせず、切れの状態になる"
  ],
  "エラー": {
    "std::runtime_error": "期待と違う選択、または桁あふれ"
  }
}
*/
void test_units_exhausted_falls_back() {
    const StrategyRouter router = make_router();
    FakeClock clock;
    BudgetContract contract;
    contract.unit_limit = 3;
    BudgetMeter meter(contract, clock.clock());
    const DecisionContext context = make_context("chess", "middlegame", 30, 0.9);

    meter.charge(2);
    require(router.route(context, meter).strategy == "light_policy", "under the unit limit the rule must be used");
    meter.charge(1);
    const RouteDecision after = router.route(context, meter);
    require(after.strategy == "fixed_fallback" && after.reason == RouteReason::UnitsExhausted,
            "reaching the unit limit must fall back");

    BudgetMeter saturating(contract, clock.clock());
    saturating.charge(std::numeric_limits<std::uint64_t>::max());
    saturating.charge(std::numeric_limits<std::uint64_t>::max());
    require(saturating.used_units() == std::numeric_limits<std::uint64_t>::max(),
            "charge must saturate instead of wrapping");
    require(saturating.status() == BudgetStatus::UnitsExhausted, "saturated usage must stay exhausted");
}

/*
{
  "責務": {
    "test_cancel_falls_back_and_wins_over_time": "取消しの合図で代わりへ回り、時間切れより取消しが優先されることを確かめる"
  },
  "処理": [
    "1: 合図が立つと取消しとして代わりを選ぶ",
    "2: 時間切れと取消しが同時でも、取消しを報告する"
  ],
  "エラー": {
    "std::runtime_error": "期待と違う選択"
  }
}
*/
void test_cancel_falls_back_and_wins_over_time() {
    const StrategyRouter router = make_router();
    FakeClock clock;
    auto flag = std::make_shared<std::atomic<bool>>(false);
    BudgetContract contract;
    contract.cancel = flag;
    contract.time_limit = std::chrono::milliseconds(10);
    const BudgetMeter meter(contract, clock.clock());
    const DecisionContext context = make_context("mahjong", "decision", 14, 0.9);

    require(router.route(context, meter).strategy == "light_policy",
            "before the cancel flag is set the matching rule must be used");

    flag->store(true);
    const RouteDecision cancelled = router.route(context, meter);
    require(cancelled.strategy == "fixed_fallback" && cancelled.reason == RouteReason::Cancelled,
            "cancel flag must fall back");

    *clock.now_ms = 100;
    require(meter.status() == BudgetStatus::Cancelled, "cancel must win over time exhaustion");
}

/*
{
  "責務": {
    "test_invalid_inputs_rejected": "不正な文脈・予算・ルールが例外で拒否されることを確かめる"
  },
  "処理": [
    "1: 空のゲーム名、NaN・範囲外の確信度を拒否する",
    "2: 負の時間上限、0の計算量上限、空の時計を拒否する",
    "3: 空の代わり名、空のStrategy名、範囲外の確信度、下限が上限を超えるルールを拒否する"
  ],
  "エラー": {
    "std::runtime_error": "不正な入力が受け入れられた"
  }
}
*/
void test_invalid_inputs_rejected() {
    const auto rejects_context = [](const DecisionContext& context) {
        try {
            kadoka::meta_selector::validate_decision_context(context);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    require(rejects_context(make_context("", "", 0, std::nullopt)), "empty game must be rejected");
    require(rejects_context(make_context("shogi", "", 0, std::nan(""))), "NaN confidence must be rejected");
    require(rejects_context(make_context("shogi", "", 0, 1.5)), "confidence above 1 must be rejected");
    require(rejects_context(make_context("shogi", "", 0, -0.1)), "negative confidence must be rejected");

    const auto rejects_budget = [](const BudgetContract& contract) {
        try {
            kadoka::meta_selector::validate_budget_contract(contract);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    BudgetContract negative_time;
    negative_time.time_limit = std::chrono::milliseconds(-1);
    require(rejects_budget(negative_time), "negative time limit must be rejected");
    BudgetContract zero_units;
    zero_units.unit_limit = 0;
    require(rejects_budget(zero_units), "zero unit limit must be rejected");

    require(
        []() {
            try {
                static_cast<void>(BudgetMeter(BudgetContract{}, MillisecondClock{}));
                return false;
            } catch (const std::invalid_argument&) {
                return true;
            }
        }(),
        "empty clock must be rejected");

    const auto rejects_router = [](std::vector<RouteRule> rules, const std::string& fallback) {
        try {
            StrategyRouter router(std::move(rules), fallback);
            return false;
        } catch (const std::invalid_argument&) {
            return true;
        }
    };
    RouteRule valid;
    valid.strategy = "a";
    require(rejects_router({valid}, ""), "empty fallback must be rejected");

    RouteRule unnamed;
    require(rejects_router({unnamed}, "fb"), "empty strategy name must be rejected");

    RouteRule bad_confidence = valid;
    bad_confidence.min_confidence = 2.0;
    require(rejects_router({bad_confidence}, "fb"), "confidence out of range must be rejected");

    RouteRule inverted = valid;
    inverted.min_confidence = 0.7;
    inverted.max_confidence = 0.3;
    require(rejects_router({inverted}, "fb"), "lower bound above upper bound must be rejected");

    RouteRule inverted_moves = valid;
    inverted_moves.min_legal_move_count = 10;
    inverted_moves.max_legal_move_count = 5;
    require(rejects_router({inverted_moves}, "fb"), "legal move bounds inverted must be rejected");
}

} /* namespace */

int main() {
    try {
        test_same_input_same_strategy();
        test_rule_order_and_matching();
        test_time_exhausted_falls_back();
        test_units_exhausted_falls_back();
        test_cancel_falls_back_and_wins_over_time();
        test_invalid_inputs_rejected();
    } catch (const std::exception& error) {
        std::cerr << "meta_selector_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
