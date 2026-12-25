#include "kadoka/rule_belief/rule_belief.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::rule_belief {

/*
{
  "責務": { "RuleBeliefGraph": "方針を保持して空のgraphを作る" },
  "処理": ["方針を保持する"],
  "引数": { "policy": "確定と再学習の閾値" }
}
*/
RuleBeliefGraph::RuleBeliefGraph(BeliefPolicy policy) : policy_(policy) {}

/*
{
  "責務": { "add_hypothesis": "命題を前提付きで登録する" },
  "処理": [
    "空IDと重複を拒否する",
    "前提の存在を確認する",
    "登録する"
  ],
  "引数": { "hypothesis": "登録する命題" },
  "エラー": { "std::invalid_argument": "空ID、重複ID、未登録の前提" }
}
*/
void RuleBeliefGraph::add_hypothesis(RuleHypothesis hypothesis) {
    if (hypothesis.id.empty())
        throw std::invalid_argument("rule hypothesis id must not be empty");
    if (hypotheses_.count(hypothesis.id) != 0)
        throw std::invalid_argument("duplicate rule hypothesis id: " + hypothesis.id);
    for (const auto& dependency : hypothesis.depends_on) {
        if (hypotheses_.count(dependency) == 0)
            throw std::invalid_argument("unknown dependency for " + hypothesis.id + ": " + dependency);
    }
    const std::string id = hypothesis.id;
    hypotheses_.emplace(id, std::move(hypothesis));
}

/*
{
  "責務": { "record_support": "一致件数を1増やす" },
  "処理": ["命題を取得する", "supportを増やす"],
  "引数": { "id": "命題ID" },
  "エラー": { "std::out_of_range": "未登録のID" }
}
*/
void RuleBeliefGraph::record_support(const std::string& id) {
    hypotheses_.at(id).support += 1;
}

/*
{
  "責務": { "record_contradiction": "食い違い件数を増やし、閾値に達した命題を未確定へ戻す" },
  "処理": [
    "命題を取得する",
    "contradictionsを増やす",
    "閾値以上なら支持と反例を0に戻し、再学習回数を増やす"
  ],
  "引数": { "id": "命題ID" },
  "エラー": { "std::out_of_range": "未登録のID" }
}
*/
void RuleBeliefGraph::record_contradiction(const std::string& id) {
    RuleHypothesis& hypothesis = hypotheses_.at(id);
    hypothesis.contradictions += 1;
    /* 反例が閾値に届いた時は、古い支持を捨てて局所的に再学習させる（variant変更への追随） */
    if (hypothesis.contradictions >= policy_.reopen_contradictions) {
        hypothesis.support = 0;
        hypothesis.contradictions = 0;
        hypothesis.reopen_count += 1;
    }
}

/*
{
  "責務": { "confidence": "Beta(1,1)事前分布の事後平均として信頼度を返す" },
  "処理": ["(support+1)/(support+contradictions+2) を計算する"],
  "引数": { "id": "命題ID" },
  "戻り値": { "confidence": "信頼度" },
  "エラー": { "std::out_of_range": "未登録のID" }
}
*/
double RuleBeliefGraph::confidence(const std::string& id) const {
    const RuleHypothesis& hypothesis = hypotheses_.at(id);
    const double support = static_cast<double>(hypothesis.support);
    const double contradictions = static_cast<double>(hypothesis.contradictions);
    return (support + 1.0) / (support + contradictions + 2.0);
}

/*
{
  "責務": { "status": "命題を確定・未確定・競合のいずれかに判定する" },
  "処理": [
    "反例があれば競合にする",
    "支持と信頼度が閾値を満たし前提も全て確定なら確定にする",
    "それ以外は未確定にする"
  ],
  "引数": { "id": "命題ID" },
  "戻り値": { "status": "判定結果" },
  "エラー": { "std::out_of_range": "未登録のID" }
}
*/
HypothesisStatus RuleBeliefGraph::status(const std::string& id) const {
    const RuleHypothesis& hypothesis = hypotheses_.at(id);
    if (hypothesis.contradictions > 0)
        return HypothesisStatus::Contested;
    if (hypothesis.support < policy_.min_support || confidence(id) < policy_.confirm_confidence)
        return HypothesisStatus::Uncertain;
    for (const auto& dependency : hypothesis.depends_on) {
        if (status(dependency) != HypothesisStatus::Confirmed)
            return HypothesisStatus::Uncertain;
    }
    return HypothesisStatus::Confirmed;
}

/*
{
  "責務": { "hypothesis": "登録済み命題を参照で返す" },
  "引数": { "id": "命題ID" },
  "戻り値": { "hypothesis": "命題への参照" },
  "エラー": { "std::out_of_range": "未登録のID" }
}
*/
const RuleHypothesis& RuleBeliefGraph::hypothesis(const std::string& id) const {
    return hypotheses_.at(id);
}

/*
{
  "責務": { "ids": "命題IDを昇順で列挙する" },
  "処理": ["mapの順序（昇順）で集める"],
  "戻り値": { "ids": "昇順の命題ID一覧" }
}
*/
std::vector<std::string> RuleBeliefGraph::ids() const {
    std::vector<std::string> result;
    result.reserve(hypotheses_.size());
    for (const auto& entry : hypotheses_)
        result.push_back(entry.first);
    return result;
}

/*
{
  "責務": { "policy": "閾値を参照で返す" },
  "戻り値": { "policy": "登録時の方針" }
}
*/
const BeliefPolicy& RuleBeliefGraph::policy() const {
    return policy_;
}

/*
{
  "責務": { "apply_feedback": "予測と環境の結果を比較して証拠を更新し、食い違った命題を反例として返す" },
  "処理": [
    "予測の命題IDを昇順に処理する",
    "一致ならsupportを増やす",
    "不一致ならcontradictionを増やし反例に入れる"
  ],
  "引数": {
    "graph": "更新対象",
    "feedback": "予測と環境の結果"
  },
  "戻り値": { "counterexamples": "不一致だった反例の一覧" },
  "エラー": { "std::out_of_range": "未登録の命題が予測に含まれる" }
}
*/
std::vector<Counterexample> apply_feedback(RuleBeliefGraph& graph, const PredictionFeedback& feedback) {
    std::vector<Counterexample> counterexamples;
    for (const auto& [id, predicted] : feedback.predicted_legal) {
        /* 未登録なら hypothesis() が out_of_range を送出する */
        graph.hypothesis(id);
        if (predicted == feedback.observed_legal) {
            graph.record_support(id);
            continue;
        }
        graph.record_contradiction(id);
        Counterexample counterexample;
        counterexample.sample_id = feedback.sample_id;
        counterexample.state_key = feedback.state_key;
        counterexample.action_key = feedback.action_key;
        counterexample.hypothesis_id = id;
        counterexample.predicted = predicted;
        counterexample.observed = feedback.observed_legal;
        counterexamples.push_back(counterexample);
    }
    return counterexamples;
}

/*
{
  "責務": { "nearby_counterfactuals": "反例に近い反事実の行動を近い順に選ぶ" },
  "処理": [
    "負の距離を拒否する",
    "元の行動を除外する",
    "距離と行動IDで並べる",
    "先頭count件を返す"
  ],
  "引数": {
    "original_action": "反例の行動",
    "neighbors": "行動IDと距離",
    "count": "最大件数"
  },
  "戻り値": { "actions": "近い順の行動ID" },
  "エラー": { "std::invalid_argument": "負の距離" }
}
*/
std::vector<std::string> nearby_counterfactuals(const std::string& original_action,
                                                const std::vector<std::pair<std::string, int>>& neighbors,
                                                std::size_t count) {
    std::vector<std::pair<int, std::string>> candidates;
    for (const auto& [action, distance] : neighbors) {
        if (distance < 0)
            throw std::invalid_argument("negative distance for action: " + action);
        if (action != original_action)
            candidates.emplace_back(distance, action);
    }
    std::sort(candidates.begin(), candidates.end());
    std::vector<std::string> result;
    for (std::size_t i = 0; i < candidates.size() && i < count; ++i)
        result.push_back(candidates[i].second);
    return result;
}

/*
{
  "責務": { "compile_confirmed": "指定kindの確定命題を関数付きでコンパイルする" },
  "処理": [
    "kindが一致する命題を昇順に見る",
    "確定かつ関数ありならprogramsへ入れる",
    "それ以外はuncovered_idsへ入れる"
  ],
  "引数": {
    "graph": "命題graph",
    "kind": "対象kind",
    "implementations": "命題IDから判定関数への対応"
  },
  "戻り値": { "compiled": "コンパイル結果" }
}
*/
CompiledRuleSet
compile_confirmed(const RuleBeliefGraph& graph, const std::string& kind,
                  const std::map<std::string, std::function<bool(const std::string&)>>& implementations) {
    CompiledRuleSet compiled;
    for (const auto& id : graph.ids()) {
        if (graph.hypothesis(id).kind != kind)
            continue;
        const auto implementation = implementations.find(id);
        if (graph.status(id) == HypothesisStatus::Confirmed && implementation != implementations.end()) {
            compiled.programs.emplace(id, implementation->second);
        } else {
            compiled.uncovered_ids.push_back(id);
        }
    }
    return compiled;
}

/*
{
  "責務": { "filter_legal": "コンパイル済み命題で合法性を判定する" },
  "処理": [
    "違法と判定する関数があればfalseを返す",
    "未コンパイルの命題があればnulloptを返す",
    "全て合法ならtrueを返す"
  ],
  "引数": {
    "compiled": "コンパイル結果",
    "action_key": "判定する行動"
  },
  "戻り値": { "legal": "判定結果。判断不能ならnullopt" }
}
*/
std::optional<bool> filter_legal(const CompiledRuleSet& compiled, const std::string& action_key) {
    for (const auto& [id, program] : compiled.programs) {
        if (!program(action_key))
            return false;
    }
    if (!compiled.uncovered_ids.empty())
        return std::nullopt;
    return true;
}

} /* namespace kadoka::rule_belief */
