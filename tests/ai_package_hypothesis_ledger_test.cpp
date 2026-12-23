#include "kadoka/ai_package/hypothesis_ledger.hpp"

#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi::ai_package;

namespace {

/*
{
  "責務": {"check": "Release buildでも検証を省略せず失敗を報告する"},
  "引数": {"condition": "検証結果"},
  "エラー": "falseならstd::runtime_error"
}
*/
void check(bool condition) {
    if (!condition) {
        throw std::runtime_error("hypothesis-ledger check failed");
    }
}

/*
{
  "責務": {"near": "浮動小数の値が許容差の内側で一致するかを確かめる"},
  "引数": {"lhs": "比較する値", "rhs": "期待値"},
  "戻り値": {"equal": "差が1e-9以下ならtrue"}
}
*/
bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) <= 1e-9;
}

/*
{
  "責務": {"assert_error": "指定の失敗種別で拒否されることを確認する"},
  "引数": {"expected": "期待する失敗種別", "callback": "不正入力を実行する関数"},
  "エラー": "拒否されない、または種別が違えばstd::runtime_error"
}
*/
template <class Callback> void assert_error(HypothesisErrorCode expected, Callback&& callback) {
    bool rejected = false;
    try {
        callback();
    } catch (const HypothesisError& error) {
        rejected = error.code() == expected;
    }
    check(rejected);
}

/*
{
  "責務": {"make_prediction": "検査名と期待観測つきの予測を1件作る"},
  "引数": {"test": "検査名"},
  "戻り値": {"prediction": "予測"}
}
*/
Prediction make_prediction(const std::string& test) {
    return Prediction{test, "反例が出ない"};
}

/*
{
  "責務": {"make_input": "既定の検査つきの新規主張を作る"},
  "引数": {"claim": "主張の文", "scope": "範囲"},
  "戻り値": {"input": "登録の入力"}
}
*/
NewHypothesis make_input(const std::string& claim, const std::string& scope) {
    NewHypothesis input;
    input.type = HypothesisType::Strategic;
    input.claim = claim;
    input.scope = scope;
    input.predictions = {make_prediction("玉の退路を封じる手を比べる")};
    input.created_at_ply = 12;
    return input;
}

/*
{
  "責務": {"evidence": "支持または反証の証拠を1件作る"},
  "引数": {"direction": "方向", "strength": "強さ", "group": "独立グループ"},
  "戻り値": {"item": "証拠"}
}
*/
Evidence evidence(EvidenceDirection direction, double strength, const std::string& group) {
    return Evidence{direction, strength, "探索の枝 " + group, group};
}

/*
{
  "責務": {"test_split_budget": "配分の比率・合計・端数の配り方を検査する"},
  "エラー": "検査に失敗すればstd::runtime_error"
}
*/
void test_split_budget() {
    const BudgetSplit full = split_budget(100);
    check(full.generation == 15 && full.support == 20 && full.falsification == 35 && full.alternatives == 10 &&
          full.synthesis == 20);

    const BudgetSplit none = split_budget(0);
    check(none.generation + none.support + none.falsification + none.alternatives + none.synthesis == 0);

    /* 3は最大剰余法で配る。剰余が大きい支持と統合へ1ずつ配られる。 */
    const BudgetSplit small = split_budget(3);
    check(small.generation == 0 && small.support == 1 && small.falsification == 1 && small.alternatives == 0 &&
          small.synthesis == 1);

    const std::uint64_t total = std::numeric_limits<std::uint64_t>::max();
    const BudgetSplit big = split_budget(total);
    check(big.generation + big.support + big.falsification + big.alternatives + big.synthesis == total);
}

/*
{
  "責務": {"test_falsification_value": "反証検査の価値の式と拒否を検査する"},
  "エラー": "検査に失敗すればstd::runtime_error"
}
*/
void test_falsification_value() {
    check(near(falsification_value(0.5, 2.0, 0.8, 4.0), 0.2));
    assert_error(HypothesisErrorCode::NonPositiveCost,
                 [] { static_cast<void>(falsification_value(0.5, 1.0, 0.5, 0.0)); });
    assert_error(HypothesisErrorCode::NonFiniteValue, [] {
        static_cast<void>(falsification_value(std::numeric_limits<double>::quiet_NaN(), 1.0, 0.5, 1.0));
    });
    assert_error(HypothesisErrorCode::OutOfRange, [] { static_cast<void>(falsification_value(1.5, 1.0, 0.5, 1.0)); });
    assert_error(HypothesisErrorCode::OutOfRange, [] { static_cast<void>(falsification_value(0.5, -1.0, 0.5, 1.0)); });
}

/*
{
  "責務": {"test_propose_rules": "登録の検査・重複の統合・予算超過のDORMANTを確かめる"},
  "エラー": "検査に失敗すればstd::runtime_error"
}
*/
void test_propose_rules() {
    HypothesisLedger ledger(2);

    assert_error(HypothesisErrorCode::EmptyClaim, [&ledger] { ledger.propose(make_input("", "中盤")); });
    assert_error(HypothesisErrorCode::EmptyScope, [&ledger] { ledger.propose(make_input("攻めが本線", "")); });
    check(ledger.size() == 0);

    NewHypothesis no_prediction = make_input("攻めが本線", "中盤");
    no_prediction.predictions.clear();
    assert_error(HypothesisErrorCode::MissingPrediction, [&ledger, &no_prediction] { ledger.propose(no_prediction); });

    NewHypothesis blank_prediction = make_input("攻めが本線", "中盤");
    blank_prediction.predictions = {Prediction{"", "観測"}};
    assert_error(HypothesisErrorCode::EmptyPredictionText,
                 [&ledger, &blank_prediction] { ledger.propose(blank_prediction); });

    NewHypothesis bad_prior = make_input("攻めが本線", "中盤");
    bad_prior.prior = 1.5;
    assert_error(HypothesisErrorCode::OutOfRange, [&ledger, &bad_prior] { ledger.propose(bad_prior); });
    check(ledger.size() == 0);

    const ProposeResult first = ledger.propose(make_input("攻めが本線", "中盤"));
    check(first.kind == ProposeKind::Created && first.id == 1);
    check(ledger.get(1).status == HypothesisStatus::Proposed);
    check(near(ledger.get(1).confidence, kDefaultPrior));

    const ProposeResult duplicate = ledger.propose(make_input("攻めが本線", "中盤"));
    check(duplicate.kind == ProposeKind::Duplicate && duplicate.id == 1);
    check(ledger.size() == 1);

    ledger.propose(make_input("交換して終盤へ", "中盤"));
    const ProposeResult overflow = ledger.propose(make_input("相手は攻めを狙う", "中盤"));
    check(overflow.kind == ProposeKind::Created && overflow.id == 3);
    check(ledger.get(3).status == HypothesisStatus::Dormant);
    check(ledger.ranked_active().size() == 2);
}

/*
{
  "責務": {"test_evidence_correlation": "同じ群の証拠は減衰し、独立な証拠は減衰しないことを検査する"},
  "エラー": "検査に失敗すればstd::runtime_error"
}
*/
void test_evidence_correlation() {
    HypothesisLedger same_group(4);
    const std::uint64_t same = same_group.propose(make_input("攻めが本線", "中盤")).id;
    same_group.add_evidence(same, evidence(EvidenceDirection::Support, 1.0, "PV-A"));
    same_group.add_evidence(same, evidence(EvidenceDirection::Support, 1.0, "PV-A"));
    /* 1.0 + 0.5 * 1.0 = 1.5。事前信念0.5と合わせて (0.5 + 1.5) / (1 + 1.5) = 0.8。 */
    check(near(same_group.get(same).confidence, 0.8));

    HypothesisLedger separate(4);
    const std::uint64_t indep = separate.propose(make_input("攻めが本線", "中盤")).id;
    separate.add_evidence(indep, evidence(EvidenceDirection::Support, 1.0, "PV-A"));
    separate.add_evidence(indep, evidence(EvidenceDirection::Support, 1.0, "PV-B"));
    /* 独立な証拠は合計2になり、(0.5 + 2) / (1 + 2) で0.8を超える。 */
    check(separate.get(indep).confidence > same_group.get(same).confidence);
    check(near(separate.get(indep).confidence, 2.5 / 3.0));
}

/*
{
  "責務": {"test_status_transitions": "信念に応じた SUPPORTED・WEAKENED・ACTIVE の遷移を検査する"},
  "エラー": "検査に失敗すればstd::runtime_error"
}
*/
void test_status_transitions() {
    HypothesisLedger ledger(4);
    const std::uint64_t weak = ledger.propose(make_input("攻めが本線", "中盤")).id;
    ledger.add_evidence(weak, evidence(EvidenceDirection::Refute, 1.0, "PV-A"));
    /* 反証1.0のみなら 0.5 / 2 = 0.25 で WEAKENED。 */
    check(ledger.get(weak).status == HypothesisStatus::Weakened);

    const std::uint64_t strong = ledger.propose(make_input("交換して終盤へ", "中盤")).id;
    ledger.add_evidence(strong, evidence(EvidenceDirection::Support, 1.0, "PV-A"));
    ledger.add_evidence(strong, evidence(EvidenceDirection::Support, 1.0, "PV-B"));
    /* 支持が独立に2件なら 2.5 / 3 で SUPPORTED。確定ではなく、反証があれば下がり得る。 */
    check(ledger.get(strong).status == HypothesisStatus::Supported);

    const std::uint64_t middle = ledger.propose(make_input("相手は攻めを狙う", "中盤")).id;
    ledger.add_evidence(middle, evidence(EvidenceDirection::Support, 0.5, "PV-A"));
    /* (0.5 + 0.5) / (1 + 0.5) は約0.667 で ACTIVE。 */
    check(ledger.get(middle).status == HypothesisStatus::Active);

    const std::vector<std::uint64_t> ranked = ledger.ranked_active();
    check(ranked.size() == 3 && ranked[0] == strong);
}

/*
{
  "責務": {"test_falsification_record": "反証の記録・再提案の防止・反証後の証拠追加の拒否を検査する"},
  "エラー": "検査に失敗すればstd::runtime_error"
}
*/
void test_falsification_record() {
    HypothesisLedger ledger(4);
    const std::uint64_t id = ledger.propose(make_input("攻めが本線", "中盤")).id;

    assert_error(HypothesisErrorCode::InvalidFalsification,
                 [&ledger, id] { ledger.falsify(id, Falsification{5, 6, "玉が詰まない", std::nullopt}); });
    assert_error(HypothesisErrorCode::InvalidFalsification,
                 [&ledger, id] { ledger.falsify(id, Falsification{0, 6, "", std::nullopt}); });
    assert_error(HypothesisErrorCode::InvalidFalsification,
                 [&ledger, id] { ledger.falsify(id, Falsification{0, 6, "玉が詰まない", id}); });
    assert_error(HypothesisErrorCode::InvalidFalsification,
                 [&ledger, id] { ledger.falsify(id, Falsification{0, 6, "玉が詰まない", 999}); });
    check(ledger.get(id).status == HypothesisStatus::Proposed);

    ledger.falsify(id, Falsification{0, 6, "玉が詰まない", std::nullopt});
    const Hypothesis& falsified = ledger.get(id);
    check(falsified.status == HypothesisStatus::Falsified);
    check(falsified.falsification.has_value() && falsified.falsification->search_depth == 6);
    check(ledger.size() == 1);

    assert_error(HypothesisErrorCode::InvalidState,
                 [&ledger, id] { ledger.add_evidence(id, evidence(EvidenceDirection::Support, 1.0, "PV-A")); });
    assert_error(HypothesisErrorCode::InvalidState,
                 [&ledger, id] { ledger.falsify(id, Falsification{0, 6, "玉が詰まない", std::nullopt}); });

    /* 反証済みの同一主張は、再提案として拒否し、同じ記録を返す。 */
    const ProposeResult recalled = ledger.propose(make_input("攻めが本線", "中盤"));
    check(recalled.kind == ProposeKind::RecalledFalsified && recalled.id == id);
    check(ledger.size() == 1);
    check(ledger.find_falsified(HypothesisType::Strategic, "攻めが本線", "中盤") == id);
    check(!ledger.find_falsified(HypothesisType::Tactical, "攻めが本線", "中盤").has_value());
}

/*
{
  "責務": {"test_revision_lineage": "改訂で条件を狭め、系譜と親の状態を残すことを検査する"},
  "エラー": "検査に失敗すればstd::runtime_error"
}
*/
void test_revision_lineage() {
    HypothesisLedger ledger(4);
    const std::uint64_t parent = ledger.propose(make_input("角交換なら有利", "全局")).id;
    ledger.add_evidence(parent, evidence(EvidenceDirection::Support, 1.0, "PV-A"));
    const double parent_confidence = ledger.get(parent).confidence;

    assert_error(HypothesisErrorCode::NoChangeInRevision, [&ledger, parent] {
        ledger.revise(parent, "角交換なら有利", "全局", {make_prediction("角交換の枝")}, 20);
    });

    const std::vector<Prediction> predictions = {make_prediction("玉の危険度を比べる")};
    const std::uint64_t child = ledger.revise(parent, "角交換なら有利", "玉の危険度が閾値未満", predictions, 20);
    check(ledger.get(parent).status == HypothesisStatus::Revised);
    const Hypothesis& revised = ledger.get(child);
    check(revised.parent_id.has_value() && *revised.parent_id == parent);
    check(revised.revision_generation == 1);
    check(revised.created_at_ply == 20);
    check(revised.status == HypothesisStatus::Proposed);
    check(near(revised.prior, parent_confidence));

    assert_error(HypothesisErrorCode::InvalidState,
                 [&ledger, parent] { ledger.revise(parent, "別の主張", "全局", {make_prediction("検査")}, 21); });
    assert_error(HypothesisErrorCode::UnknownHypothesis, [&ledger] { static_cast<void>(ledger.get(999)); });
}

/*
{
  "責務": {"test_leading_and_ranking": "最有力の選択が信念・id・反証の除外に従うことを検査する"},
  "エラー": "検査に失敗すればstd::runtime_error"
}
*/
void test_leading_and_ranking() {
    HypothesisLedger empty(2);
    check(!empty.leading().has_value());

    HypothesisLedger ledger(4);
    const std::uint64_t first = ledger.propose(make_input("攻めが本線", "中盤")).id;
    const std::uint64_t second = ledger.propose(make_input("交換して終盤へ", "中盤")).id;
    /* 信念が同じなら id の小さい方が先に並ぶ。 */
    check(ledger.ranked_active() == (std::vector<std::uint64_t>{first, second}));
    check(ledger.leading() == first);

    ledger.add_evidence(second, evidence(EvidenceDirection::Support, 1.0, "PV-A"));
    check(ledger.leading() == second);

    ledger.falsify(second, Falsification{0, 4, "交換後に負ける", std::nullopt});
    check(ledger.leading() == first);
}

/*
{
  "責務": {"test_to_string_names": "列挙値の英字名が安定していることを検査する"},
  "エラー": "検査に失敗すればstd::runtime_error"
}
*/
void test_to_string_names() {
    check(to_string(HypothesisType::OpponentIntent) == "opponent_intent");
    check(to_string(HypothesisStatus::Dormant) == "dormant");
    check(to_string(HypothesisStatus::Falsified) == "falsified");
}

} /* namespace */

int main() {
    test_split_budget();
    test_falsification_value();
    test_propose_rules();
    test_evidence_correlation();
    test_status_transitions();
    test_falsification_record();
    test_revision_lineage();
    test_leading_and_ranking();
    test_to_string_names();
    return 0;
}
