#include "kadoka/game_discovery/rule_discovery.hpp"

#include <iterator>
#include <stdexcept>

namespace kadoka::game_discovery {

// 段階の表示名（R0〜R5）と失敗分類の名前の表。添字は enum の値と一致する
namespace {
constexpr std::string_view kLevelNames[] = {"R0", "R1", "R2", "R3", "R4", "R5"};

constexpr std::string_view kFailureNames[] = {
    "RULE_HALLUCINATION",
    "ILLEGAL_CONFIDENCE",
    "RULE_UNDEREXPLORATION",
    "RULE_OVEREXPLORATION",
    "STRATEGY_BEFORE_RULES",
    "RULES_WITHOUT_STRATEGY",
    "CATASTROPHIC_RULE_PERSISTENCE",
    "SPURIOUS_RULE",
    "REWARD_MISIDENTIFICATION",
    "TERMINAL_RULE_FAILURE",
    "ACTION_SPACE_COLLAPSE",
    "COMPUTE_DROWNED_BY_DISCOVERY",
    "TRANSFER_NEGATIVE",
    "VARIANT_ADAPTATION_FAILURE",
};
} // namespace

/*
{
  "責務": "RuleKnowledgeLevel を表示用の名前（R0〜R5）にする",
  "引数": {"level": "段階"},
  "戻り値": "名前"
}
*/
std::string_view to_string(RuleKnowledgeLevel level) {
    return kLevelNames[static_cast<std::size_t>(level)];
}

/*
{
  "責務": "名前（R0〜R5）から段階を読む",
  "引数": {"text": "名前"},
  "戻り値": "段階。不正な名前なら空"
}
*/
std::optional<RuleKnowledgeLevel> parse_level(std::string_view text) {
    for (std::size_t i = 0; i < std::size(kLevelNames); ++i) {
        if (kLevelNames[i] == text) {
            return static_cast<RuleKnowledgeLevel>(i);
        }
    }
    return std::nullopt;
}

/*
{
  "責務": "指定の段階で、その側面が未知（隠す対象）かを判定する。段階 Rn は R1〜Rn の側面を隠す",
  "引数": {"level": "段階", "aspect": "側面"},
  "戻り値": "未知なら true"
}
*/
bool is_hidden(RuleKnowledgeLevel level, RuleAspect aspect) {
    // 側面の添字 i は R(i+1) に対応するので、段階 n 以下の側面が隠れる
    return static_cast<std::size_t>(aspect) < static_cast<std::size_t>(level);
}

/*
{
  "責務": "FailureKind を失敗分類の名前にする",
  "引数": {"kind": "失敗の種類"},
  "戻り値": "名前（SCREAMING_SNAKE_CASE）"
}
*/
std::string_view to_string(FailureKind kind) {
    return kFailureNames[static_cast<std::size_t>(kind)];
}

/*
{
  "責務": "ExplorationMode を表示用の名前にする",
  "引数": {"mode": "モード"},
  "戻り値": "名前"
}
*/
std::string_view to_string(ExplorationMode mode) {
    return mode == ExplorationMode::Training ? "training" : "tournament";
}

/*
{
  "責務": "モードごとの情報利得の既定の重みを返す",
  "引数": {"mode": "モード"},
  "戻り値": "beta。Training は 1.0、Tournament は 0.0（仮の値。#328）"
}
*/
double default_beta(ExplorationMode mode) {
    return mode == ExplorationMode::Training ? 1.0 : 0.0;
}

/*
{
  "責務": "環境の答えと予測を1件記録する。食い違えば反例として数える",
  "処理": ["環境の答えで証拠を増やす", "予測と食い違えば contradictions を増やす"],
  "引数": {"environment_legal": "環境が合法と答えたか", "predicted_legal": "規則候補の予測が合法か"},
  "副作用": "証拠と反例の数を更新する"
}
*/
void RuleBelief::observe(bool environment_legal, bool predicted_legal) {
    if (environment_legal) {
        ++legal_evidence;
    } else {
        ++illegal_evidence;
    }
    if (environment_legal != predicted_legal) {
        ++contradictions;
    }
}

/*
{
  "責務": "記録した証拠の総数を返す",
  "戻り値": "合法と違法の証拠の和"
}
*/
std::uint64_t RuleBelief::evidence_count() const {
    return legal_evidence + illegal_evidence;
}

/*
{
  "責務": "行動が合法である確率を Beta 事前分布つきで返す",
  "戻り値": "0 から 1 の確率"
}
*/
double RuleBelief::probability_legal() const {
    const double legal = static_cast<double>(legal_evidence) + kPriorLegal;
    const double total = static_cast<double>(evidence_count()) + kPriorLegal + kPriorIllegal;
    return legal / total;
}

/*
{
  "責務": "証拠の量から確信度を返す。証拠が増えるほど 1 に近づく",
  "戻り値": "0 以上 1 未満の確信度"
}
*/
double RuleBelief::confidence() const {
    const double n = static_cast<double>(evidence_count());
    return n / (n + kConfidenceHalfEvidence);
}

/*
{
  "責務": "証拠・反例・確率から不確実性の区分を返す",
  "戻り値": "BeliefStatus"
}
*/
BeliefStatus RuleBelief::status() const {
    if (evidence_count() == 0) {
        return BeliefStatus::Unknown;
    }
    // 反例がある予測は、確率が極端でも確定にせず割れた状態として残す
    if (contradictions > 0) {
        return BeliefStatus::Contested;
    }
    const double p = probability_legal();
    const bool extreme = p >= kConfirmedHigh || p <= kConfirmedLow;
    if (evidence_count() >= kMinEvidenceForConfirmed && extreme) {
        return BeliefStatus::Confirmed;
    }
    return BeliefStatus::Uncertain;
}

/*
{
  "責務": "規則の不確実性を解消する価値を、戦略価値を相互作用とコストの和で割って返す",
  "処理": [
    "相互作用の費用かコストの費用のどちらかが 0 以下なら例外を投げる",
    "戦略価値を両費用の和で割る"
  ],
  "引数": {"query": "問い合わせの入力"},
  "戻り値": "RuleQueryValue",
  "エラー": "std::invalid_argument: いずれかの費用が 0 以下の時"
}
*/
double rule_query_value(const RuleQuery& query) {
    if (query.interaction_cost <= 0.0 || query.compute_cost <= 0.0) {
        throw std::invalid_argument("費用は 0 より大きい必要があります");
    }
    return query.expected_strategic_gain / (query.interaction_cost + query.compute_cost);
}

/*
{
  "責務": "行動の混合スコアを返す。WinValue + beta * InformationGain - IllegalRisk - CatastrophicRisk",
  "引数": {
    "win_value": "勝率への寄与",
    "information_gain": "情報利得",
    "illegal_risk": "違法の危険",
    "catastrophic_risk": "壊滅的な危険",
    "beta": "情報利得の重み"
  },
  "戻り値": "混合スコア"
}
*/
double exploration_score(double win_value, double information_gain, double illegal_risk, double catastrophic_risk,
                         double beta) {
    return win_value + beta * information_gain - illegal_risk - catastrophic_risk;
}

/*
{
  "責務": "1回の環境との相互作用を記録する。初めて安定した時点を記録する",
  "処理": ["相互作用の回数と違法の回数を増やす", "安定判定の時点が未記録なら記録する"],
  "引数": {"legal": "環境が合法と答えたか", "competent": "合法手の判定がこの時点で安定したか"},
  "副作用": "回数を更新する"
}
*/
void RuleDiscoveryCost::record_interaction(bool legal, bool competent) {
    ++environment_interactions;
    if (!legal) {
        ++illegal_attempts;
    }
    if (competent && !interactions_to_first_legal_competence.has_value()) {
        interactions_to_first_legal_competence = environment_interactions;
    }
}

/*
{
  "責務": "相互作用のうち違法だった割合を返す",
  "戻り値": "0 から 1 の割合。相互作用が無ければ 0"
}
*/
double RuleDiscoveryCost::illegal_rate() const {
    if (environment_interactions == 0) {
        return 0.0;
    }
    return static_cast<double>(illegal_attempts) / static_cast<double>(environment_interactions);
}

} // namespace kadoka::game_discovery
