#include "kadoka/fear_lab/courage_ablation.hpp"
#include "kadoka/fear_lab/fear_benchmark.hpp"
#include "kadoka/fear_lab/pure_reference.hpp"
#include "kadoka/risk_search/risk_search_strategy.hpp"
#include "kadoka/specialty/fear_components.hpp"
#include "kadoka/specialty/fear_state.hpp"
#include "kadoka/specialty/fear_transform.hpp"
#include "kadoka/specialty/scariest_response.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::fear_lab::benchmark_report_json;
using kadoka::fear_lab::BenchmarkParams;
using kadoka::fear_lab::BenchmarkReport;
using kadoka::fear_lab::choose_courage_move;
using kadoka::fear_lab::choose_courage_moves;
using kadoka::fear_lab::courage_settings;
using kadoka::fear_lab::courage_variant_name;
using kadoka::fear_lab::CourageCandidate;
using kadoka::fear_lab::CourageCase;
using kadoka::fear_lab::CourageChoice;
using kadoka::fear_lab::CourageSettings;
using kadoka::fear_lab::CourageVariant;
using kadoka::fear_lab::pure_reference_evaluate;
using kadoka::fear_lab::pure_reference_from_machine_name;
using kadoka::fear_lab::pure_reference_manifest;
using kadoka::fear_lab::PureReferenceId;
using kadoka::fear_lab::PureReferenceParams;
using kadoka::fear_lab::run_fear_benchmark;
using kadoka::fear_lab::summarize_choices;
using kadoka::fear_lab::VariantMetrics;
using kadoka::risk_search::WorstCaseStrategy;
using kadoka::specialty::catastrophe_penalty;
using kadoka::specialty::escape_value;
using kadoka::specialty::fear_from_risk;
using kadoka::specialty::fear_state_v0;
using kadoka::specialty::FearStateParams;
using kadoka::specialty::scariest_response;
using kadoka::specialty::unknown_fear;

constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

/* {
  "責務": "[require: 条件が偽なら失敗メッセージ付きで例外を送出する（テストの検査）]",
  "処理": "[1: 条件が偽なら runtime_error を送出する]",
  "引数": "[condition: 検査する条件] [message: 失敗時のメッセージ]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[条件が偽なら runtime_error]"
} */
void require(bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "[expect_near: 2つの実数が許容誤差内で等しいかを検査する]",
  "処理": "[1: 差の絶対値が 1e-9 を超えたら例外を送出する]",
  "引数": "[actual: 実際の値] [expected: 期待値] [message: 失敗時のメッセージ]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[差が大きい、または NaN の時は runtime_error]"
} */
void expect_near(double actual, double expected, const std::string& message) {
    require(std::isfinite(actual) && std::abs(actual - expected) <= 1e-9, message);
}

/* {
  "責務": "[expect_throws: 関数が invalid_argument を送出することを検査する]",
  "処理": "[1: 関数を実行し invalid_argument が出なければ例外を送出する]",
  "引数": "[action: 実行する関数] [message: 失敗時のメッセージ]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[送出されなければ runtime_error]"
} */
template <typename Action> void expect_throws(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "[candidate: テスト用の候補手を作る]",
  "処理": "[1: 各フィールドを代入する]",
  "引数": "[board] [replies] [retreat] [realized]: 候補手の各値",
  "戻り値": "[candidate: 候補手]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
CourageCandidate candidate(double board, std::vector<double> replies, bool retreat, double realized) {
    CourageCandidate result;
    result.board_value = board;
    result.replies = std::move(replies);
    result.is_retreat = retreat;
    result.realized_value = realized;
    return result;
}

/* {
  "責務": "[base_params: テスト用の fear_state_v0 の調整値（paranoia は選択時に上書きされる）]",
  "処理": "[1: 破滅閾値 0.5・安全閾値 0.0・panic 閾値 0.5 を入れる]",
  "引数": "[なし]",
  "戻り値": "[params: 調整値]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
FearStateParams base_params() {
    FearStateParams params{};
    params.paranoia = 0.0;
    params.catastrophe_threshold = 0.5;
    params.safe_threshold = 0.0;
    params.panic_threshold = 0.5;
    return params;
}

/* {
  "責務": "[flip_case: 候補 A（強いが怖い応手あり）と B（弱いが安全・退却）の1局面を作る]",
  "処理": "[1: A は board 0.5・応手 {0.6,-0.9}・実現 -0.9 にする] [2: B は board 0.4・応手 {0.1,0.1}・退却・実現 0.3 にする]",
  "引数": "[なし]",
  "戻り値": "[candidate_case: 局面]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
CourageCase flip_case() {
    CourageCase candidate_case;
    candidate_case.candidates = {candidate(0.5, {0.6, -0.9}, false, -0.9), candidate(0.4, {0.1, 0.1}, true, 0.3)};
    return candidate_case;
}

/* {
  "責務": "[benchmark_cases: ベンチマークの検証用の3局面を作る（手計算の期待値はテストで使う）]",
  "処理": "[1: 局面1は flip_case を使う] [2: 局面2は C（board 0.3・応手 {0.2,0.2}・実現 0.6）と D（退却・実現 0.1）で奇襲属性を付ける] [3: 局面3は E（稀な応手・board 0.2・応手 {-0.5,0.5}・実現 -0.2）と F（退却・board 0.1・実現 0.6）を置く]",
  "引数": "[なし]",
  "戻り値": "[cases: 3局面]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
std::vector<CourageCase> benchmark_cases() {
    std::vector<CourageCase> cases;
    cases.push_back(flip_case());

    CourageCase surprise;
    surprise.candidates = {candidate(0.3, {0.2, 0.2}, false, 0.6), candidate(0.2, {0.0, -0.1}, true, 0.1)};
    surprise.tactical_surprise = true;
    cases.push_back(surprise);

    CourageCase rare;
    rare.candidates = {candidate(0.2, {-0.5, 0.5}, false, -0.2), candidate(0.1, {0.3, 0.3}, true, 0.6)};
    rare.rare_response = true;
    cases.push_back(rare);
    return cases;
}

/* {
  "責務": "[lcg_values: 決定的な擬似乱数で [-1,1] の応手評価を並べる（等価性の検査用）]",
  "処理": "[1: 線形合同法で値を作る] [2: 個数だけ [-1,1] の値にする]",
  "引数": "[state: 乱数の状態（更新される）] [count: 個数]",
  "戻り値": "[values: 応手評価の列]",
  "副作用": "[state を更新する]",
  "エラー": "[なし]"
} */
std::vector<double> lcg_values(std::uint64_t& state, std::size_t count) {
    std::vector<double> values;
    for (std::size_t i = 0; i < count; ++i) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        const double unit = static_cast<double>(state >> 11) / static_cast<double>(1ULL << 53);
        values.push_back(2.0 * unit - 1.0);
    }
    return values;
}

/* {
  "責務": "[test_courage_settings: 4設定の強さ・重み・機械名を検証する]",
  "処理": "[1: FEAR_OFF は paranoia 0・weight 0 にする] [2: COWARD は paranoia 1.0・weight 0.5 にする] [3: 機械名が表どおりかを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_courage_settings() {
    const CourageSettings off = courage_settings(CourageVariant::FearOff);
    expect_near(off.paranoia, 0.0, "FEAR_OFF paranoia must be 0");
    expect_near(off.fear_weight, 0.0, "FEAR_OFF weight must be 0");
    expect_near(courage_settings(CourageVariant::Coward).paranoia, 1.0, "COWARD paranoia must be 1.0");
    expect_near(courage_settings(CourageVariant::NormalRisk).paranoia, 0.5, "NORMAL_RISK paranoia must be 0.5");
    expect_near(courage_settings(CourageVariant::ExtremeParanoia).paranoia, 3.0, "EXTREME paranoia must be 3.0");
    require(courage_variant_name(CourageVariant::FearOff) == "FEAR_OFF", "FEAR_OFF name mismatch");
    require(courage_variant_name(CourageVariant::NormalRisk) == "NORMAL_RISK", "NORMAL_RISK name mismatch");
    require(courage_variant_name(CourageVariant::Coward) == "COWARD", "COWARD name mismatch");
    require(courage_variant_name(CourageVariant::ExtremeParanoia) == "EXTREME_PARANOIA", "EXTREME name mismatch");
}

/* {
  "責務": "[test_choice_flips_with_courage: 同一 base で FEAR_OFF は強い手、COWARD は安全な手を選ぶことを検証する]",
  "処理": "[1: FEAR_OFF は A（board 0.5）を選ぶ] [2: COWARD は A の知覚恐れ 1.0 で score 0.0 となり B を選ぶ] [3: NORMAL_RISK（0.5）は B を選ぶ] [4: FEAR_OFF の知覚恐れは 0 である]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_choice_flips_with_courage() {
    const WorstCaseStrategy strategy;
    const auto cases = flip_case();
    const CourageChoice fear_off =
        choose_courage_move(cases, courage_settings(CourageVariant::FearOff), strategy, base_params());
    require(fear_off.index == 0, "FEAR_OFF must choose the stronger candidate A");
    expect_near(fear_off.perceived_fear, 0.0, "FEAR_OFF perceived fear must be 0");
    expect_near(fear_off.objective_risk, 0.75, "A objective risk must be mean - min = 0.75");

    const CourageChoice coward =
        choose_courage_move(cases, courage_settings(CourageVariant::Coward), strategy, base_params());
    require(coward.index == 1, "COWARD must choose the safe retreat B");
    expect_near(coward.score, 0.4, "COWARD score of B must be board 0.4");

    const CourageChoice normal =
        choose_courage_move(cases, courage_settings(CourageVariant::NormalRisk), strategy, base_params());
    require(normal.index == 1, "NORMAL_RISK must choose B as well (A score 0.0625)");

    // 恐れの強さ 0 と FEAR_OFF は同じ選択になる（同一 base の基準）
    const CourageChoice zero = choose_courage_move(cases, CourageSettings{0.0, 0.5}, strategy, base_params());
    require(zero.index == fear_off.index, "paranoia 0 must match FEAR_OFF");

    // 局面の列の選択は入力と同じ順・同じ長さ
    std::vector<CourageCase> list = {cases, cases};
    const auto choices = choose_courage_moves(list, courage_settings(CourageVariant::Coward), strategy, base_params());
    require(choices.size() == 2 && choices[0].index == 1 && choices[1].index == 1, "batch choices must keep order");
}

/* {
  "責務": "[test_courage_tie_keeps_first: 同点の候補は先に出た候補を選ぶことを検証する]",
  "処理": "[1: 同じ board・応手・実現値の候補を2件並べる] [2: FEAR_OFF と COWARD の両方で先頭の index 0 が選ばれることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_courage_tie_keeps_first() {
    const WorstCaseStrategy strategy;
    CourageCase tie;
    tie.candidates = {candidate(0.3, {0.2, 0.2}, false, 0.3), candidate(0.3, {0.2, 0.2}, false, 0.3)};
    const CourageChoice fear_off =
        choose_courage_move(tie, courage_settings(CourageVariant::FearOff), strategy, base_params());
    require(fear_off.index == 0, "FEAR_OFF tie must keep the first candidate");
    const CourageChoice coward =
        choose_courage_move(tie, courage_settings(CourageVariant::Coward), strategy, base_params());
    require(coward.index == 0, "COWARD tie must keep the first candidate");
}

/* {
  "責務": "[test_courage_input_errors: 候補が空・評価が範囲外・設定が不正な入力が invalid_argument になることを検証する]",
  "処理": "[1: 候補が空を拒否する] [2: board_value が範囲外・NaN を拒否する] [3: 応手に NaN があれば拒否する] [4: 負の paranoia・NaN の重みを拒否する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_courage_input_errors() {
    const WorstCaseStrategy strategy;
    const CourageSettings coward = courage_settings(CourageVariant::Coward);
    CourageCase empty;
    expect_throws([&] { (void)choose_courage_move(empty, coward, strategy, base_params()); },
                  "empty candidates must throw");

    CourageCase bad_board;
    bad_board.candidates = {candidate(1.5, {0.1}, false, 0.0)};
    expect_throws([&] { (void)choose_courage_move(bad_board, coward, strategy, base_params()); },
                  "board_value above 1 must throw");

    CourageCase nan_board;
    nan_board.candidates = {candidate(kNaN, {0.1}, false, 0.0)};
    expect_throws([&] { (void)choose_courage_move(nan_board, coward, strategy, base_params()); },
                  "NaN board_value must throw");

    CourageCase nan_reply;
    nan_reply.candidates = {candidate(0.1, {0.1, kNaN}, false, 0.0)};
    expect_throws([&] { (void)choose_courage_move(nan_reply, coward, strategy, base_params()); },
                  "NaN reply must throw");

    const auto cases = flip_case();
    expect_throws([&] { (void)choose_courage_move(cases, CourageSettings{-1.0, 0.5}, strategy, base_params()); },
                  "negative paranoia must throw");
    expect_throws([&] { (void)choose_courage_move(cases, CourageSettings{1.0, kNaN}, strategy, base_params()); },
                  "NaN fear weight must throw");
    expect_throws([&] { (void)choose_courage_move(cases, CourageSettings{kInf, 0.5}, strategy, base_params()); },
                  "infinite paranoia must throw");
}

/* {
  "責務": "[test_pure_reference_values: 各 pure_*_v1 の値と代表の応手を手計算の期待値で検証する]",
  "処理": "[1: 応手 {0.4,-0.2,0.1,-0.6} で各技法の値を求める] [2: 最悪は -0.6・安全割合は 0.5・FearSearch は 3/4 になることを確かめる] [3: 分散の期待値は母分散 0.136875 の平方根とする]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_pure_reference_values() {
    const std::vector<double> replies = {0.4, -0.2, 0.1, -0.6};
    const PureReferenceParams params{1.0, 0.0, 0.5};

    const auto scariest = pure_reference_evaluate(PureReferenceId::ScariestResponse, replies, params);
    expect_near(scariest.value, 0.6, "pure scariest value must be 0.6");
    require(scariest.index == 3, "pure scariest index must be 3");

    expect_near(pure_reference_evaluate(PureReferenceId::FearAmplification, replies, params).value, 0.2,
                "pure fear amplification must be mean deficit 0.2 at paranoia 1");
    expect_near(
        pure_reference_evaluate(PureReferenceId::FearAmplification, replies, PureReferenceParams{2.0, 0.0, 0.5}).value,
        0.4, "pure fear amplification must scale with paranoia");

    const auto escape = pure_reference_evaluate(PureReferenceId::EscapeValue, replies, params);
    expect_near(escape.value, 0.5, "pure escape value must be 2 of 4 safe replies");
    require(escape.index == 0, "pure escape representative must be the best reply");

    expect_near(pure_reference_evaluate(PureReferenceId::UnknownFear, replies, params).value, std::sqrt(0.136875),
                "pure unknown fear must be the population standard deviation");

    const auto search = pure_reference_evaluate(PureReferenceId::FearSearch, replies, params);
    expect_near(search.value, 0.75, "pure fear search must visit 3 of 4 replies to find a safe one");
    require(search.index == 3, "pure fear search must start from the most feared reply");

    expect_near(pure_reference_evaluate(PureReferenceId::CatastropheAversion, replies, params).value, 0.0025,
                "pure catastrophe aversion must be ((0.525 - 0.5) / 0.5)^2");
}

/* {
  "責務": "[test_pure_reference_matches_integrated: 統合版の部品と同じ式になる項目が、参照実装と一致することを決定的な乱数で検証する]",
  "処理": "[1: 乱数で応手列を100件作る] [2: 最悪・危険度・最も怖い応手・UnknownFear・EscapeValue・破滅の値を統合版と比べる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_pure_reference_matches_integrated() {
    const WorstCaseStrategy strategy;
    std::uint64_t state = 12345;
    for (int trial = 0; trial < 100; ++trial) {
        const auto replies = lcg_values(state, 2 + static_cast<std::size_t>(trial % 7));

        const auto scariest_pure = pure_reference_evaluate(PureReferenceId::ScariestResponse, replies, {1.0, 0.0, 0.5});
        std::vector<double> risks;
        for (const double value : replies)
            risks.push_back(-value);
        const auto scariest_integrated = scariest_response(risks);
        require(scariest_integrated.has_value() && scariest_integrated->index == scariest_pure.index,
                "pure scariest index must match scariest_response");

        expect_near(unknown_fear(replies),
                    pure_reference_evaluate(PureReferenceId::UnknownFear, replies, {1.0, 0.0, 0.5}).value,
                    "pure unknown fear must match unknown_fear");
        expect_near(escape_value(replies, 0.0),
                    pure_reference_evaluate(PureReferenceId::EscapeValue, replies, {1.0, 0.0, 0.5}).value,
                    "pure escape value must match escape_value");

        const auto risk = fear_from_risk(replies, strategy, 1.0);
        require(risk.has_value(), "fear_from_risk must return a value");
        expect_near(catastrophe_penalty(risk->objective_risk, 0.5),
                    pure_reference_evaluate(PureReferenceId::CatastropheAversion, replies, {1.0, 0.0, 0.5}).value,
                    "pure catastrophe aversion must match catastrophe_penalty");
    }
}

/* {
  "責務": "[test_pure_reference_manifest: 機械名・技法識別子・版・決定性・入力の不正を検証する]",
  "処理": "[1: 6件の機械名が pure_*_v1 で一意で、往復できることを確かめる] [2: 未知の機械名は nullopt になることを確かめる] [3: 空・NaN・範囲外の調整値は invalid_argument になることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_pure_reference_manifest() {
    const PureReferenceId ids[] = {PureReferenceId::ScariestResponse, PureReferenceId::FearAmplification,
                                   PureReferenceId::EscapeValue,      PureReferenceId::UnknownFear,
                                   PureReferenceId::FearSearch,       PureReferenceId::CatastropheAversion};
    for (const PureReferenceId id : ids) {
        const auto& manifest = pure_reference_manifest(id);
        require(manifest.machine_name.rfind("pure_", 0) == 0, "machine name must start with pure_");
        require(manifest.machine_name.size() > 3 &&
                    manifest.machine_name.substr(manifest.machine_name.size() - 3) == "_v1",
                "machine name must end with _v1");
        require(manifest.implementation_version >= 1 && manifest.deterministic, "manifest version and determinism");
        const auto back = pure_reference_from_machine_name(manifest.machine_name);
        require(back.has_value() && *back == id, "machine name must round trip");
    }
    require(!pure_reference_from_machine_name("pure_unknown_v1").has_value(), "unknown machine name must be nullopt");

    const std::vector<double> replies = {0.1};
    expect_throws(
        [&] { (void)pure_reference_evaluate(PureReferenceId::UnknownFear, std::vector<double>{}, {1.0, 0.0, 0.5}); },
        "empty replies must throw");
    expect_throws(
        [&] {
            (void)pure_reference_evaluate(PureReferenceId::UnknownFear, std::vector<double>{kNaN}, {1.0, 0.0, 0.5});
        },
        "NaN reply must throw");
    expect_throws([&] { (void)pure_reference_evaluate(PureReferenceId::EscapeValue, replies, {1.0, 2.0, 0.5}); },
                  "safe_threshold above 1 must throw");
    expect_throws(
        [&] { (void)pure_reference_evaluate(PureReferenceId::CatastropheAversion, replies, {1.0, 0.0, 1.0}); },
        "catastrophe_threshold 1.0 must throw");
    expect_throws([&] { (void)pure_reference_evaluate(PureReferenceId::FearAmplification, replies, {-1.0, 0.0, 0.5}); },
                  "negative paranoia must throw");
}

/* {
  "責務": "[test_summarize_metrics: ベンチマークの集計を手計算の期待値で検証する（FEAR_OFF と COWARD の差）]",
  "処理": "[1: FEAR_OFF の選択で生存率 2/3・破滅率 1/3・勝機の取りこぼし 1/2・恐れ 0 を確かめる] [2: COWARD の選択で生存率 1・逃げ成功 1・不要な退却 0・一致率 1/3 を確かめる] [3: 入力の不備を拒否する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_summarize_metrics() {
    const WorstCaseStrategy strategy;
    const auto cases = benchmark_cases();
    const BenchmarkParams params{};
    const auto off_choices =
        choose_courage_moves(cases, courage_settings(CourageVariant::FearOff), strategy, base_params());
    const VariantMetrics off = summarize_choices("FEAR_OFF", cases, off_choices, params);
    expect_near(off.survival_rate, 2.0 / 3.0, "FEAR_OFF survival must be 2/3");
    expect_near(off.catastrophic_loss_rate, 1.0 / 3.0, "FEAR_OFF catastrophic rate must be 1/3");
    expect_near(off.missed_win_rate, 0.5, "FEAR_OFF missed win rate must be 1/2");
    expect_near(off.mean_perceived_fear, 0.0, "FEAR_OFF perceived fear must be 0");
    expect_near(off.overestimation, -(0.75 + 0.0 + 0.5) / 3.0, "overestimation must be perceived - objective");
    expect_near(off.rare_response_survival_rate, 1.0, "rare survival must be 1 for the rare case");
    expect_near(off.tactical_surprise_survival_rate, 1.0, "surprise survival must be 1 for the surprise case");

    const auto coward_choices =
        choose_courage_moves(cases, courage_settings(CourageVariant::Coward), strategy, base_params());
    const VariantMetrics coward = summarize_choices("COWARD", cases, coward_choices, params);
    expect_near(coward.survival_rate, 1.0, "COWARD survival must be 1");
    expect_near(coward.escape_success_rate, 1.0, "COWARD escape success must be 1");
    require(coward.retreat_count == 2, "COWARD must retreat in 2 cases");
    expect_near(coward.unnecessary_retreat_rate, 0.0, "COWARD unnecessary retreat must be 0 (staying was not safe)");
    expect_near(coward.missed_win_rate, 0.0, "COWARD missed win rate must be 0");

    // 同じ base での一致率と、FEAR_OFF の選択の列
    std::size_t agree = 0;
    for (std::size_t k = 0; k < cases.size(); ++k) {
        if (off_choices[k].index == coward_choices[k].index)
            ++agree;
    }
    expect_near(static_cast<double>(agree) / 3.0, 1.0 / 3.0, "agreement must be 1/3");

    // 入力の不備は拒否する
    expect_throws(
        [&] { (void)summarize_choices("X", std::span<const CourageCase>{}, std::span<const CourageChoice>{}, params); },
        "empty cases must throw");
    expect_throws(
        [&] { (void)summarize_choices("X", cases, std::span<const CourageChoice>(off_choices).first(1), params); },
        "length mismatch must throw");
    std::vector<CourageChoice> bad_choices = off_choices;
    bad_choices[0].index = 5;
    expect_throws([&] { (void)summarize_choices("X", cases, bad_choices, params); }, "out of range index must throw");
    std::vector<CourageCase> bad_realized = cases;
    bad_realized[0].candidates[0].realized_value = kInf;
    expect_throws([&] { (void)summarize_choices("X", bad_realized, off_choices, params); },
                  "infinite realized value must throw");
}

/* {
  "責務": "[test_benchmark_report: 4設定・比較・強さの曲線・JSON 出力を検証する]",
  "処理": "[1: 4設定の順と件数を確かめる] [2: FEAR_OFF 以外の比較が3件あることを確かめる] [3: 強さ 0 の曲線点が FEAR_OFF と同じ生存率になることを確かめる] [4: JSON が1行の閉じたオブジェクトで主要キーを含むことを確かめる] [5: 空の局面は拒否する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待と違えば runtime_error]"
} */
void test_benchmark_report() {
    const WorstCaseStrategy strategy;
    const auto cases = benchmark_cases();
    const std::vector<double> curve = {0.0, 1.0};
    const BenchmarkReport report = run_fear_benchmark(cases, strategy, base_params(), BenchmarkParams{}, curve);

    require(report.variants.size() == 4, "report must have 4 variants");
    require(report.variants[0].name == "FEAR_OFF" && report.variants[3].name == "EXTREME_PARANOIA",
            "variant order must match the design");
    require(report.comparisons.size() == 3, "report must compare 3 variants with FEAR_OFF");
    require(report.paranoia_curve.size() == 2, "curve must have one point per paranoia");
    expect_near(report.paranoia_curve[0].metrics.survival_rate, report.variants[0].survival_rate,
                "paranoia 0 must match FEAR_OFF survival");
    expect_near(report.comparisons[1].survival_rate_delta,
                report.variants[2].survival_rate - report.variants[0].survival_rate,
                "comparison delta must be a difference");

    const std::string json = benchmark_report_json(report);
    require(json.size() > 2 && json.front() == '{' && json.back() == '}', "json must be one closed object");
    require(json.find('\n') == std::string::npos, "json must be one line");
    require(json.find("\"name\":\"FEAR_OFF\"") != std::string::npos, "json must include FEAR_OFF");
    require(json.find("\"paranoia_curve\":[") != std::string::npos, "json must include the curve");
    require(json.find("\"unnecessary_retreat_rate\":") != std::string::npos,
            "json must include unnecessary retreat rate");

    expect_throws(
        [&] {
            (void)run_fear_benchmark(std::span<const CourageCase>{}, strategy, base_params(), BenchmarkParams{}, curve);
        },
        "empty benchmark cases must throw");
    expect_throws(
        [&] { (void)run_fear_benchmark(cases, strategy, base_params(), BenchmarkParams{2.0, 0.0, 0.5}, curve); },
        "catastrophe_loss out of range must throw");
    const std::vector<double> bad_curve = {-1.0};
    expect_throws([&] { (void)run_fear_benchmark(cases, strategy, base_params(), BenchmarkParams{}, bad_curve); },
                  "negative paranoia in the curve must throw");
}

} // namespace

int main() {
    try {
        test_courage_settings();
        test_choice_flips_with_courage();
        test_courage_tie_keeps_first();
        test_courage_input_errors();
        test_pure_reference_values();
        test_pure_reference_matches_integrated();
        test_pure_reference_manifest();
        test_summarize_metrics();
        test_benchmark_report();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
