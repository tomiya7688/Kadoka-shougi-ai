#include "kadoka/melancholy/contradiction.hpp"
#include "kadoka/melancholy/decision.hpp"
#include "kadoka/melancholy/evidence.hpp"
#include "kadoka/melancholy/falsification.hpp"
#include "kadoka/melancholy/hypothesis.hpp"
#include "kadoka/melancholy/journal.hpp"
#include "kadoka/melancholy/metrics.hpp"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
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

/*
{
  "責務": { "throws_invalid_argument": "関数が std::invalid_argument を投げることを確認する" },
  "引数": { "action": "実行する処理" },
  "戻り値": { "threw": "invalid_argument が投げられたか" }
}
*/
template <typename Action> bool throws_invalid_argument(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/*
{
  "責務": { "test_falsification_value": "反証検査の価値 P*Impact*Confidence/Cost と入力検査を検証する" },
  "処理": ["既知の値と比例関係を確認し、範囲外・非有限の入力が拒否されることを確認する"],
  "副作用": ["なし。失敗時は例外を投げる"]
}
*/
void test_falsification_value() {
    expect(falsification_value(0.5, 2.0, 0.4, 4.0) == 0.1, "反証検査の価値の計算が一致しない（#418）");
    expect(falsification_value(0.0, 2.0, 0.4, 4.0) == 0.0, "反証確率 0 の価値が 0 にならない（#418）");
    expect(falsification_value(0.5, 2.0, 0.4, 2.0) == 2.0 * falsification_value(0.5, 2.0, 0.4, 4.0),
           "検査コストに反比例しない（#418）");
    const double nan = std::numeric_limits<double>::quiet_NaN();
    expect(throws_invalid_argument([] { static_cast<void>(falsification_value(1.5, 1.0, 0.5, 1.0)); }),
           "反証確率 1.5 が拒否されない（#418）");
    expect(throws_invalid_argument([] { static_cast<void>(falsification_value(0.5, -1.0, 0.5, 1.0)); }),
           "負の影響度が拒否されない（#418）");
    expect(throws_invalid_argument([nan] { static_cast<void>(falsification_value(0.5, 1.0, nan, 1.0)); }),
           "NaN の信念が拒否されない（#418）");
    expect(throws_invalid_argument([] { static_cast<void>(falsification_value(0.5, 1.0, 0.5, 0.0)); }),
           "検査コスト 0 が拒否されない（#418）");
}

/*
{
  "責務": { "test_compute_split": "計算予算の最大剰余配分が合計を保ち、比率の不正を拒否することを検証する" },
  "処理": ["既定比率で100を割ると比率どおりになることを確認する", "7 の配分で剰余の順に1ずつ配られることを確認する"],
  "副作用": ["なし。失敗時は例外を投げる"]
}
*/
void test_compute_split() {
    const ComputeSplitRatios defaults;
    const ComputeBudget even = split_compute_budget(100, defaults);
    expect(even.generation == 15 && even.support == 20 && even.falsification == 35 && even.alternatives == 10 &&
               even.synthesis == 20 && even.total == 100,
           "既定比率の配分が 100 で一致しない（#418）");

    // 7 の床値は 1,1,2,0,1（合計5）。剰余は 0.7（alternatives）と 0.45（falsification）の順に1ずつ配る
    const ComputeBudget small = split_compute_budget(7, defaults);
    expect(small.generation + small.support + small.falsification + small.alternatives + small.synthesis == 7,
           "最大剰余配分の合計が総量に一致しない（#418）");
    expect(small.generation == 1 && small.support == 1 && small.falsification == 3 && small.alternatives == 1 &&
               small.synthesis == 1,
           "最大剰余配分の順序が仕様と違う（#418）");

    const ComputeBudget zero = split_compute_budget(0, defaults);
    expect(zero.total == 0 && zero.generation == 0 && zero.synthesis == 0, "総量 0 の配分が 0 にならない（#418）");

    ComputeSplitRatios bad_sum = defaults;
    bad_sum.synthesis = 0.10;
    expect(throws_invalid_argument([&bad_sum] { static_cast<void>(split_compute_budget(10, bad_sum)); }),
           "合計 0.9 の比率が拒否されない（#418）");
    ComputeSplitRatios negative = defaults;
    negative.generation = -0.15;
    negative.support = 0.50;
    expect(throws_invalid_argument([&negative] { static_cast<void>(split_compute_budget(10, negative)); }),
           "負の比率が拒否されない（#418）");
}

/*
{
  "責務": { "test_journal": "終了した仮説（#418）だけが系譜つきで残り、生存仮説は含まれないことを検証する" },
  "処理": [
    "仮説（#418）を反証して棄却し、別の仮説を改訂して後継を作る",
    "ジャーナルに棄却と改訂の記録が残り、反例の予測の識別子と系譜が一致することを確認する"
  ],
  "副作用": ["なし。失敗時は例外を投げる"]
}
*/
void test_journal() {
    HypothesisSet set(8);
    const AddOutcome first = set.add(make_hypothesis("角が優勢の原因", "中盤"));
    expect(first.result == AddResult::Added, "仮説の追加に失敗した（#418）");
    const std::uint32_t falsified_id = first.id;
    const std::string falsified_prediction = set.find(falsified_id)->predictions.front().id;
    expect(set.mark_falsified(falsified_id, falsified_prediction), "反証の記録に失敗した（#418）");

    const AddOutcome second = set.add(make_hypothesis("玉の守りが原因", "中盤"));
    expect(second.result == AddResult::Added, "仮説の追加に失敗した（#418）");
    const AddOutcome narrowed = set.revise(second.id, make_hypothesis("玉の守りが原因（条件付き）", "中盤・玉が危険"));
    expect(narrowed.result == AddResult::Added, "改訂に失敗した（#418）");

    const std::vector<JournalEntry> journal = build_journal(set);
    expect(journal.size() == 2, "ジャーナルの件数が棄却と改訂の 2 件にならない（#418）");
    expect(journal[0].id == falsified_id && journal[0].status == HypothesisStatus::Falsified,
           "棄却された仮説が残らない（#418）");
    expect(journal[0].falsified_predictions.size() == 1 && journal[0].falsified_predictions[0] == falsified_prediction,
           "反例の予測が記録されない（#418）");
    expect(journal[1].id == second.id && journal[1].status == HypothesisStatus::Revised,
           "改訂された仮説の系譜が残らない（#418）");
    expect(journal[1].falsified_predictions.empty(), "未検査の仮説に反例が付く（#418）");
    expect(set.live_count() == 1, "ジャーナルの作成で集合が変わった（#418）");
    expect(build_journal(HypothesisSet(4)).empty(), "空の集合のジャーナルが空にならない（#418）");
}

/*
{
  "責務": { "test_identity_metrics": "予測精度・反証率・改訂カバー率が分母 0 を未定義にし、手で数えた値と一致することを確かめる" },
  "処理": [
    "空の集合と未検査のみの集合では全指標が未定義（nullopt）になる",
    "検査済み4件（支持2・反例2）・反証1・改訂1の集合で、各指標が手計算と一致する"
  ]
}
*/
void test_identity_metrics() {
    expect(!prediction_accuracy(HypothesisSet(4)).has_value(), "空の集合の予測精度が未定義にならない");
    expect(!falsification_rate(HypothesisSet(4)).has_value(), "空の集合の反証率が未定義にならない");
    expect(!revision_coverage_rate(HypothesisSet(4)).has_value(), "空の集合の改訂カバー率が未定義にならない");

    HypothesisSet untested(4);
    expect(untested.add(make_hypothesis("未検査", "中盤")).result == AddResult::Added,
           "未検査の仮説（#418）の追加に失敗する");
    const HypothesisMetrics none = compute_metrics(untested);
    expect(!none.prediction_accuracy.has_value() && !none.falsification_rate.has_value(),
           "検査済みが無いのに指標が定義される（#418）");

    HypothesisSet set(8);
    Hypothesis two = make_hypothesis("A", "中盤");
    two.predictions.push_back(Prediction{"p2", "別の攻めが残る", "別の枝を比較する", false, false});
    const AddOutcome a = set.add(two);
    const AddOutcome b = set.add(make_hypothesis("B", "中盤"));
    const AddOutcome d = set.add(make_hypothesis("D", "終盤"));
    expect(a.result == AddResult::Added && b.result == AddResult::Added && d.result == AddResult::Added,
           "指標の検査用仮説（#418）の追加に失敗する");

    expect(set.mark_prediction_tested(a.id, "p1"), "Aの予測1の検査記録に失敗する");
    expect(set.mark_falsified(a.id, "p2"), "Aの反証記録に失敗する");
    expect(set.mark_prediction_tested(b.id, "p1") && set.set_status(b.id, HypothesisStatus::Supported),
           "Bの支持記録に失敗する");
    expect(set.mark_falsified(d.id, "p1"), "Dの反証記録に失敗する");
    const AddOutcome child = set.revise(a.id, make_hypothesis("A'", "中盤・交換後"));
    expect(child.result == AddResult::Added, "Aの改訂に失敗する");

    // 検査済み4件（A.p1 支持・A.p2 反例・B.p1 支持・D.p1 反例）→ 支持2/4
    const std::optional<double> accuracy = prediction_accuracy(set);
    expect(accuracy.has_value() && *accuracy == 0.5, "予測精度が手計算の 0.5 と一致しない（#418）");
    // 検査済み予測を持つ A・B・D のうち Falsified は D だけ → 1/3（A は Revised のため数えない）
    const std::optional<double> rate = falsification_rate(set);
    expect(rate.has_value() && *rate == 1.0 / 3.0, "反証率が手計算の 1/3 と一致しない（#418）");
    // 終了（Falsified/Revised）は A・D。改訂後継があるのは A だけ → 1/2
    const std::optional<double> coverage = revision_coverage_rate(set);
    expect(coverage.has_value() && *coverage == 0.5, "改訂カバー率が手計算の 1/2 と一致しない（#418）");
}

/*
{
  "責務": { "test_ablation_gain": "FalsificationGain（Full - SupportOnly）の計算と、比較できない入力の未定義扱いを検証する（#418）" },
  "処理": ["正常な差、未測定、欠損、重複の各入力で戻り値を確認する"],
  "副作用": ["なし"]
}
*/
void test_ablation_gain() {
    const std::vector<AblationScore> ok = {
        {AblationConfig::NoHypotheses, 0.40},
        {AblationConfig::SupportOnly, 0.50},
        {AblationConfig::Full, 0.75},
    };
    const std::optional<double> gain = falsification_gain(ok);
    expect(gain.has_value() && *gain == 0.25, "FalsificationGain が Full - SupportOnly と一致しない（#418）");

    const std::vector<AblationScore> unmeasured = {
        {AblationConfig::SupportOnly, std::nullopt},
        {AblationConfig::Full, 0.75},
    };
    expect(!falsification_gain(unmeasured).has_value(), "未測定の得点を差に使ってしまう（#418）");

    const std::vector<AblationScore> missing = {
        {AblationConfig::Full, 0.75},
    };
    expect(!falsification_gain(missing).has_value(), "SupportOnly が無いのに差が定義される（#418）");

    const std::vector<AblationScore> duplicate = {
        {AblationConfig::SupportOnly, 0.50},
        {AblationConfig::SupportOnly, 0.60},
        {AblationConfig::Full, 0.75},
    };
    expect(!falsification_gain(duplicate).has_value(), "同じ構成の重複を曖昧なまま差に使ってしまう（#418）");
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
        test_falsification_value();
        test_compute_split();
        test_journal();
        test_identity_metrics();
        test_ablation_gain();
    } catch (const std::exception& error) {
        std::cerr << "melancholy_hypothesis_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "melancholy_hypothesis_test passed\n";
    return 0;
}
