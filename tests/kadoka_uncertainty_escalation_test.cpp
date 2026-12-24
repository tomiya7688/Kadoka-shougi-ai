#include "kadoka/uncertainty/escalation.hpp"

#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

/* {
  "責務": "check: 条件がfalseならテストを失敗させる",
  "処理": "条件を満たさない場合に runtime_error を送出する",
  "引数": [
    "condition: 検証条件",
    "message: 失敗理由"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件がfalseなら std::runtime_error",
  "補足": "なし"
} */
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "make_policy: 検証に使う閾値の組を作る",
  "処理": "棄権閾値0.3・上位閾値0.6・候補差の下限0.1・不一致の上限0.5の方針を返す",
  "引数": "なし",
  "戻り値": "EscalationPolicy",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "試験用の値。本番の値は Issue #300 の実測後に決める。"
} */
kadoka::uncertainty::EscalationPolicy make_policy() {
    return kadoka::uncertainty::EscalationPolicy(kadoka::uncertainty::AbstentionThresholds(0.3, 0.6), 0.1, 0.5);
}

/* {
  "責務": "confident_signal: 不確かさが小さく、迷いも矛盾も無い信号を作る",
  "処理": "全ての数値を0、フラグを false にした信号を返す",
  "引数": "なし",
  "戻り値": "UncertaintySignal",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "なし"
} */
kadoka::uncertainty::UncertaintySignal confident_signal() {
    return kadoka::uncertainty::UncertaintySignal{0.0, 1.0, 0.0, false, false, false};
}

/* {
  "責務": "expect_invalid_signal: 無効な信号が拒否されることを検証する",
  "処理": "decide_escalation を呼び、std::invalid_argument が出ることを確認する",
  "引数": [
    "signal: 検証する信号",
    "policy: 検証に使う閾値の組"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されない場合は std::runtime_error",
  "補足": "なし"
} */
void expect_invalid_signal(const kadoka::uncertainty::UncertaintySignal& signal,
                           const kadoka::uncertainty::EscalationPolicy& policy) {
    try {
        (void)kadoka::uncertainty::decide_escalation(signal, policy, kadoka::uncertainty::EscalationLevel::L2);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid signal should be rejected");
}

/* {
  "責務": "expect_invalid_candidates: 無効な候補列が拒否されることを検証する",
  "処理": "choose_fallback を呼び、std::invalid_argument が出ることを確認する",
  "引数": [
    "candidates: 検証する候補列"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されない場合は std::runtime_error",
  "補足": "なし"
} */
void expect_invalid_candidates(const std::vector<kadoka::uncertainty::CandidateJudgement>& candidates) {
    try {
        (void)kadoka::uncertainty::choose_fallback(candidates);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid candidates should be rejected");
}

/* {
  "責務": "test_levels: 信号ごとの段階（L0〜L2）と行き先を検証する",
  "処理": [
    "1: 迷いも矛盾も無ければ L0 で Act になることを確認する",
    "2: 候補差が小さければ L1 で Act のままになることを確認する",
    "3: 棄権の帯は L1 で Abstain になることを確認する",
    "4: 上位の帯・矛盾・危険局面・全候補 unsafe は L2 になることを確認する"
  ],
  "引数": [
    "policy: 検証に使う閾値の組"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "検証に失敗すると std::runtime_error",
  "補足": "なし"
} */
void test_levels(const kadoka::uncertainty::EscalationPolicy& policy) {
    using kadoka::uncertainty::decide_escalation;
    using kadoka::uncertainty::EscalationLevel;
    using kadoka::uncertainty::Route;
    using kadoka::uncertainty::UncertaintySignal;
    const EscalationLevel max = EscalationLevel::L2;

    const auto confident = decide_escalation(confident_signal(), policy, max);
    check(confident.level == EscalationLevel::L0, "confident signal should use L0");
    check(confident.route == Route::Act, "confident signal should act");
    check(!confident.needs_deeper_search && !confident.capped_by_budget, "confident signal needs no deeper search");

    // 候補差が下限未満なら、不確かさが小さくても L1。
    const auto close = decide_escalation(UncertaintySignal{0.0, 0.05, 0.0, false, false, false}, policy, max);
    check(close.level == EscalationLevel::L1 && close.route == Route::Act && close.by_gap, "small gap should use L1");

    // 棄権の帯は L1 で Abstain になる。
    const auto abstain = decide_escalation(UncertaintySignal{0.45, 1.0, 0.0, false, false, false}, policy, max);
    check(abstain.level == EscalationLevel::L1 && abstain.route == Route::Abstain, "abstain band should use L1");

    // 上位の帯は L2 で Escalate になる。
    const auto escalate = decide_escalation(UncertaintySignal{0.7, 1.0, 0.0, false, false, false}, policy, max);
    check(escalate.level == EscalationLevel::L2 && escalate.route == Route::Escalate, "escalate band should use L2");

    // 評価器の不一致が上限を超えれば L1 以上。
    const auto disagree = decide_escalation(UncertaintySignal{0.0, 1.0, 0.6, false, false, false}, policy, max);
    check(disagree.level == EscalationLevel::L1 && disagree.by_disagreement, "disagreement should use L1");

    // 矛盾・危険局面・全候補 unsafe は、不確かさが小さくても L2。
    const auto conflict = decide_escalation(UncertaintySignal{0.0, 1.0, 0.0, true, false, false}, policy, max);
    check(conflict.level == EscalationLevel::L2 && conflict.by_conflict, "conflict should use L2");
    const auto critical = decide_escalation(UncertaintySignal{0.0, 1.0, 0.0, false, true, false}, policy, max);
    check(critical.level == EscalationLevel::L2 && critical.by_critical, "critical state should use L2");
    const auto all_unsafe = decide_escalation(UncertaintySignal{0.0, 1.0, 0.0, false, false, true}, policy, max);
    check(all_unsafe.level == EscalationLevel::L2 && all_unsafe.by_all_unsafe, "all unsafe should use L2");
}

/* {
  "責務": "test_budget_cap: 予算の上限で段階が下がっても、行き先が Act にならないことを検証する",
  "処理": [
    "1: L2 が必要な信号を上限 L1 で評価し、段階が L1 に下がり capped_by_budget が true になることを確認する",
    "2: 上限 L0 では棄権の帯の行き先が Abstain のまま残ることを確認する",
    "3: 上限が必要な段階以上なら下がらないことを確認する"
  ],
  "引数": [
    "policy: 検証に使う閾値の組"
  ],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "検証に失敗すると std::runtime_error",
  "補足": "なし"
} */
void test_budget_cap(const kadoka::uncertainty::EscalationPolicy& policy) {
    using kadoka::uncertainty::decide_escalation;
    using kadoka::uncertainty::EscalationLevel;
    using kadoka::uncertainty::Route;
    using kadoka::uncertainty::UncertaintySignal;

    const UncertaintySignal escalate_band{0.7, 1.0, 0.0, false, false, false};
    const auto capped = decide_escalation(escalate_band, policy, EscalationLevel::L1);
    check(capped.wanted_level == EscalationLevel::L2, "wanted level should stay L2");
    check(capped.level == EscalationLevel::L1 && capped.capped_by_budget, "budget should cap the level to L1");
    check(capped.route == Route::Escalate, "capping must not change the route");

    const UncertaintySignal abstain_band{0.45, 1.0, 0.0, false, false, false};
    const auto zero = decide_escalation(abstain_band, policy, EscalationLevel::L0);
    check(zero.level == EscalationLevel::L0 && zero.capped_by_budget, "L0 budget should cap to L0");
    check(zero.route == Route::Abstain, "budget exhaustion must keep abstain, not act");

    const auto enough = decide_escalation(escalate_band, policy, EscalationLevel::L2);
    check(enough.level == EscalationLevel::L2 && !enough.capped_by_budget, "enough budget should not cap");
}

/* {
  "責務": "test_fallback: 全候補 unsafe の least-bad と、Unknown を安全扱いしないことを検証する",
  "処理": [
    "1: Safe がある場合、Safe の中で危険度が最小の候補を選ぶことを確認する",
    "2: Safe が無い場合、危険度が最小の候補を選び all_unsafe が true になることを確認する",
    "3: Unknown が危険度最小でも Safe とは扱わず、Safe の候補を優先することを確認する",
    "4: 危険度が同じなら添字が小さい方を選ぶことを確認する",
    "5: 空の候補列と無効な危険度が拒否されることを確認する"
  ],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "検証に失敗すると std::runtime_error",
  "補足": "なし"
} */
void test_fallback() {
    using kadoka::uncertainty::CandidateJudgement;
    using kadoka::uncertainty::choose_fallback;
    using kadoka::uncertainty::Verdict;

    const auto with_safe = choose_fallback({
        CandidateJudgement{Verdict::Unsafe, 0.1},
        CandidateJudgement{Verdict::Safe, 0.4},
        CandidateJudgement{Verdict::Safe, 0.2},
    });
    check(with_safe.index == 2 && !with_safe.all_unsafe, "safe candidate with least risk should be chosen");

    const auto all_unsafe = choose_fallback({
        CandidateJudgement{Verdict::Unsafe, 0.8},
        CandidateJudgement{Verdict::Unsafe, 0.6},
        CandidateJudgement{Verdict::Unsafe, 0.9},
    });
    check(all_unsafe.index == 1 && all_unsafe.all_unsafe, "all unsafe should choose least-bad");

    // Unknown は危険度が最小でも Safe の候補より優先されない。
    const auto unknown = choose_fallback({
        CandidateJudgement{Verdict::Unknown, 0.0},
        CandidateJudgement{Verdict::Safe, 0.5},
    });
    check(unknown.index == 1 && !unknown.all_unsafe, "unknown must not be chosen over safe");

    // Unknown だけの場合は全候補 unsafe と同じ扱い（安全扱いしない）。
    const auto only_unknown = choose_fallback({
        CandidateJudgement{Verdict::Unknown, 0.7},
        CandidateJudgement{Verdict::Unknown, 0.3},
    });
    check(only_unknown.index == 1 && only_unknown.all_unsafe, "only unknown must be treated as not safe");

    const auto tie = choose_fallback({
        CandidateJudgement{Verdict::Safe, 0.2},
        CandidateJudgement{Verdict::Safe, 0.2},
    });
    check(tie.index == 0, "tie should keep the smaller index");

    expect_invalid_candidates({});
    expect_invalid_candidates({CandidateJudgement{Verdict::Safe, std::numeric_limits<double>::quiet_NaN()}});
    expect_invalid_candidates({CandidateJudgement{Verdict::Unsafe, 1.5}});
}

/* {
  "責務": "main: 段階・予算・全候補 unsafe・無効入力・決定性を検証する",
  "処理": [
    "1: 信号ごとの段階と行き先を検証する",
    "2: 予算の上限による段階の低下を検証する",
    "3: 全候補 unsafe の fallback と Unknown の扱いを検証する",
    "4: 無効な信号と無効な方針が拒否されることを検証する",
    "5: 同じ入力から同じ結果が返ることを検証する"
  ],
  "引数": "なし",
  "戻り値": "成功時は0",
  "副作用": "失敗時に標準エラーへ例外内容を出す",
  "エラー": "検証に失敗すると終了コード1",
  "補足": "なし"
} */
int main() {
    try {
        const auto policy = make_policy();
        test_levels(policy);
        test_budget_cap(policy);
        test_fallback();

        // 無効な信号を拒否する。
        const double nan = std::numeric_limits<double>::quiet_NaN();
        const double inf = std::numeric_limits<double>::infinity();
        expect_invalid_signal({nan, 1.0, 0.0, false, false, false}, policy);
        expect_invalid_signal({0.0, 1.5, 0.0, false, false, false}, policy);
        expect_invalid_signal({0.0, 1.0, -inf, false, false, false}, policy);

        // 無効な方針（閾値の範囲外・非有限）を拒否する。
        bool rejected = false;
        try {
            (void)kadoka::uncertainty::EscalationPolicy(kadoka::uncertainty::AbstentionThresholds(0.3, 0.6), nan, 0.5);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "non-finite min_top_gap should be rejected");

        // 同じ入力には同じ結果を返す（決定性）。
        const kadoka::uncertainty::UncertaintySignal signal{0.45, 0.05, 0.6, true, false, false};
        const auto first =
            kadoka::uncertainty::decide_escalation(signal, policy, kadoka::uncertainty::EscalationLevel::L2);
        for (int i = 0; i < 3; ++i) {
            const auto again =
                kadoka::uncertainty::decide_escalation(signal, policy, kadoka::uncertainty::EscalationLevel::L2);
            check(again.level == first.level && again.route == first.route && again.wanted_level == first.wanted_level,
                  "decision should be deterministic");
        }

        // 時間管理の入力は有効な値を保持し、無効な値を拒否する。
        const kadoka::uncertainty::TimeBudgetContext budget(1500.0, 0.0, 30, 0.4, true);
        check(budget.remaining_ms() == 1500.0 && budget.byoyomi_ms() == 0.0, "time values should be kept");
        check(budget.candidate_count() == 30 && budget.uncertainty() == 0.4 && budget.critical_state(),
              "budget fields should be kept");
        const auto rejects_budget = [](double remaining, double byoyomi, std::size_t count, double uncertainty) {
            try {
                (void)kadoka::uncertainty::TimeBudgetContext(remaining, byoyomi, count, uncertainty, false);
            } catch (const std::invalid_argument&) {
                return true;
            }
            return false;
        };
        check(rejects_budget(nan, 0.0, 1, 0.0), "NaN remaining_ms should be rejected");
        check(rejects_budget(-1.0, 0.0, 1, 0.0), "negative remaining_ms should be rejected");
        check(rejects_budget(1.0, inf, 1, 0.0), "infinite byoyomi_ms should be rejected");
        check(rejects_budget(1.0, 0.0, 0, 0.0), "zero candidates should be rejected");
        check(rejects_budget(1.0, 0.0, 1, 1.5), "uncertainty above 1 should be rejected");
        check(rejects_budget(1.0, 0.0, 1, nan), "NaN uncertainty should be rejected");

        // 時間管理の接続点: 1候補あたりの時間で予算の上限を決める（閾値は仮の値、#300）。
        // 1候補あたり 100ms 未満は L0、100ms 以上 500ms 未満は L1、500ms 以上は L2。
        using kadoka::uncertainty::EscalationLevel;
        using kadoka::uncertainty::Route;
        using kadoka::uncertainty::TimeBudgetContext;
        using kadoka::uncertainty::UncertaintySignal;
        check(kadoka::uncertainty::budget_max_level(TimeBudgetContext(1000.0, 0.0, 30, 0.0, false)) ==
                  EscalationLevel::L0,
              "33ms per candidate should allow only L0");
        check(kadoka::uncertainty::budget_max_level(TimeBudgetContext(3000.0, 0.0, 10, 0.0, false)) ==
                  EscalationLevel::L1,
              "300ms per candidate should allow L1");
        // 秒読みも時間に含める。持ち時間が無くても秒読みだけで L2 まで許す。
        check(kadoka::uncertainty::budget_max_level(TimeBudgetContext(0.0, 5000.0, 10, 0.0, false)) ==
                  EscalationLevel::L2,
              "byoyomi should count toward the budget");
        // 境界値: 1候補あたり丁度 100ms は L1、丁度 500ms は L2。
        check(kadoka::uncertainty::budget_max_level(TimeBudgetContext(1000.0, 0.0, 10, 0.0, false)) ==
                  EscalationLevel::L1,
              "exactly 100ms per candidate should allow L1");
        check(kadoka::uncertainty::budget_max_level(TimeBudgetContext(5000.0, 0.0, 10, 0.0, false)) ==
                  EscalationLevel::L2,
              "exactly 500ms per candidate should allow L2");
        // 危険な局面でも時間を超えて深く探さない。
        check(kadoka::uncertainty::budget_max_level(TimeBudgetContext(0.0, 0.0, 1, 0.0, true)) == EscalationLevel::L0,
              "critical state must not bypass the time budget");
        // 予算の上限で段階が下がっても、行き先は Escalate のまま（Act にならない）。
        const auto capped = kadoka::uncertainty::decide_escalation(
            kadoka::uncertainty::UncertaintySignal{0.7, 0.0, 0.0, false, false, true}, policy, EscalationLevel::L0);
        check(capped.route == Route::Escalate && capped.capped_by_budget && capped.level == EscalationLevel::L0,
              "budget cap should keep the escalate route");
        // 同じ入力には同じ上限を返す（決定性）。
        const TimeBudgetContext same(2000.0, 0.0, 10, 0.2, false);
        const auto level_first = kadoka::uncertainty::budget_max_level(same);
        for (int i = 0; i < 3; ++i)
            check(kadoka::uncertainty::budget_max_level(same) == level_first, "budget level should be deterministic");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
