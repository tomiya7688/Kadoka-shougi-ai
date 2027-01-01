#include "kadoka/rule_belief/experiment_selector.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::rule_belief {

namespace {

/*
{
  "責務": { "is_finite_non_negative": "値が有限かつ0以上かを判定する" },
  "引数": { "value": "検査する値" },
  "戻り値": { "ok": "条件を満たせばtrue" }
}
*/
bool is_finite_non_negative(const double value) {
    return std::isfinite(value) && value >= 0.0;
}

} /* namespace */

/*
{
  "責務": { "strategic_information_value": "期待勝率改善を発見コストで割ったSIVを返す" },
  "処理": [
    "改善が有限で0以上かを検査する",
    "コストが有限で正かを検査する",
    "改善をコストで割る"
  ],
  "引数": { "uncertainty": "未知の命題情報" },
  "戻り値": { "siv": "戦略情報価値" },
  "エラー": { "std::invalid_argument": "非有限値、負の改善、0以下のコスト" }
}
*/
double strategic_information_value(const RuleUncertainty& uncertainty) {
    if (!is_finite_non_negative(uncertainty.expected_win_rate_gain))
        throw std::invalid_argument("expected_win_rate_gain must be finite and non-negative: " +
                                    uncertainty.hypothesis_id);
    if (!std::isfinite(uncertainty.discovery_cost) || uncertainty.discovery_cost <= 0.0)
        throw std::invalid_argument("discovery_cost must be finite and positive: " + uncertainty.hypothesis_id);
    return uncertainty.expected_win_rate_gain / uncertainty.discovery_cost;
}

/*
{
  "責務": { "rank_uncertainties": "SIVの高い未知から並べる" },
  "処理": [
    "各命題のSIVを計算する",
    "SIV降順、同値はID昇順で並べる"
  ],
  "引数": { "uncertainties": "未知の一覧" },
  "戻り値": { "ranked": "(命題ID, SIV) の一覧" }
}
*/
std::vector<std::pair<std::string, double>> rank_uncertainties(const std::vector<RuleUncertainty>& uncertainties) {
    std::vector<std::pair<std::string, double>> ranked;
    ranked.reserve(uncertainties.size());
    for (const auto& uncertainty : uncertainties)
        ranked.emplace_back(uncertainty.hypothesis_id, strategic_information_value(uncertainty));
    std::sort(ranked.begin(), ranked.end(), [](const auto& left, const auto& right) {
        if (left.second != right.second)
            return left.second > right.second;
        return left.first < right.first;
    });
    return ranked;
}

/*
{
  "責務": { "information_score": "行動が区別する競合命題の組のSIV平均を合計する" },
  "処理": [
    "命題ID昇順の組を列挙する",
    "両方が予測を持ち結果が異なる組を選ぶ",
    "組のSIV平均を加える"
  ],
  "引数": {
    "option": "行動",
    "siv_by_hypothesis": "競合命題のSIV"
  },
  "戻り値": { "score": "情報量" }
}
*/
double information_score(const ActionOption& option, const std::map<std::string, double>& siv_by_hypothesis) {
    double score = 0.0;
    for (auto left = siv_by_hypothesis.begin(); left != siv_by_hypothesis.end(); ++left) {
        const auto left_outcome = option.predicted_outcome.find(left->first);
        if (left_outcome == option.predicted_outcome.end())
            continue;
        for (auto right = std::next(left); right != siv_by_hypothesis.end(); ++right) {
            const auto right_outcome = option.predicted_outcome.find(right->first);
            if (right_outcome == option.predicted_outcome.end())
                continue;
            if (left_outcome->second != right_outcome->second)
                score += (left->second + right->second) / 2.0;
        }
    }
    return score;
}

/*
{
  "責務": { "select_play_or_experiment": "戦略損失と情報量でPlayかExperimentを選ぶ" },
  "処理": [
    "入力を検査する",
    "最善の戦略価値の行動を求める",
    "損失が正で予算内、情報量が下限以上の行動からExperimentを選ぶ",
    "該当が無ければ最善のPlayを選ぶ"
  ],
  "引数": {
    "options": "合法な行動一覧",
    "siv_by_hypothesis": "競合命題のSIV",
    "policy": "切替条件"
  },
  "戻り値": { "decision": "選択結果" },
  "エラー": { "std::invalid_argument": "行動が空、または値が非有限" }
}
*/
SelectionDecision select_play_or_experiment(const std::vector<ActionOption>& options,
                                            const std::map<std::string, double>& siv_by_hypothesis,
                                            const SelectionPolicy& policy) {
    if (options.empty())
        throw std::invalid_argument("options must not be empty");
    for (const auto& [id, siv] : siv_by_hypothesis) {
        if (!is_finite_non_negative(siv))
            throw std::invalid_argument("siv must be finite and non-negative: " + id);
    }
    for (const auto& option : options) {
        if (!std::isfinite(option.play_value))
            throw std::invalid_argument("play_value must be finite: " + option.action_key);
    }

    /* 最善のPlay: 戦略価値が最大の行動（同値は行動ID昇順） */
    const ActionOption* best = &options.front();
    for (const auto& option : options) {
        if (option.play_value > best->play_value ||
            (option.play_value == best->play_value && option.action_key < best->action_key))
            best = &option;
    }

    /* Experiment候補: 損失が正で予算内、情報量が下限以上の行動。損失0の行動はPlayとして評価する */
    const ActionOption* chosen = nullptr;
    double chosen_information = 0.0;
    double chosen_loss = 0.0;
    for (const auto& option : options) {
        const double loss = best->play_value - option.play_value;
        if (loss <= 0.0 || loss > policy.experiment_loss_budget)
            continue;
        const double information = information_score(option, siv_by_hypothesis);
        if (information <= 0.0 || information < policy.min_information)
            continue;
        const bool better =
            chosen == nullptr || information > chosen_information ||
            (information == chosen_information && loss < chosen_loss) ||
            (information == chosen_information && loss == chosen_loss && option.action_key < chosen->action_key);
        if (better) {
            chosen = &option;
            chosen_information = information;
            chosen_loss = loss;
        }
    }

    SelectionDecision decision;
    if (chosen != nullptr) {
        decision.kind = SelectionDecision::Kind::Experiment;
        decision.action_key = chosen->action_key;
        decision.information_score = chosen_information;
        decision.strategic_loss = chosen_loss;
        decision.reason = "戦略損失が予算内で、競合命題を区別する情報量が下限以上のためExperimentを選んだ";
        return decision;
    }

    decision.kind = SelectionDecision::Kind::Play;
    decision.action_key = best->action_key;
    decision.information_score = information_score(*best, siv_by_hypothesis);
    decision.strategic_loss = 0.0;
    decision.reason = decision.information_score > 0.0 ? "最善のPlayが競合命題も区別するため、損失0のPlayとして選んだ"
                                                       : "Experimentの条件を満たす行動が無いため、最善のPlayを選んだ";
    return decision;
}

} /* namespace kadoka::rule_belief */
