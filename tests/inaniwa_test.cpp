#include "kadoka/inaniwa/inaniwa.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::inaniwa;

/*
{
  "責務": {
    "check": "条件がfalseならテストを失敗させる"
  },
  "処理": [
    "1: 条件を確認する",
    "2: falseなら失敗理由を例外で通知する"
  ],
  "引数": {
    "condition": "検証条件",
    "message": "失敗理由"
  },
  "戻り値": [
    ""
  ]
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "near": "2つの実数が許容差内で等しいかを判定する"
  },
  "処理": [
    "1: 差の絶対値を求める",
    "2: 許容差 1e-9 以下なら等しいとみなす"
  ],
  "引数": {
    "actual": "実際の値",
    "expected": "期待する値"
  },
  "戻り値": {
    "bool": "許容差内なら true"
  }
}
*/
bool near(const double actual, const double expected) {
    return std::fabs(actual - expected) <= 1e-9;
}

/*
{
  "責務": {
    "expect_invalid": "関数が invalid_argument を投げることを検査する"
  },
  "処理": [
    "1: 関数を実行する",
    "2: invalid_argument が投げられなければ失敗させる"
  ],
  "引数": {
    "action": "検査する処理",
    "message": "失敗理由"
  },
  "戻り値": [
    ""
  ],
  "エラー": [
    "invalid_argument が投げられない場合は失敗させる"
  ]
}
*/
void expect_invalid(const std::function<void()>& action, const char* message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": {
    "test_names": "作物状態・歴史 bucket・参照実装の名前と内側判定を検査する"
  },
  "処理": [
    "1: 作物状態の名前と内側判定を確認する",
    "2: 歴史 bucket と参照実装の名前を確認する"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_names() {
    check(crop_state_name(CropState::FallowField) == "FALLOW_FIELD", "作物状態の名前");
    check(crop_state_name(CropState::Outside) == "OUTSIDE", "作物状態 OUTSIDE の名前");
    check(is_inside_inaniwa(CropState::FlatField), "FLAT_FIELD は内側");
    check(is_inside_inaniwa(CropState::Counterharvest), "COUNTERHARVEST は内側");
    check(!is_inside_inaniwa(CropState::EscapeField), "ESCAPE_FIELD は外側");
    check(!is_inside_inaniwa(CropState::Descendant), "DESCENDANT は外側");
    check(!is_inside_inaniwa(CropState::Outside), "OUTSIDE は外側");
    check(historical_bucket_name(HistoricalBucket::MaruyamaSpecial) == "MARUYAMA_SPECIAL", "bucket の名前");
    check(historical_bucket_name(HistoricalBucket::Descendant) == "DESCENDANT", "bucket DESCENDANT の名前");
    check(pure_reference_name(PureReference::InaniwaHistoricalV1) == "pure_inaniwa_historical_v1", "参照実装の名前");
    check(pure_reference_name(PureReference::ForcedCommitmentV1) == "pure_forced_commitment_v1",
          "参照実装の名前 ForcedCommitment");
}

/*
{
  "責務": {
    "test_territory": "稲庭領域の適合度（重み付き平均・閾値・入力の検査）を検査する"
  },
  "処理": [
    "1: 全て 1 と全て 0 の適合度を確認する",
    "2: 重みを偏らせた時の重み付き平均を確認する",
    "3: 閾値の境界と不正な入力を確認する"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_territory() {
    const InaniwaPreference preference{};
    InaniwaFeatures high{1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0};
    InaniwaFeatures low{};
    check(near(inaniwa_affinity(high, preference), 1.0), "全て1なら適合度1");
    check(near(inaniwa_affinity(low, preference), 0.0), "全て0なら適合度0");

    InaniwaPreference weighted{};
    weighted.feature_weights = {3.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0};
    InaniwaFeatures first_only{};
    first_only.pawn_line_preservation = 1.0;
    check(near(inaniwa_affinity(first_only, weighted), 3.0 / 10.0), "重み付き平均");

    check(in_inaniwa_territory(0.5, preference), "閾値ちょうどは領域に入る");
    check(!in_inaniwa_territory(0.49, preference), "閾値未満は領域に入らない");

    InaniwaFeatures out_of_range{};
    out_of_range.king_safety = 1.5;
    expect_invalid([&] { static_cast<void>(inaniwa_affinity(out_of_range, preference)); }, "範囲外の特徴量は失敗");
    InaniwaPreference zero_weights{};
    zero_weights.feature_weights.fill(0.0);
    expect_invalid([&] { validate_preference(zero_weights); }, "重みの合計0は失敗");
    expect_invalid([&] { static_cast<void>(in_inaniwa_territory(-0.1, preference)); }, "負の適合度は失敗");
}

/*
{
  "責務": {
    "test_waiting": "待機手の余力と循環の分類（禁止・生産的・中立）を検査する"
  },
  "処理": [
    "1: 余力の合計と負の個数の失敗を確認する",
    "2: 構造変化・反復回数による分類を確認する",
    "3: 反復閾値が不正な場合の失敗を確認する"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_waiting() {
    check(waiting_reserve(WaitingMoves{2, 3, 4}) == 9, "WaitingReserve は3種類の合計");
    expect_invalid([] { static_cast<void>(waiting_reserve(WaitingMoves{-1, 0, 0})); }, "負の待機手は失敗");

    const RepetitionPolicy policy{};
    check(classify_waiting_cycle(WaitingCycleRecord{5, true}, policy) == CycleVerdict::Productive,
          "構造が変われば生産的");
    check(classify_waiting_cycle(WaitingCycleRecord{3, false}, policy) == CycleVerdict::Forbidden,
          "構造が変わらず閾値回の反復は禁止");
    check(classify_waiting_cycle(WaitingCycleRecord{2, false}, policy) == CycleVerdict::Neutral,
          "閾値未満の反復は中立");
    RepetitionPolicy bad{};
    bad.farming_repeat_threshold = 1;
    expect_invalid([&] { static_cast<void>(classify_waiting_cycle(WaitingCycleRecord{1, false}, bad)); },
                   "閾値1は失敗");
}

/*
{
  "責務": {
    "test_break": "打開責任・ForcedCommitment の符号と値を検査する"
  },
  "処理": [
    "1: 相手だけが動ける場合は +1（自分が動かす）、自分だけなら -1 を確認する",
    "2: 陣形の劣化が余力を減らすことを確認する",
    "3: ForcedCommitment の和と負の項の失敗を確認する"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_break_and_commitment() {
    check(near(break_responsibility(BreakInputs{0, 0, 0, 0, 3}), 1.0), "相手だけ余力があれば自分が動かす");
    check(near(break_responsibility(BreakInputs{3, 0, 0, 0, 0}), -1.0), "自分だけ余力があれば相手が動かす");
    check(near(break_responsibility(BreakInputs{2, 0, 1, 1, 0}), 0.0), "余力が等しければ0");
    check(near(break_responsibility(BreakInputs{0, 0, 0, 0, 0}), 0.0), "両方0なら0");
    check(near(break_responsibility(BreakInputs{3, 3, 0, 0, 2}), 1.0), "陣形の劣化で自分の余力は0になる");
    expect_invalid([] { static_cast<void>(break_responsibility(BreakInputs{-1, 0, 0, 0, 0})); }, "負の入力は失敗");

    CommitmentFeatures commitment{1.0, 2.0, 0.5, 0.25, 0.25};
    check(near(forced_commitment(commitment), 4.0), "ForcedCommitment は各項の和");
    expect_invalid([] { static_cast<void>(forced_commitment(CommitmentFeatures{-1.0, 0.0, 0.0, 0.0, 0.0})); },
                   "負の項は失敗");
}

/*
{
  "責務": {
    "test_counterattack": "反撃の発火（CounterattackTrigger）の式と閾値を検査する"
  },
  "処理": [
    "1: 全て 1 で同一性の費用が 0 の時は発火することを確認する",
    "2: 同一性の費用で減点されることを確認する",
    "3: 全て 0 では発火しないことを確認する"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_counterattack() {
    const CounterattackPreference preference{};
    const auto fire = counterattack_trigger(CounterattackFeatures{1.0, 1.0, 1.0, 1.0, 0.0}, preference);
    check(near(fire.score, 4.0) && fire.trigger, "全て1なら発火");
    const auto cost = counterattack_trigger(CounterattackFeatures{1.0, 0.0, 0.0, 0.0, 0.5}, preference);
    check(near(cost.score, 0.5) && !cost.trigger, "同一性の費用で減点され閾値未満");
    const auto zero = counterattack_trigger(CounterattackFeatures{}, preference);
    check(near(zero.score, 0.0) && !zero.trigger, "全て0では発火しない");
    expect_invalid(
        [] {
            static_cast<void>(
                counterattack_trigger(CounterattackFeatures{2.0, 0.0, 0.0, 0.0, 0.0}, CounterattackPreference{}));
        },
        "範囲外の特徴量は失敗");
}

/*
{
  "責務": {
    "test_exit": "離脱の判断（hard floor・余裕・同一性の記録）を検査する"
  },
  "処理": [
    "1: Pwin と戦術的安全の床を下回る時は安全のため離脱することを確認する",
    "2: 余裕ちょうどの差で価値のため離脱することを確認する",
    "3: 差が余裕に届かない時は留まること、同一性の床の記録を確認する"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_exit() {
    const ExitPreference preference{};
    ExitValues values{0.5, 0.75, 0.4, 0.9, 0.9};
    const ExitResult safety = decide_exit(values, preference);
    check(safety.decision == ExitDecision::ExitForSafety, "Pwin が床未満なら安全のため離脱");
    check(!safety.identity_below_floor, "同一性が床以上なら記録は false");

    values.pwin = 0.6;
    values.identity_score = 0.25;
    const ExitResult value = decide_exit(values, preference);
    check(value.decision == ExitDecision::ExitForValue, "差が余裕ちょうどなら価値のため離脱");
    check(value.identity_below_floor, "同一性が床未満なら記録する");

    values.exit_value = 0.55;
    check(decide_exit(values, preference).decision == ExitDecision::Stay, "差が余裕に届かなければ留まる");

    ExitValues unsafe{0.5, 0.5, 0.6, 0.4, 0.9};
    check(decide_exit(unsafe, preference).decision == ExitDecision::ExitForSafety, "戦術的安全の床未満なら離脱");
}

/*
{
  "責務": {
    "test_outcomes": "負けを引き分けに変えた割合と、draw != win の価値を検査する"
  },
  "処理": [
    "1: 負けが無い時は空、ある時は割合を確認する",
    "2: 引き分けの価値が勝ちと同じでないことを確認する",
    "3: 不正な入力の失敗を確認する"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_outcomes() {
    check(!loss_to_draw_conversion(LossConversionCounts{0, 0}).has_value(), "負けが無ければ空");
    const auto conversion = loss_to_draw_conversion(LossConversionCounts{4, 2});
    check(conversion.has_value() && near(*conversion, 0.5), "負けの2/4は0.5");
    expect_invalid([] { static_cast<void>(loss_to_draw_conversion(LossConversionCounts{1, 2})); },
                   "引き分けが負けを超えれば失敗");

    const RepetitionPolicy policy{};
    check(near(outcome_score(GameOutcome::Win, policy), 1.0), "勝ちは1");
    check(near(outcome_score(GameOutcome::Draw, policy), 0.5), "引き分けは draw_value");
    check(near(outcome_score(GameOutcome::Loss, policy), 0.0), "負けは0");
    RepetitionPolicy bad{};
    bad.draw_value = 1.5;
    expect_invalid([&] { static_cast<void>(outcome_score(GameOutcome::Draw, bad)); }, "範囲外の draw_value は失敗");
}

/*
{
  "責務": {
    "test_time_control": "時間制御ごとの集計と、時計によらない勝率を検査する"
  },
  "処理": [
    "1: 4局の集計から勝率と時計によらない勝率を確認する",
    "2: 対局の無い時間制御は空を返すことを確認する",
    "3: 時計による勝ちが勝ち以外なら失敗することを確認する"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_time_control() {
    TimeControlMatrix matrix{};
    record_game(matrix, TimeControl::NoIncrement, GameOutcome::Win, false);
    record_game(matrix, TimeControl::NoIncrement, GameOutcome::Win, true);
    record_game(matrix, TimeControl::NoIncrement, GameOutcome::Win, false);
    record_game(matrix, TimeControl::NoIncrement, GameOutcome::Loss, false);
    const auto rate = win_rate(matrix, TimeControl::NoIncrement);
    check(rate.has_value() && near(*rate, 0.75), "勝率は3/4");
    const auto board = clock_independent_win_rate(matrix, TimeControl::NoIncrement);
    check(board.has_value() && near(*board, 0.5), "時計によらない勝率は2/4");
    check(!win_rate(matrix, TimeControl::Byoyomi).has_value(), "対局が無ければ空");
    expect_invalid([&] { record_game(matrix, TimeControl::Byoyomi, GameOutcome::Draw, true); },
                   "引き分けの時計勝ちは失敗");
}

/*
{
  "責務": {
    "test_provenance": "歴史データを由来ごとに分離し、根拠の無い件を拒否することを検査する"
  },
  "処理": [
    "1: 3種類の由来ごとに件数が分かれることを確認する",
    "2: 出典の無い source-confirmed と空の識別子を拒否することを確認する"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_provenance() {
    const std::vector<HistoricalEntry> entries{
        HistoricalEntry{"a", HistoricalBucket::Original, Provenance::SourceConfirmed, "source"},
        HistoricalEntry{"b", HistoricalBucket::WaitingPatterns, Provenance::Reconstructed, "basis"},
        HistoricalEntry{"c", HistoricalBucket::ModernCounters, Provenance::AiGenerated, ""},
    };
    const ProvenanceSplit split = split_by_provenance(entries);
    check(split.source_confirmed.size() == 1 && split.reconstructed.size() == 1 && split.ai_generated.size() == 1,
          "由来ごとに1件ずつ分かれる");

    const std::vector<HistoricalEntry> no_source{
        HistoricalEntry{"d", HistoricalBucket::Counterattack, Provenance::SourceConfirmed, ""}};
    expect_invalid([&] { static_cast<void>(split_by_provenance(no_source)); }, "出典の無い source-confirmed は失敗");
    const std::vector<HistoricalEntry> no_id{HistoricalEntry{"", HistoricalBucket::Exit, Provenance::AiGenerated, ""}};
    expect_invalid([&] { static_cast<void>(split_by_provenance(no_id)); }, "空の識別子は失敗");
}

/*
{
  "責務": {
    "test_repair_and_exploiter": "修復ループの失敗の分類と exploiter の名前・識別子の検査を行う"
  },
  "処理": [
    "1: 兆候が無ければ失敗は空、全て真なら9種類が種類の順に並ぶことを確認する",
    "2: 1つだけの兆候が対応する種類になることを確認する",
    "3: 失敗の種類・exploiter の攻め方の名前と件数を確認する",
    "4: 空の識別子と重複を不正として拒否することを確認する"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_repair_and_exploiter() {
    check(classify_failures(FailureSignals{}).empty(), "兆候が無ければ失敗は空");

    const FailureSignals all{true, true, true, true, true, true, true, true, true};
    const std::vector<FailureKind> kinds = classify_failures(all);
    check(kinds.size() == kFailureKindCount, "全ての兆候から9種類の失敗");
    check(kinds.front() == FailureKind::StructuralHole && kinds.back() == FailureKind::NoEscapeRoute,
          "失敗の種類は種類の順");

    FailureSignals one{};
    one.king_trap = true;
    const std::vector<FailureKind> only_king = classify_failures(one);
    check(only_king.size() == 1 && only_king.front() == FailureKind::KingTrap, "玉の詰みの兆候は KingTrap だけ");

    FailureSignals clock{};
    clock.clock_failure = true;
    clock.late_counterattack = true;
    const std::vector<FailureKind> pair = classify_failures(clock);
    check(pair.size() == 2 && pair[0] == FailureKind::ClockFailure && pair[1] == FailureKind::LateCounterattack,
          "複数の兆候は種類の順に並ぶ");

    check(failure_kind_name(FailureKind::RepetitionLossOrDraw) == "REPETITION_LOSS_OR_DRAW", "失敗の名前");
    check(failure_kind_name(FailureKind::NoEscapeRoute) == "NO_ESCAPE_ROUTE", "失敗 NO_ESCAPE_ROUTE の名前");
    check(kExploiterAttackCount == 11, "exploiter の攻め方は11種類");
    check(exploiter_attack_name(ExploiterAttack::ClocklessBreak) == "CLOCKLESS_BREAK", "攻め方の名前");
    check(exploiter_attack_name(ExploiterAttack::ForcedStructuralConcession) == "FORCED_STRUCTURAL_CONCESSION",
          "攻め方 FORCED_STRUCTURAL_CONCESSION の名前");

    const std::vector<ExploiterSpec> population{
        ExploiterSpec{"e1", ExploiterAttack::CentralBuildup, Provenance::SourceConfirmed},
        ExploiterSpec{"e2", ExploiterAttack::PawnSacrifice, Provenance::AiGenerated}};
    validate_exploiter_population(population);

    const std::vector<ExploiterSpec> no_id{
        ExploiterSpec{"", ExploiterAttack::SlowImprovement, Provenance::AiGenerated}};
    expect_invalid([&] { validate_exploiter_population(no_id); }, "空の識別子は失敗");
    const std::vector<ExploiterSpec> dup{
        ExploiterSpec{"e1", ExploiterAttack::SlowImprovement, Provenance::AiGenerated},
        ExploiterSpec{"e1", ExploiterAttack::ZugzwangPressure, Provenance::AiGenerated}};
    expect_invalid([&] { validate_exploiter_population(dup); }, "重複した識別子は失敗");
}

/*
{
  "責務": {
    "test_pure_reference_and_add_exploiter": "Pure / Reference の1項ごとの値（既定値 1.0）と、exploiter の追加・検査を検査する"
  },
  "処理": [
    "1: 5つの参照それぞれが対応する1項だけを返すことを、手計算の値と照合する",
    "2: 重みの 0・負・無効な入力と、使わない項の重みの影響を確認する",
    "3: exploiter の追加が元の一覧を変えず、重複・空・未知の攻め方を拒否することを確認する"
  ],
  "戻り値": [
    ""
  ]
}
*/
void test_pure_reference_and_add_exploiter() {
    PureReferenceInputs inputs{};
    // 低い陣形の度合いだけ 0.25、他の特徴量は 0.75（適合度は (7 * 0.75 + 0.25) / 8 = 0.6875）
    inputs.features = InaniwaFeatures{0.75, 0.25, 0.75, 0.75, 0.75, 0.75, 0.75, 0.75};
    inputs.waiting = WaitingMoves{1, 2, 3};
    inputs.break_inputs = BreakInputs{3, 1, 2, 1, 0};
    inputs.commitment = CommitmentFeatures{0.5, 0.25, 0.25, 0.0, 0.0};

    const PureReferenceWeights defaults{};
    check(near(defaults.inaniwa_historical, 1.0) && near(defaults.forced_commitment, 1.0), "既定の重みは 1.0");
    check(near(pure_reference_value(PureReference::InaniwaHistoricalV1, inputs, defaults), 0.6875),
          "InaniwaHistoricalV1 は適合度だけ");
    check(near(pure_reference_value(PureReference::WaitingMoveEconomyV1, inputs, defaults), 6.0),
          "WaitingMoveEconomyV1 は待機の余力だけ");
    check(near(pure_reference_value(PureReference::BreakResponsibilityV1, inputs, defaults), 0.2),
          "BreakResponsibilityV1 は打開責任だけ");
    check(near(pure_reference_value(PureReference::LowStructureDefenseV1, inputs, defaults), 0.25),
          "LowStructureDefenseV1 は低い陣形の度合いだけ");
    check(near(pure_reference_value(PureReference::ForcedCommitmentV1, inputs, defaults), 1.0),
          "ForcedCommitmentV1 は譲歩量だけ");

    PureReferenceWeights doubled{};
    doubled.forced_commitment = 2.0;
    check(near(pure_reference_value(PureReference::ForcedCommitmentV1, inputs, doubled), 2.0),
          "重みは対応する1項に掛かる");
    check(near(pure_reference_value(PureReference::InaniwaHistoricalV1, inputs, doubled), 0.6875),
          "他の参照の重みは影響しない");

    PureReferenceWeights zero{};
    zero.waiting_move_economy = 0.0;
    check(near(pure_reference_value(PureReference::WaitingMoveEconomyV1, inputs, zero), 0.0), "重み 0 は値 0");

    PureReferenceWeights negative{};
    negative.low_structure_defense = -1.0;
    expect_invalid(
        [&] { static_cast<void>(pure_reference_value(PureReference::LowStructureDefenseV1, inputs, negative)); },
        "負の重みは失敗");
    check(near(pure_reference_value(PureReference::ForcedCommitmentV1, inputs, negative), 1.0),
          "使わない参照の負の重みでは失敗しない");

    PureReferenceInputs bad_structure = inputs;
    bad_structure.features.low_rank_compactness = 1.5;
    expect_invalid(
        [&] { static_cast<void>(pure_reference_value(PureReference::LowStructureDefenseV1, bad_structure, defaults)); },
        "範囲外の低い陣形の度合いは失敗");

    const std::vector<ExploiterSpec> base{
        ExploiterSpec{"e1", ExploiterAttack::CentralBuildup, Provenance::SourceConfirmed}};
    const std::vector<ExploiterSpec> grown =
        add_exploiter(base, ExploiterSpec{"e2", ExploiterAttack::PawnSacrifice, Provenance::AiGenerated});
    check(grown.size() == 2 && grown[1].id == "e2", "追加した exploiter は末尾に入る");
    check(base.size() == 1, "追加しても元の一覧は変わらない");
    expect_invalid(
        [&] {
            static_cast<void>(
                add_exploiter(base, ExploiterSpec{"e1", ExploiterAttack::SlowImprovement, Provenance::AiGenerated}));
        },
        "重複した識別子の追加は失敗");
    expect_invalid(
        [&] {
            static_cast<void>(
                add_exploiter(base, ExploiterSpec{"", ExploiterAttack::SlowImprovement, Provenance::AiGenerated}));
        },
        "空の識別子の追加は失敗");
    expect_invalid(
        [&] {
            static_cast<void>(
                add_exploiter(base, ExploiterSpec{"e3", static_cast<ExploiterAttack>(99), Provenance::AiGenerated}));
        },
        "未知の攻め方の追加は失敗");
}

} // namespace

int main() {
    try {
        test_names();
        test_territory();
        test_waiting();
        test_break_and_commitment();
        test_counterattack();
        test_exit();
        test_outcomes();
        test_time_control();
        test_provenance();
        test_repair_and_exploiter();
        test_pure_reference_and_add_exploiter();
    } catch (const std::exception& error) {
        std::cerr << "inaniwa_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "inaniwa_test passed\n";
    return 0;
}
