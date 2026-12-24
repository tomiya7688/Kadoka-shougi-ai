#include "kadoka/anytime_policy/anytime_policy.hpp"

#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::anytime_policy::AnytimeOptions;
using kadoka::anytime_policy::AnytimeOrchestrator;
using kadoka::anytime_policy::AnytimeStage;
using kadoka::anytime_policy::BestSource;
using kadoka::anytime_policy::CandidateScore;
using kadoka::anytime_policy::follows_reference_order;
using kadoka::anytime_policy::StageKind;
using kadoka::anytime_policy::StageOutput;
using kadoka::anytime_policy::StageStatus;
using kadoka::anytime_policy::to_string;

using Micros = std::chrono::microseconds;

/* {
  "責務": {
    "require": "Releaseでも回帰条件を評価し、失敗理由を報告する"
  },
  "処理": [
    "条件が偽なら例外を送出する"
  ],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": [],
  "エラー": [
    "期待条件が偽ならruntime_error"
  ]
} */
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": {
    "FakeClock": "テスト用の時計。段階の実行が進めた分だけ時刻が進む"
  },
  "フィールド": {
    "current": "基準時刻からの経過時間"
  }
} */
struct FakeClock {
    std::chrono::steady_clock::time_point base{};
    Micros current{0};

    /* {
      "責務": "この時計を AnytimeOptions へ渡す関数を作る",
      "戻り値": "現在時刻を返す関数",
      "副作用": "返した関数は this を参照する"
    } */
    kadoka::anytime_policy::ClockFn clock() {
        return [this] { return base + current; };
    }

    /* {
      "責務": "時刻を進める",
      "引数": {"amount": "進める時間"},
      "副作用": "current を増やす"
    } */
    void advance(Micros amount) {
        current += amount;
    }
};

/* {
  "責務": {
    "make_stage": "一定時間かかり、決まった結果を返す段階を作る"
  },
  "引数": {
    "name": "段階名",
    "clock": "進める時計",
    "cost": "段階の所要時間",
    "completed": "完了として返すか",
    "scores": "返す評価値"
  },
  "戻り値": "段階",
  "副作用": "実行時に時計を cost だけ進める"
} */
AnytimeStage make_stage(const std::string& name, FakeClock& clock, Micros cost, bool completed,
                        std::vector<CandidateScore> scores) {
    return AnytimeStage{name, [&clock, cost, completed, scores](const kadoka::anytime_policy::StageContext&) {
                            clock.advance(cost);
                            return StageOutput{completed, scores};
                        }};
}

/* {
  "責務": {
    "check_completed_best_is_latest": "完了した段階のうち最後の最良が返り、順位反転が数えられることを検査する"
  },
  "処理": [
    "fast が 1 を、deep が 2 を最良として完了させる",
    "最後の完了段階の最良 2 が返り、反転が1回数えられる"
  ],
  "副作用": "なし",
  "エラー": ["期待と違えば runtime_error"]
} */
void check_completed_best_is_latest() {
    FakeClock clock;
    AnytimeOrchestrator orchestrator;
    const std::vector<AnytimeStage> stages{
        make_stage("fast", clock, Micros{10}, true, {{0, 0.1}, {1, 0.5}}),
        make_stage("deep", clock, Micros{20}, true, {{2, 0.9}}),
    };
    const auto result = orchestrator.run(stages, AnytimeOptions{Micros{100}, clock.clock()}, 0);
    require(result.move == std::optional<std::size_t>(2), "latest completed best must be returned");
    require(result.source == BestSource::Completed, "source must be completed");
    require(result.reversals == 1, "changed best must count one reversal");
    require(result.stages.size() == 2 && result.stages[1].changed_best, "deep stage must record the change");
    require(result.elapsed == Micros{30}, "elapsed must be the sum of stage costs");
    require(!result.overran, "run within budget must not overrun");
}

/* {
  "責務": {
    "check_interruption_keeps_completed_best": "期限で中断された段階の途中結果より、完了済みの最良が優先されることを検査する"
  },
  "処理": [
    "fast が完了し、deep は期限まで繰り返して中断する",
    "中断された deep の途中結果は使わず、fast の最良を返す"
  ],
  "副作用": "なし",
  "エラー": ["期待と違えば runtime_error"]
} */
void check_interruption_keeps_completed_best() {
    FakeClock clock;
    AnytimeOrchestrator orchestrator;
    const std::vector<AnytimeStage> stages{
        make_stage("fast", clock, Micros{10}, true, {{1, 0.5}}),
        AnytimeStage{"deep",
                     [&clock](const kadoka::anytime_policy::StageContext& context) {
                         while (!context.expired()) {
                             clock.advance(Micros{5});
                         }
                         return StageOutput{false, {{3, 0.99}}};
                     }},
        make_stage("never", clock, Micros{1}, true, {{4, 1.0}}),
    };
    const auto result = orchestrator.run(stages, AnytimeOptions{Micros{20}, clock.clock()}, 0);
    require(result.move == std::optional<std::size_t>(1), "completed best must beat interrupted partial");
    require(result.source == BestSource::Completed, "source must be completed");
    require(result.stages.size() == 2, "stages after the interruption must not run");
    require(result.stages[1].status == StageStatus::Interrupted, "deep must be interrupted");
    require(!result.overran, "interruption at the deadline must not count as overrun");
}

/* {
  "責務": {
    "check_partial_used_without_completed": "完了した段階が無いときは、中断された段階の途中結果を返すことを検査する"
  },
  "処理": [
    "唯一の段階が途中で中断し、評価値を残す",
    "その候補を Partial として返す"
  ],
  "副作用": "なし",
  "エラー": ["期待と違えば runtime_error"]
} */
void check_partial_used_without_completed() {
    FakeClock clock;
    AnytimeOrchestrator orchestrator;
    const std::vector<AnytimeStage> stages{
        make_stage("deep", clock, Micros{10}, false, {{4, 0.2}}),
    };
    const auto result = orchestrator.run(stages, AnytimeOptions{Micros{100}, clock.clock()}, 0);
    require(result.move == std::optional<std::size_t>(4), "partial best must be returned");
    require(result.source == BestSource::Partial, "source must be partial");
}

/* {
  "責務": {
    "check_fallback_and_empty": "評価が無い場合は既定手、既定手も無い場合は nullopt を返すことを検査する"
  },
  "処理": [
    "評価の無い完了段階は既定手を返す",
    "段階も既定手も無ければ nullopt を返す"
  ],
  "副作用": "なし",
  "エラー": ["期待と違えば runtime_error"]
} */
void check_fallback_and_empty() {
    FakeClock clock;
    AnytimeOrchestrator orchestrator;
    const std::vector<AnytimeStage> empty_scores{
        make_stage("fast", clock, Micros{1}, true, {}),
    };
    const auto fallback = orchestrator.run(empty_scores, AnytimeOptions{Micros{10}, clock.clock()}, 7);
    require(fallback.move == std::optional<std::size_t>(7), "fallback must be returned");
    require(fallback.source == BestSource::Fallback, "source must be fallback");

    const auto none = orchestrator.run({}, AnytimeOptions{Micros{10}, clock.clock()}, std::nullopt);
    require(!none.move.has_value(), "no candidate and no fallback must give nullopt");
}

/* {
  "責務": {
    "check_expired_budget": "予算が0なら、どの段階も実行せず既定手を返すことを検査する"
  },
  "処理": [
    "開始時点で期限切れの段階は SkippedExpired として記録し、実行しない"
  ],
  "副作用": "なし",
  "エラー": ["期待と違えば runtime_error"]
} */
void check_expired_budget() {
    FakeClock clock;
    AnytimeOrchestrator orchestrator;
    bool ran = false;
    const std::vector<AnytimeStage> stages{
        AnytimeStage{"fast",
                     [&ran](const kadoka::anytime_policy::StageContext&) {
                         ran = true;
                         return StageOutput{true, {{9, 1.0}}};
                     }},
    };
    const auto result = orchestrator.run(stages, AnytimeOptions{Micros{0}, clock.clock()}, 0);
    require(!ran, "stage must not run after the deadline");
    require(result.stages[0].status == StageStatus::SkippedExpired, "stage must be skipped as expired");
    require(result.move == std::optional<std::size_t>(0), "fallback must be returned");
}

/* {
  "責務": {
    "check_tie_keeps_first": "同点の候補は列の先頭が選ばれることを検査する"
  },
  "処理": [
    "5 と 6 が同じ評価値の段階を完了させる",
    "先頭の 5 を返す"
  ],
  "副作用": "なし",
  "エラー": ["期待と違えば runtime_error"]
} */
void check_tie_keeps_first() {
    FakeClock clock;
    AnytimeOrchestrator orchestrator;
    const std::vector<AnytimeStage> stages{
        make_stage("fast", clock, Micros{1}, true, {{5, 0.7}, {6, 0.7}}),
    };
    const auto result = orchestrator.run(stages, AnytimeOptions{Micros{10}, clock.clock()}, 0);
    require(result.move == std::optional<std::size_t>(5), "tie must keep the first candidate");
}

/* {
  "責務": {
    "check_same_best_is_not_reversal": "完了段階の最良が同じなら順位反転として数えないことを検査する"
  },
  "処理": [
    "二つの完了段階が同じ候補 1 を最良とする",
    "反転は 0 回"
  ],
  "副作用": "なし",
  "エラー": ["期待と違えば runtime_error"]
} */
void check_same_best_is_not_reversal() {
    FakeClock clock;
    AnytimeOrchestrator orchestrator;
    const std::vector<AnytimeStage> stages{
        make_stage("fast", clock, Micros{1}, true, {{1, 0.4}, {2, 0.1}}),
        make_stage("deep", clock, Micros{1}, true, {{1, 0.8}, {2, 0.3}}),
    };
    const auto result = orchestrator.run(stages, AnytimeOptions{Micros{10}, clock.clock()}, 0);
    require(result.reversals == 0, "same best must not count as reversal");
    require(result.move == std::optional<std::size_t>(1), "same best must be kept");
}

/* {
  "責務": {
    "check_prediction_skips_slow_stage": "履歴の平均時間が残り時間を超える段階を省略し、後続の軽い段階は実行することを検査する"
  },
  "処理": [
    "1回目で deep が 50us かかることを記録する",
    "2回目は予算 30us なので deep を省略し、fast は実行する"
  ],
  "副作用": "なし",
  "エラー": ["期待と違えば runtime_error"]
} */
void check_prediction_skips_slow_stage() {
    FakeClock clock;
    AnytimeOrchestrator orchestrator;
    const std::vector<AnytimeStage> first{
        make_stage("deep", clock, Micros{50}, true, {{2, 0.9}}),
    };
    orchestrator.run(first, AnytimeOptions{Micros{100}, clock.clock()}, 0);
    const auto history = orchestrator.history("deep");
    require(history.has_value() && history->runs == 1, "history must record one run");
    require(history.has_value() && std::fabs(history->ema_micros - 50.0) < 1e-9,
            "first ema must equal the measured time");

    const std::vector<AnytimeStage> second{
        make_stage("deep", clock, Micros{50}, true, {{2, 0.9}}),
        make_stage("fast", clock, Micros{5}, true, {{8, 0.1}}),
    };
    const auto result = orchestrator.run(second, AnytimeOptions{Micros{30}, clock.clock()}, 0);
    require(result.stages[0].status == StageStatus::SkippedPredicted, "deep must be skipped by prediction");
    require(result.stages[1].status == StageStatus::Completed, "fast must still run");
    require(result.move == std::optional<std::size_t>(8), "fast best must be returned");
}

/* {
  "責務": {
    "check_ema_and_overrun_rate": "指数移動平均の更新と期限超過率を検査する"
  },
  "処理": [
    "平滑化係数 0.5 で 10us の後に 30us を記録し、平均は 20us になる",
    "期限を超えて戻る実行を1回含めると期限超過率は 0.5 になる"
  ],
  "副作用": "なし",
  "エラー": ["期待と違えば runtime_error"]
} */
void check_ema_and_overrun_rate() {
    FakeClock clock;
    AnytimeOrchestrator orchestrator{0.5};
    orchestrator.run({make_stage("fast", clock, Micros{10}, true, {{0, 0.1}})},
                     AnytimeOptions{Micros{100}, clock.clock()}, 0);
    orchestrator.run({make_stage("fast", clock, Micros{30}, true, {{0, 0.1}})},
                     AnytimeOptions{Micros{100}, clock.clock()}, 0);
    const auto history = orchestrator.history("fast");
    require(history.has_value() && std::fabs(history->ema_micros - 20.0) < 1e-9, "ema must be 20us");

    /* 協調しない段階は期限を超えて戻るため、期限超過として数える。 */
    orchestrator.run({make_stage("slow", clock, Micros{50}, true, {{0, 0.1}})},
                     AnytimeOptions{Micros{20}, clock.clock()}, 0);
    require(orchestrator.calls() == 3, "three calls must be counted");
    require(std::fabs(orchestrator.overrun_rate() - 1.0 / 3.0) < 1e-9, "overrun rate must be one third");
    require(!orchestrator.history("never_run").has_value(), "unknown stage must have no history");
}

/* {
  "責務": {
    "check_invalid_inputs_are_rejected": "不正な入力を invalid_argument で拒否することを検査する"
  },
  "処理": [
    "平滑化係数の範囲外、負の予算、非有限な評価値、空の段階を拒否する"
  ],
  "副作用": "なし",
  "エラー": ["拒否されなければ runtime_error"]
} */
void check_invalid_inputs_are_rejected() {
    const auto expect_invalid = [](auto&& action, const std::string& message) {
        try {
            action();
        } catch (const std::invalid_argument&) {
            return;
        }
        throw std::runtime_error(message);
    };

    expect_invalid([] { AnytimeOrchestrator{0.0}; }, "zero smoothing must be rejected");
    expect_invalid([] { AnytimeOrchestrator{std::numeric_limits<double>::quiet_NaN()}; },
                   "NaN smoothing must be rejected");

    FakeClock clock;
    AnytimeOrchestrator orchestrator;
    expect_invalid([&] { orchestrator.run({}, AnytimeOptions{Micros{-1}, clock.clock()}, 0); },
                   "negative budget must be rejected");
    expect_invalid(
        [&] {
            orchestrator.run(
                {make_stage("bad", clock, Micros{1}, true, {{0, std::numeric_limits<double>::infinity()}})},
                AnytimeOptions{Micros{10}, clock.clock()}, 0);
        },
        "infinite score must be rejected");
    expect_invalid(
        [&] { orchestrator.run({AnytimeStage{"empty", nullptr}}, AnytimeOptions{Micros{10}, clock.clock()}, 0); },
        "empty stage must be rejected");
}

/* {
  "責務": {
    "check_to_string_is_stable": "状態と由来の英字名が安定していることを検査する"
  },
  "処理": [
    "代表的な値の文字列を比べる"
  ],
  "副作用": "なし",
  "エラー": ["期待と違えば runtime_error"]
} */
void check_to_string_is_stable() {
    require(to_string(StageStatus::SkippedPredicted) == "skipped_predicted", "status name must be stable");
    require(to_string(BestSource::Partial) == "partial", "source name must be stable");
}

/* {
  "責務": {
    "check_stage_kind_order": "段階の種類の名前と、構成例の順序の判定を検査する"
  },
  "処理": [
    "各種類の名前が安定していることを確認する",
    "構成例の順・空・部分集合は true、逆順・重複・未知の値は false になることを確認する"
  ],
  "引数": [],
  "戻り値": [],
  "エラー": [
    "期待と異なる場合は runtime_error"
  ]
} */
void check_stage_kind_order() {
    require(to_string(StageKind::CandidateExpansion) == "candidate_expansion", "stage kind name must be stable");
    require(to_string(StageKind::ReEvaluation) == "re_evaluation", "stage kind name must be stable");
    require(to_string(static_cast<StageKind>(200)) == "unknown", "unknown stage kind must map to unknown");

    const std::vector<StageKind> reference = {
        StageKind::FastPolicy,   StageKind::CheapValueVerification, StageKind::CandidateExpansion,
        StageKind::DeeperSearch, StageKind::ReEvaluation,
    };
    require(follows_reference_order(reference), "reference order must be accepted");
    require(follows_reference_order({}), "empty stage list must be accepted");
    require(follows_reference_order({StageKind::FastPolicy, StageKind::DeeperSearch}),
            "subsequence in reference order must be accepted");
    require(!follows_reference_order({StageKind::DeeperSearch, StageKind::FastPolicy}),
            "reversed order must be rejected");
    require(!follows_reference_order({StageKind::FastPolicy, StageKind::FastPolicy}),
            "duplicate kind must be rejected");
    require(!follows_reference_order({StageKind::FastPolicy, static_cast<StageKind>(200)}),
            "unknown kind must be rejected");
}

/* {
  "責務": {
    "make_result": "集計テスト用に AnytimeResult を作る"
  },
  "引数": {
    "source": "best-known の由来",
    "overran": "期限超過の有無",
    "reversals": "順位反転の回数"
  },
  "戻り値": {
    "result": "テスト用の実行結果"
  }
} */
kadoka::anytime_policy::AnytimeResult make_result(BestSource source, bool overran, std::size_t reversals) {
    return kadoka::anytime_policy::AnytimeResult{
        std::optional<std::size_t>{1}, source, {}, reversals, Micros{0}, overran,
    };
}

/* {
  "責務": {
    "check_band_summary": "予算帯の集計が、期限超過率・由来の内訳・順位反転を予算ごとに正しく数え、不正な予算を拒否することを検査する"
  },
  "処理": [
    "予算が一致する観測だけを集計すること",
    "観測が無い予算帯は runs が0で期限超過率が0になること",
    "既定の予算帯が 1ms、10ms、100ms、1s であること",
    "負の予算は invalid_argument で拒否されること"
  ],
  "戻り値": [],
  "エラー": ["検査に失敗したら runtime_error"]
} */
void check_band_summary() {
    using kadoka::anytime_policy::BandObservation;
    using kadoka::anytime_policy::BandSummary;
    using kadoka::anytime_policy::default_budget_bands;
    using kadoka::anytime_policy::summarize_by_band;

    const std::vector<Micros> bands = default_budget_bands();
    require(bands == std::vector<Micros>({Micros{1000}, Micros{10000}, Micros{100000}, Micros{1000000}}),
            "default budget bands must be 1ms, 10ms, 100ms and 1s");

    const std::vector<BandObservation> observations = {
        {Micros{1000}, make_result(BestSource::Completed, false, 1)},
        {Micros{1000}, make_result(BestSource::Fallback, true, 0)},
        {Micros{10000}, make_result(BestSource::Partial, false, 2)},
        {Micros{5000}, make_result(BestSource::Completed, true, 3)},
    };
    const std::vector<BandSummary> summaries =
        summarize_by_band(observations, {Micros{1000}, Micros{10000}, Micros{100000}});
    require(summaries.size() == 3, "one summary per requested budget must be returned");

    require(summaries[0].budget == Micros{1000} && summaries[0].runs == 2, "1ms band must count two runs");
    require(summaries[0].overrun_runs == 1 && std::abs(summaries[0].overrun_rate - 0.5) < 1e-12,
            "overrun rate must be 1 of 2");
    require(summaries[0].completed_runs == 1 && summaries[0].fallback_runs == 1 && summaries[0].partial_runs == 0,
            "source breakdown must match the 1ms band");
    require(summaries[0].reversals == 1, "reversals must be summed over the 1ms band");

    require(summaries[1].runs == 1 && summaries[1].partial_runs == 1 && summaries[1].reversals == 2,
            "10ms band must count the partial run and its reversals");
    require(summaries[1].overrun_runs == 0 && summaries[1].overrun_rate == 0.0, "10ms band must have no overrun");

    require(summaries[2].budget == Micros{100000} && summaries[2].runs == 0 && summaries[2].overrun_rate == 0.0,
            "band without observations must have zero runs and zero rate");

    bool rejected = false;
    try {
        static_cast<void>(summarize_by_band({}, {Micros{-1}}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "negative budget band must be rejected");
}

} /* namespace */

int main() {
    try {
        check_completed_best_is_latest();
        check_interruption_keeps_completed_best();
        check_partial_used_without_completed();
        check_fallback_and_empty();
        check_expired_budget();
        check_tie_keeps_first();
        check_same_best_is_not_reversal();
        check_prediction_skips_slow_stage();
        check_ema_and_overrun_rate();
        check_invalid_inputs_are_rejected();
        check_to_string_is_stable();
        check_stage_kind_order();
        check_band_summary();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_anytime_policy_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_anytime_policy_test passed\n";
    return 0;
}
