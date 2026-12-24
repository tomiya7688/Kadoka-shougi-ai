#include "kadoka/repetition.hpp"
#include "kadoka/specialty/termination.hpp"
#include "kadoka/terminal.hpp"

#include <cmath>
#include <cstdint>
#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::RepetitionStatus;
using kadoka::shogi::TerminalPositionStatus;
using kadoka::specialty::classify_terminal_reason;
using kadoka::specialty::GameLengthSummary;
using kadoka::specialty::is_earlier_termination;
using kadoka::specialty::is_rule_terminal;
using kadoka::specialty::make_remaining_plies_records;
using kadoka::specialty::preset_weights;
using kadoka::specialty::RemainingPliesRecord;
using kadoka::specialty::SearchTerminationEvidence;
using kadoka::specialty::select_termination_candidate;
using kadoka::specialty::summarize_game_lengths;
using kadoka::specialty::TerminalReason;
using kadoka::specialty::TerminationAnalysis;
using kadoka::specialty::TerminationAnalyzer;
using kadoka::specialty::TerminationCandidate;
using kadoka::specialty::TerminationConfig;
using kadoka::specialty::TerminationPreset;
using kadoka::specialty::validate_termination_config;

/* {
  "責務": "require: 条件が偽なら失敗理由を報告する",
  "処理": ["1: 条件が偽なら std::runtime_error を送出する"],
  "引数": ["condition: 確かめる条件", "message: 失敗時のメッセージ"],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら std::runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "near: 2つの実数が許容誤差内で等しいかを確かめる",
  "処理": ["1: 差の絶対値が 1e-9 以下なら等しいとみなす"],
  "引数": ["a: 比較する値", "b: 比較する値"],
  "戻り値": "等しいなら true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool near(double a, double b) {
    return std::fabs(a - b) <= 1e-9;
}

/* {
  "責務": "expect_throws: 関数が invalid_argument を送出することを確かめる",
  "処理": ["1: 関数を実行する", "2: invalid_argument が出なければ失敗にする"],
  "引数": ["action: 実行する関数", "message: 失敗時のメッセージ"],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "送出されなければ std::runtime_error"
} */
void expect_throws(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "test_terminal_reason_taxonomy: 終了理由の分類と、ルール上の終了の判定を検証する",
  "処理": ["1: 局面の終局状態と千日手の組み合わせを分類する", "2: ルール上の終了の判定を確かめる"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_terminal_reason_taxonomy() {
    require(classify_terminal_reason(TerminalPositionStatus::Checkmate, RepetitionStatus::None) ==
                TerminalReason::Checkmate,
            "checkmate must be classified as Checkmate");
    require(classify_terminal_reason(TerminalPositionStatus::NoLegalMoves, RepetitionStatus::None) ==
                TerminalReason::NoLegalMoves,
            "no legal moves must be classified as NoLegalMoves");
    require(classify_terminal_reason(TerminalPositionStatus::Ongoing, RepetitionStatus::Draw) ==
                TerminalReason::Repetition,
            "draw by repetition must be classified as Repetition");
    require(classify_terminal_reason(TerminalPositionStatus::Ongoing, RepetitionStatus::BlackLosesPerpetualCheck) ==
                TerminalReason::Repetition,
            "perpetual check loss must be classified as Repetition");
    require(classify_terminal_reason(TerminalPositionStatus::Ongoing, RepetitionStatus::None) ==
                TerminalReason::Ongoing,
            "ongoing position must be classified as Ongoing");
    require(is_rule_terminal(TerminalReason::Checkmate), "Checkmate must be a rule terminal");
    require(is_rule_terminal(TerminalReason::Repetition), "Repetition must be a rule terminal");
    require(!is_rule_terminal(TerminalReason::SearchCutoff), "search cutoff must not be a rule terminal");
    require(!is_rule_terminal(TerminalReason::Ongoing), "ongoing must not be a rule terminal");
}

/* {
  "責務": "test_preset_weights: プリセットの重みと Outcome Floor の有無を検証する",
  "処理": ["1: 各プリセットの重みを確かめる", "2: Outcome Floor は SANE だけにあることを確かめる"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_preset_weights() {
    const auto sane = preset_weights(TerminationPreset::Sane);
    require(near(sane.outcome_weight, 1.0) && near(sane.termination_weight, 1.0) && sane.outcome_floor,
            "SANE must use outcome weight 1, termination weight 1 and the outcome floor");
    const auto pure = preset_weights(TerminationPreset::PureEndGame);
    require(near(pure.outcome_weight, 0.0) && near(pure.termination_weight, 1.0) && !pure.outcome_floor,
            "PURE_END_GAME must have outcome weight 0 and no outcome floor");
    const auto end_it = preset_weights(TerminationPreset::EndIt);
    require(end_it.outcome_weight < 1.0 && near(end_it.termination_weight, 1.0),
            "END_IT must weight termination above outcome");
    require(!preset_weights(TerminationPreset::Balanced).outcome_floor, "BALANCED must not use the outcome floor");
}

/* {
  "責務": "test_analyzer_formulas: Endability・期待残り手数・終局圧力の式を検証する",
  "処理": ["1: 終局が見つかった場合の値を確かめる", "2: 終局が見つからなかった場合は H を打切り値にすることを確かめる"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_analyzer_formulas() {
    const TerminationAnalyzer analyzer(TerminationConfig{});

    /* 密度 0.5・強制応手 2/4・平均手数 8（H=32）: Endability=(0.5+0.5+0.75)/3, urgency=0.5-0.25 */
    const TerminationAnalysis found = analyzer.analyze(SearchTerminationEvidence{100, 50, 8.0, 4, 2});
    require(found.terminal_found, "terminal nodes must mark the terminal as found");
    require(near(found.terminal_density, 0.5), "density must be terminal_nodes / searched_nodes");
    require(near(found.forcing_reply_ratio, 0.5), "forcing ratio must be forcing / legal");
    require(near(found.endability, (0.5 + 0.5 + 0.75) / 3.0), "endability must be the mean of three terms");
    require(near(found.expected_remaining_plies, 8.0), "expected remaining plies must be the mean depth");
    require(near(found.urgency, 0.25), "urgency must be alpha * density - beta * depth / H");

    /* 終局が見つからない: 密度0・期待残り手数はH（打切り値）・終局圧力は -1 */
    const TerminationAnalysis not_found = analyzer.analyze(SearchTerminationEvidence{40, 0, 0.0, 0, 0});
    require(!not_found.terminal_found, "no terminal nodes must mark the terminal as not found");
    require(near(not_found.expected_remaining_plies, 32.0), "not found must use horizon as the cutoff value");
    require(near(not_found.urgency, -1.0), "not found must have urgency -1 with alpha and beta equal to 1");
    require(near(not_found.endability, 0.0), "not found must have endability 0");
}

/* {
  "責務": "test_analyzer_rejects_invalid_input: 不整合な証拠と範囲外の設定を拒否することを検証する",
  "処理": ["1: 節点0・終局数の超過・強制応手の超過・手数の H 超過を拒否する", "2: 範囲外の設定を拒否する"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されなければ std::runtime_error"
} */
void test_analyzer_rejects_invalid_input() {
    const TerminationAnalyzer analyzer(TerminationConfig{});
    expect_throws([&] { static_cast<void>(analyzer.analyze(SearchTerminationEvidence{0, 0, 0.0, 0, 0})); },
                  "zero searched nodes must be rejected");
    expect_throws([&] { static_cast<void>(analyzer.analyze(SearchTerminationEvidence{10, 11, 4.0, 0, 0})); },
                  "terminal nodes above searched nodes must be rejected");
    expect_throws([&] { static_cast<void>(analyzer.analyze(SearchTerminationEvidence{10, 5, 4.0, 2, 3})); },
                  "forcing replies above legal replies must be rejected");
    expect_throws([&] { static_cast<void>(analyzer.analyze(SearchTerminationEvidence{10, 5, 40.0, 2, 1})); },
                  "terminal depth above the horizon must be rejected");

    TerminationConfig bad_alpha;
    bad_alpha.alpha = 1.5;
    expect_throws([&] { validate_termination_config(bad_alpha); }, "alpha above 1 must be rejected");
    TerminationConfig bad_horizon;
    bad_horizon.horizon_ply = 0;
    expect_throws([&] { validate_termination_config(bad_horizon); }, "zero horizon must be rejected");
    TerminationConfig bad_scale;
    bad_scale.base_cp_scale = 0.0;
    expect_throws([&] { validate_termination_config(bad_scale); }, "zero base scale must be rejected");
}

/* {
  "責務": "test_sane_outcome_floor: SANE が Outcome Floor 内の候補から終局圧力が最大のものを選ぶことを検証する",
  "処理": ["1: 最善から epsilon 外の候補を除外することを確かめる", "2: 基準評価が無ければ拒否することを確かめる"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_sane_outcome_floor() {
    const TerminationConfig config{};
    /* 最善 100cp、epsilon 50cp: 40cp の候補は floor 外。終局圧力が最大の 90cp（添字1）を選ぶ */
    const std::vector<TerminationCandidate> candidates{{100, 0.1}, {90, 0.9}, {40, 1.0}};
    require(select_termination_candidate(candidates, TerminationPreset::Sane, config) == 1,
            "SANE must pick the highest urgency inside the outcome floor");

    const std::vector<TerminationCandidate> no_base{{std::nullopt, 0.5}};
    expect_throws([&] { static_cast<void>(select_termination_candidate(no_base, TerminationPreset::Sane, config)); },
                  "SANE must require base scores for the outcome floor");
}

/* {
  "責務": "test_pure_and_end_it_selection: PURE は終局圧力だけで選び、END_IT は加重和で選ぶことを検証する",
  "処理": ["1: PURE は基準評価が無くても同点を添字の小さい方にして選ぶ", "2: END_IT は負けの候補でも短い終局を選び得ることを確かめる", "3: BALANCED は基準評価が無ければ拒否する"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_pure_and_end_it_selection() {
    const TerminationConfig config{};
    const std::vector<TerminationCandidate> pure{{std::nullopt, 0.2}, {std::nullopt, 0.7}, {std::nullopt, 0.7}};
    require(select_termination_candidate(pure, TerminationPreset::PureEndGame, config) == 1,
            "PURE_END_GAME must pick the first of the tied highest urgency");

    /* END_IT: 候補0は 0cp・urgency 0、候補1は -300cp・urgency 1。0.25 * -0.3 + 1 > 0 なので候補1 */
    const std::vector<TerminationCandidate> end_it{{0, 0.0}, {-300, 1.0}};
    require(select_termination_candidate(end_it, TerminationPreset::EndIt, config) == 1,
            "END_IT must prefer a shorter ending even when the outcome is worse");

    const std::vector<TerminationCandidate> no_base{{std::nullopt, 0.5}};
    expect_throws(
        [&] { static_cast<void>(select_termination_candidate(no_base, TerminationPreset::Balanced, config)); },
        "BALANCED must require base scores");
    expect_throws([&] { static_cast<void>(select_termination_candidate({}, TerminationPreset::PureEndGame, config)); },
                  "empty candidates must be rejected");
}

/* {
  "責務": "test_game_length_summary: 平均と中央値の計算を検証する",
  "処理": ["1: 偶数個の中央値が中央2つの平均になることを確かめる", "2: 奇数個と空の一覧を確かめる"],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_game_length_summary() {
    const GameLengthSummary even = summarize_game_lengths({3, 1, 2, 4});
    require(near(even.average, 2.5), "average of 1..4 must be 2.5");
    require(near(even.median, 2.5), "median of even count must be the mean of the two middle values");
    const GameLengthSummary odd = summarize_game_lengths({9, 5, 7});
    require(near(odd.average, 7.0), "average of 5,7,9 must be 7");
    require(near(odd.median, 7.0), "median of odd count must be the middle value");
    expect_throws([] { static_cast<void>(summarize_game_lengths({})); }, "empty game lengths must be rejected");
}

/* {
  "責務": "test_remaining_plies_telemetry: 実際の残り手数の記録が手数と終了理由から正しく作られ、探索打切りを拒否することを検証する",
  "処理": [
    "1: 総手数 3 の終局で 4 件の記録（0..3）が作られ、残り手数が 3,2,1,0 になることを確かめる",
    "2: 終了理由が各ルール上の終了（Checkmate・NoLegalMoves・Repetition）で記録が作られることを確かめる",
    "3: 探索打切り（SearchCutoff）と Ongoing を拒否することを確かめる"
  ],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_remaining_plies_telemetry() {
    const std::vector<RemainingPliesRecord> records = make_remaining_plies_records(3, TerminalReason::Checkmate);
    require(records.size() == 4, "a game of 3 plies must give 4 records (ply 0..3)");
    require(records[0].remaining_plies == 3 && records[1].remaining_plies == 2, "remaining plies must count down");
    require(records[2].remaining_plies == 1 && records[3].remaining_plies == 0, "last record must have 0 remaining");
    require(records[3].ply_index == 3 && records[3].terminal_reason == TerminalReason::Checkmate,
            "last record must keep the terminal reason");
    require(make_remaining_plies_records(0, TerminalReason::NoLegalMoves).size() == 1,
            "a game of 0 plies must give one record");
    require(make_remaining_plies_records(2, TerminalReason::Repetition).size() == 3,
            "repetition is a rule terminal reason");
    expect_throws([] { static_cast<void>(make_remaining_plies_records(3, TerminalReason::SearchCutoff)); },
                  "search cutoff must not be recorded as an actual terminal");
    expect_throws([] { static_cast<void>(make_remaining_plies_records(3, TerminalReason::Ongoing)); },
                  "an ongoing game must not be recorded as finished");
}

/* {
  "責務": "test_earlier_termination: 候補側の平均手数が基準側より小さい時だけ終局が早まったと判定することを確かめる（#405 の Buzzer vs Snail の判定の部品）",
  "処理": [
    "1: 候補側の平均が小さい時に true になることを確かめる",
    "2: 候補側の平均が大きい時と同じ時は false になることを確かめる",
    "3: 空の一覧を拒否することを確かめる"
  ],
  "引数": [],
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば std::runtime_error"
} */
void test_earlier_termination() {
    require(is_earlier_termination({10, 20}, {30, 40}), "a shorter average must count as earlier termination");
    require(!is_earlier_termination({30, 40}, {10, 20}), "a longer average must not count as earlier termination");
    require(!is_earlier_termination({10, 20}, {10, 20}), "an equal average must not count as earlier termination");
    expect_throws([] { static_cast<void>(is_earlier_termination({}, {1})); },
                  "an empty candidate list must be rejected");
    expect_throws([] { static_cast<void>(is_earlier_termination({1}, {})); },
                  "an empty baseline list must be rejected");
}

} /* namespace */

int main() {
    try {
        test_terminal_reason_taxonomy();
        test_preset_weights();
        test_analyzer_formulas();
        test_analyzer_rejects_invalid_input();
        test_sane_outcome_floor();
        test_pure_and_end_it_selection();
        test_game_length_summary();
        test_remaining_plies_telemetry();
        test_earlier_termination();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
