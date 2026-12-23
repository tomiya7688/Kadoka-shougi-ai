#include "kadoka/game_discovery/rule_discovery.hpp"

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace {

namespace gd = kadoka::game_discovery;

int g_failures = 0;

// { 責務: [check: 条件が偽なら失敗を表示して記録する], 引数: [condition: 検査する条件] [message: 失敗時の表示] }
void check(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "FAILED: %s\n", message);
        ++g_failures;
    }
}

// { 責務: [near: 2つの実数が許容差の内で等しいかを判定する], 引数: [a: 値] [b: 値], 戻り値: [許容差 1e-9 以内なら true] }
bool near(double a, double b) {
    return std::fabs(a - b) < 1e-9;
}

// { 責務: [test_levels: 段階の名前と隠す側面（R1〜R5 の累積）を検査する] }
void test_levels() {
    check(gd::to_string(gd::RuleKnowledgeLevel::R0) == "R0", "R0 の名前");
    check(gd::to_string(gd::RuleKnowledgeLevel::R5) == "R5", "R5 の名前");
    check(gd::parse_level("R3") == gd::RuleKnowledgeLevel::R3, "R3 を読む");
    check(!gd::parse_level("R6").has_value(), "不正な名前は空");
    check(!gd::parse_level("r3").has_value(), "大文字小文字は区別する");

    // R0 は何も隠さない
    check(!gd::is_hidden(gd::RuleKnowledgeLevel::R0, gd::RuleAspect::Legality), "R0 は合法性を隠さない");
    // R1 は合法性だけ隠す
    check(gd::is_hidden(gd::RuleKnowledgeLevel::R1, gd::RuleAspect::Legality), "R1 は合法性を隠す");
    check(!gd::is_hidden(gd::RuleKnowledgeLevel::R1, gd::RuleAspect::Transition), "R1 は遷移を隠さない");
    // R3 は R1〜R3 の側面を隠し、R4 以降は隠さない
    check(gd::is_hidden(gd::RuleKnowledgeLevel::R3, gd::RuleAspect::TerminalReward), "R3 は終局を隠す");
    check(!gd::is_hidden(gd::RuleKnowledgeLevel::R3, gd::RuleAspect::PieceRole), "R3 は駒の役割を隠さない");
    // R5 はすべて隠す
    check(gd::is_hidden(gd::RuleKnowledgeLevel::R5, gd::RuleAspect::GameStructure), "R5 は構造を隠す");
}

// { 責務: [test_belief: Rule Belief の確率・確信度・反例・区分を検査する] }
void test_belief() {
    gd::RuleBelief belief;
    check(belief.status() == gd::BeliefStatus::Unknown, "証拠が無い時は Unknown");
    check(near(belief.probability_legal(), 0.5), "事前分布は 0.5");
    check(near(belief.confidence(), 0.0), "証拠が無い時の確信度は 0");

    // 合法の証拠を3回入れると、確率は (3+1)/(3+2) になる
    for (int i = 0; i < 3; ++i) {
        belief.observe(true, true);
    }
    check(near(belief.probability_legal(), 4.0 / 5.0), "Beta 事前分布つきの確率");
    check(belief.contradictions == 0, "予測と一致すれば反例は無い");
    check(belief.status() == gd::BeliefStatus::Uncertain, "証拠が少ない時は Uncertain");
    check(belief.confidence() > 0.0 && belief.confidence() < 1.0, "確信度は 0 と 1 の間");

    // 予測が合法なのに環境が違法と答えたら反例になり、Contested になる
    belief.observe(false, true);
    check(belief.illegal_evidence == 1, "違法の証拠が増える");
    check(belief.contradictions == 1, "食い違いは反例として数える");
    check(belief.status() == gd::BeliefStatus::Contested, "反例があれば Contested");

    // 反例が無い別の仮説で、証拠を十分に集めると Confirmed になる
    gd::RuleBelief confirmed;
    for (int i = 0; i < gd::RuleBelief::kMinEvidenceForConfirmed; ++i) {
        confirmed.observe(false, false);
    }
    check(confirmed.status() == gd::BeliefStatus::Confirmed, "十分な証拠と極端な確率で Confirmed");
    check(confirmed.probability_legal() <= gd::RuleBelief::kConfirmedLow, "違法側の確率は下限以下");

    // 確信度は証拠が増えるほど大きくなる
    gd::RuleBelief more = confirmed;
    more.observe(false, false);
    check(more.confidence() > confirmed.confidence(), "確信度は単調に増える");
}

// { 責務: [test_query_and_score: Active Rule Discovery の価値と混合スコアを検査する] }
void test_query_and_score() {
    gd::RuleQuery query;
    query.expected_strategic_gain = 3.0;
    query.interaction_cost = 1.0;
    query.compute_cost = 2.0;
    check(near(gd::rule_query_value(query), 1.0), "価値は戦略価値を費用の和で割る");

    gd::RuleQuery bad = query;
    bad.compute_cost = 0.0;
    bool threw = false;
    try {
        (void)gd::rule_query_value(bad);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "費用が 0 以下なら例外");

    // 訓練は情報利得を使い、対局は使わない
    check(near(gd::default_beta(gd::ExplorationMode::Training), 1.0), "訓練の beta");
    check(near(gd::default_beta(gd::ExplorationMode::Tournament), 0.0), "対局の beta は 0");
    check(near(gd::exploration_score(0.5, 0.4, 0.1, 0.05, 1.0), 0.75), "混合スコアの式");
    check(near(gd::exploration_score(0.5, 0.4, 0.1, 0.05, 0.0), 0.35), "beta 0 では情報利得を使わない");
    check(gd::to_string(gd::ExplorationMode::Tournament) == "tournament", "モードの名前");
}

// { 責務: [test_cost_and_failures: Rule Discovery Cost と失敗分類の名前を検査する] }
void test_cost_and_failures() {
    gd::RuleDiscoveryCost cost;
    check(near(cost.illegal_rate(), 0.0), "相互作用が無ければ違法率は 0");
    cost.record_interaction(false, false);
    cost.record_interaction(true, false);
    cost.record_interaction(true, true);
    cost.record_interaction(true, true);
    check(cost.environment_interactions == 4, "相互作用の回数");
    check(cost.illegal_attempts == 1, "違法の回数");
    check(near(cost.illegal_rate(), 0.25), "違法率");
    check(cost.interactions_to_first_legal_competence.value_or(0) == 3, "初めて安定した時点は 3 回目");

    check(gd::to_string(gd::FailureKind::RuleHallucination) == "RULE_HALLUCINATION", "失敗名 1");
    check(gd::to_string(gd::FailureKind::VariantAdaptationFailure) == "VARIANT_ADAPTATION_FAILURE", "失敗名 14");
}

} // namespace

int main() {
    test_levels();
    test_belief();
    test_query_and_score();
    test_cost_and_failures();
    if (g_failures != 0) {
        std::fprintf(stderr, "game_discovery_test: %d 件の失敗\n", g_failures);
        return 1;
    }
    std::printf("game_discovery_test: OK\n");
    return 0;
}
