#include "kadoka/melancholy/contradiction.hpp"
#include "kadoka/melancholy/decision.hpp"
#include "kadoka/melancholy/evidence.hpp"
#include "kadoka/melancholy/hypothesis.hpp"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::melancholy;

/*
{
  "責務": { "expect": "失敗した契約検証を例外としてテスト失敗へ変換する" },
  "引数": { "condition": "成立を期待する条件", "message": "失敗理由" },
  "エラー": { "std::runtime_error": "条件が偽の時" }
}
*/
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "make_hypothesis": "必須項目を満たす仮説（#418）の雛形を作る" },
  "引数": { "claim": "主張", "scope": "適用範囲" },
  "戻り値": { "hypothesis": "予測1つ・反証条件1つを持つ仮説（#418）" }
}
*/
Hypothesis make_hypothesis(const std::string& claim, const std::string& scope) {
    Hypothesis h;
    h.type = HypothesisType::Strategic;
    h.claim = claim;
    h.scope = scope;
    h.predictions.push_back(Prediction{"p1", "相手の攻めの価値が下がる", "交換の枝を比較する", false, false});
    h.falsifiers.push_back("交換後も攻めの価値が落ちない");
    return h;
}

/*
{
  "責務": { "test_validation": "必須項目（予測・反証条件・主張・範囲・開区間の確率）の検査を確かめる" }
}
*/
void test_validation() {
    expect(validate(make_hypothesis("角が優勢の原因", "中盤")) == ValidationError::None,
           "正しい仮説（#418）が通らない");

    Hypothesis no_prediction = make_hypothesis("a", "b");
    no_prediction.predictions.clear();
    expect(validate(no_prediction) == ValidationError::NoPrediction, "予測の無い仮説（#418）が通ってしまう");

    Hypothesis no_falsifier = make_hypothesis("a", "b");
    no_falsifier.falsifiers.clear();
    expect(validate(no_falsifier) == ValidationError::NoFalsifier, "反証条件の無い仮説（#418）が通ってしまう");

    Hypothesis empty_claim = make_hypothesis("", "b");
    expect(validate(empty_claim) == ValidationError::EmptyClaim, "主張が空でも通ってしまう");

    Hypothesis bad_confidence = make_hypothesis("a", "b");
    bad_confidence.confidence = 1.0;
    expect(validate(bad_confidence) == ValidationError::ProbabilityOutOfRange, "信念1.0が通ってしまう");
}

/*
{
  "責務": { "test_set_capacity_and_dedupe": "容量 K・重複・反証済みの再提案拒否を確かめる" }
}
*/
void test_set_capacity_and_dedupe() {
    bool threw = false;
    try {
        HypothesisSet too_big(HypothesisSet::kMaxCapacity + 1);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "容量の上限を超えても例外にならない");

    HypothesisSet set(2);
    const AddOutcome first = set.add(make_hypothesis("A", "中盤"));
    expect(first.result == AddResult::Added && first.id != 0, "最初の仮説（#418）が追加されない");
    expect(set.add(make_hypothesis("A", "中盤")).result == AddResult::DuplicateActive, "生存中の重複が拒否されない");

    const AddOutcome second = set.add(make_hypothesis("B", "中盤"));
    expect(second.result == AddResult::Added, "2件目が追加されない");
    expect(set.add(make_hypothesis("C", "中盤")).result == AddResult::BudgetFull, "容量超過が拒否されない");

    expect(set.mark_falsified(first.id, "p1"), "反証が記録されない");
    expect(set.live_count() == 1, "反証後に容量が解放されない");
    expect(set.add(make_hypothesis("A", "中盤")).result == AddResult::RefusedFalsified,
           "反証済みの主張の再提案が拒否されない（HypothesisAmnesia）");
    expect(set.find(first.id) != nullptr && set.find(first.id)->status == HypothesisStatus::Falsified,
           "反証された仮説（#418）が系譜として残らない");
}

/*
{
  "責務": { "test_revision_lineage": "反証後に条件を狭めた後継へ改訂し、系譜を残すことを確かめる" }
}
*/
void test_revision_lineage() {
    HypothesisSet set(4);
    const AddOutcome parent = set.add(make_hypothesis("角交換は有利", "全局面"));
    expect(parent.result == AddResult::Added, "親が追加されない");
    expect(set.mark_falsified(parent.id, "p1"), "親が反証されない");

    Hypothesis narrowed = make_hypothesis("角交換は有利", "玉の危険が閾値未満の時");
    const AddOutcome child = set.revise(parent.id, narrowed);
    expect(child.result == AddResult::Added, "改訂が追加されない");
    const Hypothesis* child_ptr = set.find(child.id);
    expect(child_ptr != nullptr, "子が見つからない");
    expect(child_ptr->parent.has_value() && *child_ptr->parent == parent.id, "改訂元の系譜が残らない");
    expect(child_ptr->revision_generation == 1, "改訂の世代が1にならない");
    expect(child_ptr->status == HypothesisStatus::Active, "子が Active で始まらない");
    const Hypothesis* parent_ptr = set.find(parent.id);
    expect(parent_ptr != nullptr && parent_ptr->status == HypothesisStatus::Revised,
           "改訂された親が Revised にならない");
    expect(parent_ptr->predictions.front().failed, "親の反例の記録（予測の failed）が消える");

    expect(set.revise(999, narrowed).result == AddResult::Invalid, "存在しない親の改訂が通る");
}

/*
{
  "責務": { "test_falsification_budget": "最有力仮説（#418）へ反証予算を多く配分し、合計を保つことを確かめる" }
}
*/
void test_falsification_budget() {
    HypothesisSet set(4);
    const AddOutcome a = set.add(make_hypothesis("A", "中盤"));
    const AddOutcome b = set.add(make_hypothesis("B", "中盤"));
    const AddOutcome c = set.add(make_hypothesis("C", "中盤"));
    expect(set.set_confidence(a.id, 0.5) && set.set_confidence(b.id, 0.9) && set.set_confidence(c.id, 0.2),
           "信念の設定に失敗する");

    const std::vector<FalsificationQuota> quotas = allocate_falsification_budget(set, 10, FalsificationConfig{});
    expect(quotas.size() == 3, "割り当ての件数が生存仮説（#418）数と一致しない");
    std::size_t sum = 0;
    for (const FalsificationQuota& q : quotas) {
        sum += q.tests;
    }
    expect(sum == 10, "反証予算の合計が total_tests と一致しない");
    expect(quotas[1].tests > quotas[0].tests && quotas[1].tests > quotas[2].tests,
           "最有力仮説（#418）へ予算が優先配分されない");

    const std::vector<FalsificationQuota> again = allocate_falsification_budget(set, 10, FalsificationConfig{});
    for (std::size_t i = 0; i < quotas.size(); ++i) {
        expect(quotas[i].tests == again[i].tests, "同じ入力で配分が変わる（決定性）");
    }

    bool threw = false;
    try {
        static_cast<void>(allocate_falsification_budget(set, 10, FalsificationConfig{0.5}));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "leader_weight が1未満でも例外にならない");

    HypothesisSet empty(4);
    expect(allocate_falsification_budget(empty, 10, FalsificationConfig{}).empty(), "空の集合で配分が空にならない");
}

/*
{
  "責務": { "test_hypothesis_debt": "未検査の予測を持つ生存仮説（#418）の数を数えることを確かめる" }
}
*/
void test_hypothesis_debt() {
    HypothesisSet set(4);
    const AddOutcome a = set.add(make_hypothesis("A", "中盤"));
    expect(set.add(make_hypothesis("B", "中盤")).result == AddResult::Added, "B が追加されない");
    expect(hypothesis_debt(set) == 2, "未検査の仮説（#418）数が数えられない");
    expect(set.mark_prediction_tested(a.id, "p1"), "予測の検査記録に失敗する");
    expect(hypothesis_debt(set) == 1, "検査済みの予測が負債に残る");
}

/*
{
  "責務": { "test_confidence_and_correlation": "証拠の相関を減衰させ、同じ根拠の証拠を数だけ掛けないことを確かめる" }
}
*/
void test_confidence_and_correlation() {
    const LedgerConfig config{};
    const double no_evidence = update_confidence(0.5, std::vector<Evidence>{}, config);
    expect(no_evidence > 0.499 && no_evidence < 0.501, "証拠が無い時に事前の信念から変わる");

    std::vector<Evidence> correlated;
    std::vector<Evidence> independent;
    for (int i = 0; i < 10; ++i) {
        Evidence same{};
        same.hypothesis_id = 1;
        same.direction = EvidenceDirection::Support;
        same.strength = 0.8;
        same.independence_group = "PV-1";
        correlated.push_back(same);

        Evidence separate = same;
        separate.independence_group = "PV-" + std::to_string(i);
        independent.push_back(separate);
    }
    const double correlated_confidence = update_confidence(0.5, correlated, config);
    const double independent_confidence = update_confidence(0.5, independent, config);
    expect(correlated_confidence < independent_confidence,
           "同じ根拠の証拠が独立な証拠と同じだけ信念を上げてしまう（EvidenceCorrelationPenalty）");
    expect(correlated_confidence <= config.max_confidence, "信念が上限を超える");

    std::vector<Evidence> refute{};
    Evidence counter{};
    counter.hypothesis_id = 1;
    counter.direction = EvidenceDirection::Refute;
    counter.strength = 0.9;
    counter.independence_group = "PV-x";
    refute.push_back(counter);
    expect(update_confidence(0.5, refute, config) < 0.5, "反例が信念を下げない");

    bool threw = false;
    try {
        static_cast<void>(update_confidence(1.0, refute, config));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "事前の信念が1.0でも例外にならない");
}

/*
{
  "責務": { "test_evidence_ledger": "反例を消さずに仮説（#418）ごとに保持することを確かめる" }
}
*/
void test_evidence_ledger() {
    EvidenceLedger ledger;
    Evidence support{};
    support.hypothesis_id = 7;
    support.strength = 0.4;
    support.independence_group = "g";
    ledger.add(support);

    Evidence refute = support;
    refute.direction = EvidenceDirection::Refute;
    refute.prediction_id = "p1";
    refute.reason = "交換後も攻めが残った";
    ledger.add(refute);

    expect(ledger.for_hypothesis(7).size() == 2, "仮説（#418）ごとの証拠が保持されない");
    expect(ledger.counterexamples(7) == 1, "反例の数が数えられない");
    expect(ledger.for_hypothesis(8).empty(), "別の仮説（#418）の証拠が混ざる");
}

/*
{
  "責務": { "test_decision_synthesis": "DecisionScore の合成・反証済み前提の減点・同点の決定性・空の候補を確かめる" }
}
*/
void test_decision_synthesis() {
    const DecisionWeights weights{};
    std::vector<CandidateEvaluation> none;
    expect(!synthesize_decision(none, weights).has_value(), "候補が無いのに決定が出る");

    CandidateEvaluation strong{"攻める", 1.0, 0.0, 0.2, 0, 0.0};
    CandidateEvaluation supported{"受ける", 0.8, 1.0, 0.9, 0, 0.0};
    CandidateEvaluation assumes_falsified{"反証済みに依存", 1.2, 0.0, 0.1, 2, 0.0};
    std::vector<CandidateEvaluation> candidates{strong, supported, assumes_falsified};
    const std::optional<DecisionOutcome> chosen = synthesize_decision(candidates, weights);
    expect(chosen.has_value() && chosen->index == 1, "支持と頑健性を合算した手が選ばれない");
    expect(decision_score(assumes_falsified, weights) < decision_score(strong, weights),
           "反証済みの前提に減点がかからない");

    std::vector<CandidateEvaluation> tied{strong, strong};
    const std::optional<DecisionOutcome> tie = synthesize_decision(tied, weights);
    expect(tie.has_value() && tie->index == 0, "同点の時に添字の小さい方が選ばれない");

    CandidateEvaluation bad = strong;
    bad.robustness = 1.5;
    bool threw = false;
    try {
        static_cast<void>(decision_score(bad, weights));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "robustness が範囲外でも例外にならない");
}

/*
{
  "責務": { "test_contradiction_and_diversity": "矛盾辺の登録拒否、両方が高信念の矛盾の検出（矛盾仮説の fixture）、競合仮説の多様性の検査を確かめる（#418）" }
}
*/
void test_contradiction_and_diversity() {
    HypothesisSet set(4);
    const std::uint32_t attack = set.add(make_hypothesis("攻めるべき", "中盤")).id;
    const std::uint32_t defend = set.add(make_hypothesis("受けるべき", "中盤")).id;
    Hypothesis intent = make_hypothesis("相手は玉を攻めている", "中盤");
    intent.type = HypothesisType::OpponentIntent;
    static_cast<void>(set.add(intent));

    ContradictionMap map;
    expect(!map.add(set, attack, attack, 0.5), "自己矛盾の辺が登録される");
    expect(!map.add(set, attack, 999, 0.5), "存在しない端点の辺が登録される");
    expect(!map.add(set, attack, defend, 0.0), "強さ 0 の辺が登録される");
    expect(!map.add(set, attack, defend, 1.5), "強さ 1 を超える辺が登録される");
    expect(map.add(set, attack, defend, 0.8), "正しい矛盾辺が登録されない");
    expect(!map.add(set, defend, attack, 0.8), "無向の同じ組が二度登録される");
    expect(map.edges().size() == 1, "矛盾辺の件数が一致しない");

    // 既定の信念は 0.5 なので、閾値 0.5 では両方が閾値以上として報告される（閾値の境界は以上）。
    expect(find_high_tension(set, map, 0.5).size() == 1, "両方が閾値以上の矛盾が報告されない");
    expect(find_high_tension(set, map, 0.6).empty(), "閾値に届かない矛盾が報告される");

    expect(set.set_confidence(attack, 0.9), "信念の更新が失敗する");
    expect(find_high_tension(set, map, 0.6).empty(), "片方だけ高い矛盾が報告される");
    expect(set.set_confidence(defend, 0.7), "信念の更新が失敗する");
    const std::vector<TensionReport> tension = find_high_tension(set, map, 0.6);
    expect(tension.size() == 1 && tension[0].joint_confidence == 0.7,
           "両方が高い矛盾の報告と小さい方の信念が一致しない");

    expect(set.mark_falsified(defend, "p1"), "反証が記録されない");
    expect(find_high_tension(set, map, 0.6).empty(), "反証済みの仮説（#418）が矛盾として報告される");

    bool threw = false;
    try {
        static_cast<void>(find_high_tension(set, map, 1.0));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "閾値 1.0 が例外にならない");

    // 生存は attack（Strategic）と opponent（OpponentIntent）の2種類。
    DiversityConfig two_types{};
    expect(!needs_alternatives(set, two_types), "2種類あるのに代替案が必要と判定される");
    DiversityConfig three_types{};
    three_types.min_distinct_types = 3;
    expect(needs_alternatives(set, three_types), "2種類で下限3の時に代替案が不要と判定される");
    expect(needs_alternatives(HypothesisSet(4), two_types), "生存仮説（#418）が無いのに代替案が不要と判定される");

    HypothesisSet single(4);
    static_cast<void>(single.add(make_hypothesis("攻めるべき", "中盤")));
    expect(needs_alternatives(single, two_types), "1種類しかないのに代替案が不要と判定される");

    DiversityConfig too_strict{};
    too_strict.min_distinct_types = 6;
    threw = false;
    try {
        static_cast<void>(needs_alternatives(set, too_strict));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "多様性の下限 6 が例外にならない");
}

} /* namespace */

int main() {
    try {
        test_validation();
        test_set_capacity_and_dedupe();
        test_revision_lineage();
        test_falsification_budget();
        test_hypothesis_debt();
        test_confidence_and_correlation();
        test_evidence_ledger();
        test_decision_synthesis();
        test_contradiction_and_diversity();
    } catch (const std::exception& error) {
        std::cerr << "melancholy_hypothesis_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "melancholy_hypothesis_test passed\n";
    return 0;
}
