#include "kadoka/inaniwa/inaniwa_metrics.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::inaniwa;

/* {
  "責務": "条件が偽なら失敗理由を付けて例外を送出する。Release でも検査を有効に保つ",
  "処理": ["1: 条件が偽なら runtime_error を送出する"],
  "引数": {"condition": "期待する条件", "message": "失敗理由"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "条件が偽なら runtime_error"
} */
void require(bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "2つの実数が許容誤差内で等しいことを確かめる",
  "処理": ["1: 差の絶対値が 1e-9 以下なら等しいとみなす"],
  "引数": {"actual": "実際の値", "expected": "期待する値", "message": "失敗理由"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "差が許容誤差を超えると runtime_error"
} */
void require_near(double actual, double expected, const std::string& message) {
    require(std::fabs(actual - expected) <= 1e-9, message);
}

/* {
  "責務": "関数が std::invalid_argument を送出することを確かめる",
  "処理": ["1: 関数を実行し、invalid_argument が出なければ失敗とする"],
  "引数": {"fn": "検査する処理", "message": "失敗理由"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "送出されなければ runtime_error"
} */
template <typename Fn> void require_invalid(Fn fn, const std::string& message) {
    bool thrown = false;
    try {
        fn();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, message);
}

/* {
  "責務": "由来と時間制御の識別名が空でなく、区分ごとに異なることを確かめる",
  "処理": ["1: 識別名を集めて重複が無いことを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "重複があれば runtime_error"
} */
void test_names() {
    require(to_string(Provenance::SourceConfirmed) == "source_confirmed", "由来の識別名");
    require(to_string(Provenance::Reconstructed) != to_string(Provenance::AiGenerated), "由来の識別名が重複");
    require(to_string(TimeControl::Byoyomi) == "byoyomi", "時間制御の識別名");
    require(to_string(TimeControl::Analysis) != to_string(TimeControl::Consultation), "時間制御の識別名が重複");
}

/* {
  "責務": "待機資源の合計と、往復の禁止（上限ちょうどは許し、超えると禁止）を確かめる",
  "処理": ["1: 3区分の合計を確かめる", "2: 負の値と負の往復回数を拒否することを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void test_waiting_reserve_and_farming() {
    const WaitingCounts counts{3, 2, 1};
    require(waiting_reserve(counts) == 6, "待機資源は3区分の合計になる");
    require(waiting_reserve(WaitingCounts{}) == 0, "待機資源が無ければ0");
    require_invalid([] { (void)waiting_reserve(WaitingCounts{-1, 0, 0}); }, "負の待機手を拒否する");

    const RepetitionPolicy policy{4};
    require(!is_repetition_farming(4, policy), "上限ちょうどは許す");
    require(is_repetition_farming(5, policy), "上限を超えた往復は禁止する");
    require_invalid([&] { (void)is_repetition_farming(-1, policy); }, "負の往復回数を拒否する");
}

/* {
  "責務": "打開責任が相手側に寄ること、中立値、入力検査を確かめる",
  "処理": [
    "1: 自分が待てて相手が待てない局面では、相手に打開責任が寄る",
    "2: 相手が待てる局面と、自分の陣形が崩れる局面では、打開責任が下がる",
    "3: 資源が無い局面は中立値 0.5 を返す",
    "4: 負または非有限の入力を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void test_break_responsibility() {
    BreakResponsibilityInput only_self_waits;
    only_self_waits.self_useful_waiting = 3.0;
    require_near(break_responsibility(only_self_waits), 1.0, "自分だけが待てれば相手に打開責任が寄る");

    BreakResponsibilityInput opponent_waits;
    opponent_waits.self_useful_waiting = 2.0;
    opponent_waits.opponent_useful_waiting = 2.0;
    require_near(break_responsibility(opponent_waits), 0.5, "双方が同じだけ待てれば中立");

    BreakResponsibilityInput opponent_improves;
    opponent_improves.self_useful_waiting = 2.0;
    opponent_improves.opponent_safe_improvement = 2.0;
    require(break_responsibility(opponent_improves) < 1.0, "相手の安全な改善で打開責任が下がる");

    require_near(break_responsibility(BreakResponsibilityInput{}), 0.5, "資源が無ければ中立値");

    BreakResponsibilityInput bad;
    bad.self_useful_waiting = -1.0;
    require_invalid([&] { (void)break_responsibility(bad); }, "負の入力を拒否する");
    bad.self_useful_waiting = std::numeric_limits<double>::quiet_NaN();
    require_invalid([&] { (void)break_responsibility(bad); }, "NaN を拒否する");
}

/* {
  "責務": "強制的な手の合計・正規化・頭打ち・設定の検査を確かめる",
  "処理": ["1: 5項目の合計を full_value で割る", "2: 1 で頭打ちにする", "3: 不正な設定を拒否する"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void test_forced_commitment() {
    ForcedCommitmentInput input;
    input.irreversible_pawn_pushes = 2;
    input.sacrifices = 1;
    require_near(forced_commitment(input, ForcedCommitmentConfig{8.0}), 3.0 / 8.0, "合計を full_value で割る");

    input.overextension = 100;
    require_near(forced_commitment(input, ForcedCommitmentConfig{8.0}), 1.0, "1 で頭打ちにする");

    require_invalid([&] { (void)forced_commitment(input, ForcedCommitmentConfig{0.0}); }, "full_value が 0 を拒否する");
    ForcedCommitmentInput negative;
    negative.sacrifices = -1;
    require_invalid([&] { (void)forced_commitment(negative); }, "負の個数を拒否する");
}

/* {
  "責務": "反撃の式（伸びすぎ・露出・消耗・利得の和から代償を引く）と閾値判定を確かめる",
  "処理": ["1: 式の値を確かめる", "2: 閾値ちょうどは発動し、閾値未満は発動しないことを確かめる", "3: 範囲外を拒否する"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void test_counterattack() {
    CounterattackInput input;
    input.opponent_overextension = 0.5;
    input.exposed_king = 0.5;
    input.exhausted_attackers = 0.0;
    input.tactical_gain = 0.25;
    input.identity_exit_cost = 0.25;
    const CounterattackDecision at_threshold = counterattack_trigger(input, CounterattackConfig{1.0});
    require_near(at_threshold.value, 1.0, "式の値は 0.5 + 0.5 + 0 + 0.25 - 0.25 = 1.0");
    require(at_threshold.triggered, "閾値ちょうどは発動する");

    input.identity_exit_cost = 0.5;
    require(!counterattack_trigger(input, CounterattackConfig{1.0}).triggered, "閾値未満は発動しない");

    input.tactical_gain = 1.5;
    require_invalid([&] { (void)counterattack_trigger(input); }, "範囲外の入力を拒否する");
}

/* {
  "責務": "離脱判定で下限が価値より優先されること、同点は維持になることを確かめる",
  "処理": [
    "1: Pwin が下限未満なら価値に関係なく離脱する（HardFloor）",
    "2: 戦術的安全度が下限未満なら離脱する（HardFloor）",
    "3: 離脱の価値が上回るときだけ離脱する（ValueComparison）",
    "4: 同点は維持する（StayKept）"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void test_exit_policy() {
    const ExitConfig config{0.3, 0.5};

    ExitInput low_pwin{0.9, 0.0, 0.1, 0.9};
    ExitResult result = decide_exit(low_pwin, config);
    require(result.decision == ExitDecision::Exit && result.reason == ExitReason::HardFloor,
            "Pwin が下限未満なら価値に関係なく離脱する");

    ExitInput low_safety{0.9, 0.0, 0.8, 0.4};
    result = decide_exit(low_safety, config);
    require(result.decision == ExitDecision::Exit && result.reason == ExitReason::HardFloor,
            "戦術的安全度が下限未満なら離脱する");

    ExitInput better_exit{0.4, 0.6, 0.8, 0.9};
    result = decide_exit(better_exit, config);
    require(result.decision == ExitDecision::Exit && result.reason == ExitReason::ValueComparison,
            "離脱の価値が上回れば離脱する");

    ExitInput tie{0.5, 0.5, 0.8, 0.9};
    result = decide_exit(tie, config);
    require(result.decision == ExitDecision::Stay && result.reason == ExitReason::StayKept, "同点は維持する");

    ExitInput bad{1.5, 0.0, 0.8, 0.9};
    require_invalid([&] { (void)decide_exit(bad, config); }, "範囲外の価値を拒否する");
}

/* {
  "責務": "負けを引き分けに変えた割合を求め、負けが無い場合と不正な入力を扱うことを確かめる",
  "処理": ["1: 割合を確かめる", "2: 負けが 0 なら nullopt を返す", "3: 引き分けが負けを超える入力を拒否する"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void test_loss_to_draw() {
    const std::optional<double> rate = loss_to_draw_conversion(4, 1);
    require(rate.has_value(), "負けが 4 なら割合を返す");
    require_near(*rate, 0.25, "1 / 4 の割合");
    require(!loss_to_draw_conversion(0, 0).has_value(), "負けが 0 なら nullopt");
    require_invalid([] { (void)loss_to_draw_conversion(1, 2); }, "引き分けが負けを超えると拒否する");
}

/* {
  "責務": "稲庭形の領域の値が、稲庭寄りの特徴で高くなり、相手側の特徴で低くなることを確かめる",
  "処理": ["1: 全て稲庭寄りなら 1 を返す", "2: 全て稲庭から遠いなら 0 を返す", "3: 範囲外を拒否する"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void test_affinity() {
    TerritoryFeatures close{1.0, 1.0, 1.0, 0.0, 0.0, 0.0};
    require_near(inaniwa_affinity(close), 1.0, "稲庭寄りの全項目で 1");

    TerritoryFeatures far{0.0, 0.0, 0.0, 1.0, 1.0, 1.0};
    require_near(inaniwa_affinity(far), 0.0, "稲庭から遠い全項目で 0");

    TerritoryFeatures bad{0.0, 0.0, 0.0, 0.0, 0.0, 2.0};
    require_invalid([&] { (void)inaniwa_affinity(bad); }, "範囲外の特徴量を拒否する");
}

} // namespace

int main() {
    try {
        test_names();
        test_waiting_reserve_and_farming();
        test_break_responsibility();
        test_forced_commitment();
        test_counterattack();
        test_exit_policy();
        test_loss_to_draw();
        test_affinity();
    } catch (const std::exception& error) {
        std::cerr << "inaniwa_metrics_test 失敗: " << error.what() << '\n';
        return 1;
    }
    std::cout << "inaniwa_metrics_test 成功\n";
    return 0;
}
