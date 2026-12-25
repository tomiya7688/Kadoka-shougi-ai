#include "kadoka/hyper_alcohol/hyper_alcohol.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

using kadoka::hyper_alcohol::advanced_knight_value;
using kadoka::hyper_alcohol::AdvancedKnightFeatures;
using kadoka::hyper_alcohol::alcohol_concentration;
using kadoka::hyper_alcohol::alcohol_state_for_concentration;
using kadoka::hyper_alcohol::AlcoholState;
using kadoka::hyper_alcohol::AlcoholThresholds;
using kadoka::hyper_alcohol::all_pure_reference_kinds;
using kadoka::hyper_alcohol::AntiRefutationKind;
using kadoka::hyper_alcohol::BranchFamily;
using kadoka::hyper_alcohol::ConcentrationFeatures;
using kadoka::hyper_alcohol::ExploiterKind;
using kadoka::hyper_alcohol::KnownDefenseKind;
using kadoka::hyper_alcohol::next_repair_stage;
using kadoka::hyper_alcohol::onigoroshi_affinity;
using kadoka::hyper_alcohol::onigoroshi_value;
using kadoka::hyper_alcohol::OnigoroshiAffinityInput;
using kadoka::hyper_alcohol::OnigoroshiFeature;
using kadoka::hyper_alcohol::OnigoroshiValueInput;
using kadoka::hyper_alcohol::Provenance;
using kadoka::hyper_alcohol::pure_reference_from_name;
using kadoka::hyper_alcohol::PureReferenceKind;
using kadoka::hyper_alcohol::recovery_value;
using kadoka::hyper_alcohol::RecoveryInput;
using kadoka::hyper_alcohol::RefutationMap;
using kadoka::hyper_alcohol::RepairLoopStage;
using kadoka::hyper_alcohol::surprise_dependency;
using kadoka::hyper_alcohol::to_string;
using kadoka::hyper_alcohol::within_identity;

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kEps = 1e-12;

/* {
  "責務": "[require: 条件が偽なら失敗メッセージ付きで例外を送出する（テストの検査）]",
  "処理": "[1: 条件が偽なら runtime_error を送出する]",
  "引数": "[condition: 検査する条件] [message: 失敗時のメッセージ]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[runtime_error: 条件が偽]",
  "補足": "[テストの共通関数]"
} */
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": "[require_near: 2つの実数が許容差内で等しいことを検査する]",
  "処理": "[1: 差の絶対値が kEps 以下かを確認する]",
  "引数": "[actual: 実際の値] [expected: 期待値] [message: 失敗時のメッセージ]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[runtime_error: 差が許容差を超える]",
  "補足": "[テストの共通関数]"
} */
void require_near(double actual, double expected, const std::string& message) {
    require(std::abs(actual - expected) <= kEps, message);
}

/* {
  "責務": "[expect_invalid: 関数が invalid_argument を送出することを検査する]",
  "処理": "[1: 関数を呼び、invalid_argument なら成功とする 2: 送出されなければ失敗とする]",
  "引数": "[call: 検査する処理] [message: 失敗時のメッセージ]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[runtime_error: invalid_argument が送出されない]",
  "補足": "[テストの共通関数]"
} */
template <typename Call> void expect_invalid(Call call, const std::string& message) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "[test_alcohol_concentration: AlcoholConcentration が5項の係数1の合計になり、負や NaN を拒否することを検査する]",
  "処理": "[1: 既知の値で合計を確認する 2: 負・NaN・無限大を拒否することを確認する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[runtime_error: 検査の失敗]",
  "補足": "[式は Issue #348 の AlcoholConcentration]"
} */
void test_alcohol_concentration() {
    ConcentrationFeatures features;
    features.tactical_commitment = 1.0;
    features.irreversible_attack_moves = 2.0;
    features.sacrifice_amount = 3.0;
    features.king_exposure = 4.0;
    features.knight_overextension = 5.0;
    require_near(alcohol_concentration(features), 15.0, "濃度の合計が一致しません");

    // 全項が 0 なら濃度は 0
    require_near(alcohol_concentration(ConcentrationFeatures{}), 0.0, "既定値の濃度が 0 になりません");

    ConcentrationFeatures negative = features;
    negative.sacrifice_amount = -0.5;
    expect_invalid([&] { alcohol_concentration(negative); }, "負の項を拒否しません");

    ConcentrationFeatures nan_case = features;
    nan_case.king_exposure = kNaN;
    expect_invalid([&] { alcohol_concentration(nan_case); }, "NaN を拒否しません");

    ConcentrationFeatures inf_case = features;
    inf_case.tactical_commitment = kInf;
    expect_invalid([&] { alcohol_concentration(inf_case); }, "無限大を拒否しません");
}

/* {
  "責務": "[test_advanced_knight: AdvancedKnightValue の正負の項と stranded_probability の範囲を検査する]",
  "処理": "[1: 式どおりの値を確認する 2: 確率の範囲外と罰の負値を拒否することを確認する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[runtime_error: 検査の失敗]",
  "補足": "[桂馬の高跳び歩の餌食を罰として表す]"
} */
void test_advanced_knight() {
    AdvancedKnightFeatures features;
    features.fork_pressure = 2.0;
    features.square_control = 1.0;
    features.tempo_gain = 1.0;
    features.attack_synergy = 0.5;
    features.capture_risk = 1.0;
    features.retreat_impossibility = 0.5;
    features.stranded_probability = 0.25;
    require_near(advanced_knight_value(features), 2.0 + 1.0 + 1.0 + 0.5 - 1.0 - 0.5 - 0.25,
                 "AdvancedKnightValue の式が一致しません");

    // 罰の項だけが大きい桂は負の価値になる
    AdvancedKnightFeatures stranded;
    stranded.stranded_probability = 1.0;
    stranded.capture_risk = 1.0;
    require(advanced_knight_value(stranded) < 0.0, "孤立した桂が負の価値になりません");

    AdvancedKnightFeatures out_of_range = features;
    out_of_range.stranded_probability = 1.5;
    expect_invalid([&] { advanced_knight_value(out_of_range); }, "確率の範囲外を拒否しません");

    AdvancedKnightFeatures negative_penalty = features;
    negative_penalty.retreat_impossibility = -0.1;
    expect_invalid([&] { advanced_knight_value(negative_penalty); }, "罰の負値を拒否しません");
}

/* {
  "責務": "[test_onigoroshi_value: OnigoroshiValue が BestResponseValue を必ず含み、必須入力を検査することを確認する]",
  "処理": "[1: 式どおりの値を確認する 2: 最善応手が NaN の時に拒否することを確認する 3: 罠の上振れだけでは最善応手の不足を補えないことを確認する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[runtime_error: 検査の失敗]",
  "補足": "[相手が最善応手を知っている前提を必ず持つ]"
} */
void test_onigoroshi_value() {
    OnigoroshiValueInput input;
    input.best_response_value = -1.0;
    input.exploit_upside = 3.0;
    input.transition_value = 0.5;
    input.refutation_risk = 0.25;
    require_near(onigoroshi_value(input), -1.0 + 3.0 + 0.5 - 0.25, "OnigoroshiValue の式が一致しません");

    // 最善応手の評価が悪ければ、罠の上振れがあっても価値は負になりうる
    OnigoroshiValueInput unsound = input;
    unsound.best_response_value = -10.0;
    unsound.exploit_upside = 1.0;
    require(onigoroshi_value(unsound) < 0.0, "最善応手の不足が価値に反映されません");

    OnigoroshiValueInput nan_best = input;
    nan_best.best_response_value = kNaN;
    expect_invalid([&] { onigoroshi_value(nan_best); }, "NaN の BestResponseValue を拒否しません");

    OnigoroshiValueInput negative_upside = input;
    negative_upside.exploit_upside = -1.0;
    expect_invalid([&] { onigoroshi_value(negative_upside); }, "負の ExploitUpside を拒否しません");
}

/* {
  "責務": "[test_recovery_and_surprise: RecoveryValue と SurpriseDependency の式と検査を確認する]",
  "処理": "[1: 回収価値の式を確認する 2: 構造損失の負値を拒否する 3: 奇襲依存度の差と勝率の範囲を確認する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[runtime_error: 検査の失敗]",
  "補足": "[SurpriseDependency = WinRate(hidden) - WinRate(open)]"
} */
void test_recovery_and_surprise() {
    RecoveryInput recovery;
    recovery.survival = 1.0;
    recovery.transition_quality = 2.0;
    recovery.compensation = 0.5;
    recovery.future_attack = 1.5;
    recovery.permanent_structure_loss = 3.0;
    require_near(recovery_value(recovery), 1.0 + 2.0 + 0.5 + 1.5 - 3.0, "RecoveryValue の式が一致しません");

    RecoveryInput negative_loss = recovery;
    negative_loss.permanent_structure_loss = -1.0;
    expect_invalid([&] { recovery_value(negative_loss); }, "構造損失の負値を拒否しません");

    require_near(surprise_dependency(0.6, 0.5), 0.1, "SurpriseDependency の差が一致しません");
    require_near(surprise_dependency(0.4, 0.5), -0.1, "SurpriseDependency の負の差が一致しません");
    expect_invalid([&] { surprise_dependency(1.2, 0.5); }, "勝率の範囲外を拒否しません");
    expect_invalid([&] { surprise_dependency(0.5, kNaN); }, "NaN の勝率を拒否しません");
}

/* {
  "責務": "[test_identity_and_names: Family の内外判定と表示名を確認する]",
  "処理": "[1: Outside だけが鬼殺し Family の外であることを確認する 2: 表示名が enum と一致することを確認する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[runtime_error: 検査の失敗]",
  "補足": "[石田流・三間飛車への変形は Family の内側]"
} */
void test_identity_and_names() {
    require(within_identity(BranchFamily::ClassicOnigoroshi), "古典鬼殺しが Family の外になっています");
    require(within_identity(BranchFamily::NewOnigoroshi), "新鬼殺しが Family の外になっています");
    require(within_identity(BranchFamily::IshidaTransition), "石田流への変形が Family の外になっています");
    require(within_identity(BranchFamily::ThirdFileRookTransition), "三間飛車への変形が Family の外になっています");
    require(within_identity(BranchFamily::Descendant), "派生が Family の外になっています");
    require(!within_identity(BranchFamily::Outside), "Outside が Family の内側になっています");

    require(to_string(BranchFamily::Outside) == "Outside", "BranchFamily の表示名が一致しません");
    require(to_string(Provenance::AiRepairedBranch) == "AiRepairedBranch", "Provenance の表示名が一致しません");
    require(to_string(AlcoholState::SwitchDrink) == "SwitchDrink", "AlcoholState の表示名が一致しません");
}

/* {
  "責務": "[test_pure_type_names: 特徴・変形・exploiter・受けの種類と修復ループの段階の表示名と循環を確認する]",
  "処理": [
    "各種類の表示名が enum の名前と一致することを確認する",
    "修復ループが Onigoroshi から6段階で一周し、Onigoroshi に戻ることを確認する",
    "Rematch の次が Onigoroshi であることを確認する"
  ],
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[runtime_error: 検査の失敗]",
  "補足": "[Issue #348 の一覧に対応する種類の名前。探索や学習は含まない]"
} */
void test_pure_type_names() {
    require(to_string(OnigoroshiFeature::KnightTrajectory) == "KnightTrajectory",
            "OnigoroshiFeature の表示名が一致しません");
    require(to_string(OnigoroshiFeature::TrapFamiliarity) == "TrapFamiliarity",
            "OnigoroshiFeature の末尾の表示名が一致しません");
    require(to_string(AntiRefutationKind::TransposeToIshida) == "TransposeToIshida",
            "AntiRefutationKind の表示名が一致しません");
    require(to_string(ExploiterKind::DiscoveredRefuter) == "DiscoveredRefuter", "ExploiterKind の表示名が一致しません");
    require(to_string(KnownDefenseKind::GoldDefense) == "GoldDefense", "KnownDefenseKind の表示名が一致しません");
    require(to_string(RepairLoopStage::BranchMutation) == "BranchMutation", "RepairLoopStage の表示名が一致しません");

    RepairLoopStage stage = RepairLoopStage::Onigoroshi;
    for (int step = 0; step < 6; ++step) {
        stage = next_repair_stage(stage);
    }
    require(stage == RepairLoopStage::Onigoroshi, "修復ループが6段階で一周して Onigoroshi に戻りません");
    require(next_repair_stage(RepairLoopStage::Rematch) == RepairLoopStage::Onigoroshi,
            "Rematch の次が Onigoroshi ではありません");
    require(next_repair_stage(RepairLoopStage::Onigoroshi) == RepairLoopStage::ExploiterRefutes,
            "Onigoroshi の次が ExploiterRefutes ではありません");
}

/* {
  "責務": "[test_pure_reference_names: Pure/Reference の5つの識別名、順序、名前からの逆引き、未知の名前の拒否を検査する]",
  "処理": [
    "5つの識別名が Issue #348 の文字列どおりであることを確認する",
    "全件の取得が5件で、識別名が重複せず、逆引きで元の種類に戻ることを確認する",
    "未知の名前と空の名前は std::nullopt になることを確認する"
  ],
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[runtime_error: 検査の失敗]",
  "補足": "[参照版の実行は含まない。識別名だけを検査する]"
} */
void test_pure_reference_names() {
    require(to_string(PureReferenceKind::ClassicOnigoroshi) == "pure_classical_onigoroshi_v1",
            "pure_classical_onigoroshi_v1 の識別名が一致しません");
    require(to_string(PureReferenceKind::TrapSoundnessTradeoff) == "pure_trap_soundness_tradeoff_v1",
            "pure_trap_soundness_tradeoff_v1 の識別名が一致しません");

    const auto kinds = all_pure_reference_kinds();
    require(kinds.size() == 5, "Pure/Reference の識別名が5件ではありません");
    std::unordered_map<std::string, int> seen;
    for (PureReferenceKind kind : kinds) {
        const std::string name(to_string(kind));
        require(++seen[name] == 1, "Pure/Reference の識別名が重複しています: " + name);
        const auto back = pure_reference_from_name(name);
        require(back.has_value() && *back == kind, "逆引きで元の種類に戻りません: " + name);
    }
    require(!pure_reference_from_name("pure_unknown_v1").has_value(), "未知の名前が拒否されません");
    require(!pure_reference_from_name("").has_value(), "空の名前が拒否されません");
}

/* {
  "責務": "[test_refutation_map: 反駁の記録、死んだ枝の除外、入力順の維持、修復枝の登録を検査する]",
  "処理": [
    "枝を登録し、反駁を記録する",
    "同じ最善応手は重複させない",
    "自己対局候補から死んだ枝と Family 外の枝を除き、順序を保つ",
    "修復枝を別IDで登録しても元の死んだ枝は除外されたままであることを確認する",
    "未登録IDや空の反駁を拒否する"
  ],
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[runtime_error: 検査の失敗]",
  "補足": "[死んだ枝を何度も自己対局しない]"
} */
void test_refutation_map() {
    RefutationMap map;
    map.add_branch("classic_main", BranchFamily::ClassicOnigoroshi, Provenance::ClassicOnigoroshi);
    map.add_branch("classic_defended", BranchFamily::ClassicOnigoroshi, Provenance::KnownClassicalDefense);
    map.add_branch("new_line", BranchFamily::NewOnigoroshi, Provenance::NewOnigoroshi);
    map.add_branch("outside_line", BranchFamily::Outside, Provenance::ModernEngineRefutation);
    require(map.size() == 4, "登録数が一致しません");

    map.add_refutation("classic_defended", "6二金");
    map.add_refutation("classic_defended", "6二金");
    require(map.known_best_defenses("classic_defended").size() == 1, "同じ最善応手が重複しています");
    require(map.is_refuted("classic_defended"), "反駁された枝が生存扱いです");
    require(!map.is_refuted("classic_main"), "反駁のない枝が死んだ扱いです");

    const std::vector<std::string> candidates = {"new_line", "classic_defended", "outside_line", "classic_main"};
    const auto targets = map.selfplay_targets(candidates);
    const std::vector<std::string> expected = {"new_line", "classic_main"};
    require(targets == expected, "自己対局候補の除外または順序が一致しません");

    // 修復枝は別IDで登録する。元の死んだ枝は候補から除かれたままになる
    map.add_branch("classic_repaired", BranchFamily::ClassicOnigoroshi, Provenance::AiRepairedBranch);
    const std::vector<std::string> repaired_candidates = {"classic_defended", "classic_repaired"};
    const auto repaired_targets = map.selfplay_targets(repaired_candidates);
    const std::vector<std::string> repaired_expected = {"classic_repaired"};
    require(repaired_targets == repaired_expected, "修復枝の登録で死んだ枝が復活しています");

    expect_invalid([&] { map.add_branch("classic_main", BranchFamily::ClassicOnigoroshi, Provenance::Recovery); },
                   "重複した branch_id を拒否しません");
    expect_invalid([&] { map.add_branch("", BranchFamily::ClassicOnigoroshi, Provenance::Recovery); },
                   "空の branch_id を拒否しません");
    expect_invalid([&] { map.add_refutation("unknown", "7六歩"); }, "未登録の枝への反駁を拒否しません");
    expect_invalid([&] { map.add_refutation("new_line", ""); }, "空の反駁を拒否しません");
    const std::vector<std::string> unknown_candidates = {"unknown"};
    expect_invalid([&] { map.selfplay_targets(unknown_candidates); }, "未登録の候補を拒否しません");
}

/* {
  "責務": "[test_affinity_and_thresholds: 仮の既定式の親和度と攻めの段階の閾値判定を確認する（#348）]",
  "処理": "[1: 親和度が筋の割合と一致し、範囲外を拒否することを確認する 2: 段階の境界値と閾値の順序の検査を確認する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[runtime_error: 検査の失敗]",
  "補足": "[既定式と既定の閾値は仮の値（#348）。値が変わればこの検査の期待値も合わせて変える]"
} */
void test_affinity_and_thresholds() {
    OnigoroshiAffinityInput affinity;
    affinity.passable_files = 3;
    require_near(onigoroshi_affinity(affinity), 3.0 / 9.0, "OnigoroshiAffinity の割合が一致しません");

    affinity.passable_files = 0;
    require_near(onigoroshi_affinity(affinity), 0.0, "候補手が通る筋が 0 の親和度が 0 になりません");
    affinity.passable_files = 9;
    require_near(onigoroshi_affinity(affinity), 1.0, "全筋を通る親和度が 1 になりません");

    affinity.passable_files = 10;
    expect_invalid([&] { onigoroshi_affinity(affinity); }, "筋の数が total_files を超えるのを拒否しません");
    affinity.passable_files = -1;
    expect_invalid([&] { onigoroshi_affinity(affinity); }, "負の筋の数を拒否しません");
    affinity.passable_files = 0;
    affinity.total_files = 0;
    expect_invalid([&] { onigoroshi_affinity(affinity); }, "総筋数 0 を拒否しません");

    AlcoholThresholds thresholds;
    require(alcohol_state_for_concentration(0.0, thresholds) == AlcoholState::SoberSetup,
            "濃度 0 が SoberSetup になりません");
    require(alcohol_state_for_concentration(0.999, thresholds) == AlcoholState::SoberSetup,
            "first_shot 未満が SoberSetup になりません");
    require(alcohol_state_for_concentration(1.0, thresholds) == AlcoholState::FirstShot,
            "first_shot の境界が FirstShot になりません");
    require(alcohol_state_for_concentration(2.0, thresholds) == AlcoholState::High, "high の境界が High になりません");
    require(alcohol_state_for_concentration(3.0, thresholds) == AlcoholState::Hyper,
            "hyper の境界が Hyper になりません");
    expect_invalid([&] { alcohol_state_for_concentration(-0.1, thresholds); }, "負の濃度を拒否しません");
    expect_invalid([&] { alcohol_state_for_concentration(kNaN, thresholds); }, "NaN の濃度を拒否しません");

    AlcoholThresholds unordered = thresholds;
    unordered.high = 0.5;
    expect_invalid([&] { alcohol_state_for_concentration(1.0, unordered); }, "閾値の順序違反を拒否しません");
    AlcoholThresholds negative = thresholds;
    negative.first_shot = -1.0;
    expect_invalid([&] { alcohol_state_for_concentration(1.0, negative); }, "負の閾値を拒否しません");
}

} // namespace

/* {
  "責務": "[main: hyper_alcohol の純粋関数と RefutationMap の検査を順に実行する]",
  "処理": [
    "AlcoholConcentration を検査する",
    "AdvancedKnightValue を検査する",
    "OnigoroshiValue を検査する",
    "RecoveryValue と SurpriseDependency を検査する",
    "Family の内外と表示名を検査する",
    "RefutationMap を検査する",
    "親和度の既定式と攻めの段階の閾値を検査する"
  ],
  "引数": "[なし]",
  "戻り値": "[終了コード: 全検査が成功すれば 0]",
  "副作用": "[標準出力へ結果を出す]",
  "エラー": "[1: いずれかの検査が失敗]",
  "補足": "[ctest から実行される]"
} */
int main() {
    try {
        test_alcohol_concentration();
        test_advanced_knight();
        test_onigoroshi_value();
        test_recovery_and_surprise();
        test_identity_and_names();
        test_refutation_map();
        test_pure_type_names();
        test_pure_reference_names();
        test_affinity_and_thresholds();
    } catch (const std::exception& error) {
        std::cerr << "hyper_alcohol_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "hyper_alcohol_test passed\n";
    return 0;
}
