#pragma once

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::rule_belief {

/*
{
  "責務": { "RuleUncertainty": "未知の1命題について、解決したときの期待値と発見コストを保持する" },
  "フィールド": {
    "hypothesis_id": "対象命題ID",
    "expected_win_rate_gain": "解決した時の将来の勝率改善の期待値（0以上の有限値）",
    "discovery_cost": "発見にかかるコスト（正の有限値）"
  }
}
*/
struct RuleUncertainty {
    std::string hypothesis_id;
    double expected_win_rate_gain = 0.0;
    double discovery_cost = 1.0;
};

/*
{
  "責務": { "ActionOption": "合法な1手について、戦略価値と命題ごとの予測結果を保持する" },
  "フィールド": {
    "action_key": "行動ID",
    "play_value": "勝つための戦略価値（有限値）",
    "predicted_outcome": "命題IDから予測結果ラベルへの対応。同じラベルは同じ予測を表す"
  }
}
*/
struct ActionOption {
    std::string action_key;
    double play_value = 0.0;
    std::map<std::string, std::string> predicted_outcome;
};

/*
{
  "責務": { "SelectionPolicy": "PlayとExperimentの切り替え条件を保持する。値は設定値で、実測後に定義する" },
  "フィールド": {
    "experiment_loss_budget": "Experimentとして許す戦略損失の上限",
    "min_information": "Experimentとして必要な情報量の下限"
  }
}
*/
struct SelectionPolicy {
    double experiment_loss_budget = 0.05; /* #330 初期値。実測後に定義する */
    double min_information = 0.1;         /* #330 初期値。実測後に定義する */
};

/*
{
  "責務": { "SelectionDecision": "1手の選択結果と、その根拠を保持する" },
  "フィールド": {
    "kind": "PlayかExperimentか",
    "action_key": "選んだ行動",
    "information_score": "競合命題を区別した情報量",
    "strategic_loss": "最善のPlayに対する戦略損失",
    "reason": "判定理由"
  }
}
*/
struct SelectionDecision {
    enum class Kind { Play, Experiment };
    Kind kind = Kind::Play;
    std::string action_key;
    double information_score = 0.0;
    double strategic_loss = 0.0;
    std::string reason;
};

/*
{
  "責務": { "strategic_information_value": "SIV(rule uncertainty) = 期待勝率改善 / 発見コストを計算する" },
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
double strategic_information_value(const RuleUncertainty& uncertainty);

/*
{
  "責務": { "rank_uncertainties": "SIVの高い未知から順に並べる" },
  "処理": [
    "各命題のSIVを計算する",
    "SIV降順、同値は命題ID昇順で並べる"
  ],
  "引数": { "uncertainties": "未知の一覧" },
  "戻り値": { "ranked": "(命題ID, SIV) の順位付き一覧" }
}
*/
std::vector<std::pair<std::string, double>> rank_uncertainties(const std::vector<RuleUncertainty>& uncertainties);

/*
{
  "責務": { "information_score": "行動が区別する競合命題の組のSIV平均を合計して情報量を測る" },
  "処理": [
    "命題IDの組を昇順に列挙する",
    "両方が予測を持ち結果が異なる組を選ぶ",
    "組のSIV平均を加える"
  ],
  "引数": {
    "option": "行動",
    "siv_by_hypothesis": "競合命題のSIV"
  },
  "戻り値": { "score": "情報量（0以上）" }
}
*/
double information_score(const ActionOption& option, const std::map<std::string, double>& siv_by_hypothesis);

/*
{
  "責務": { "select_play_or_experiment": "戦略損失と情報量でPlayかExperimentを選ぶ" },
  "処理": [
    "入力を検査する",
    "最善の戦略価値の行動を求める",
    "損失が正で予算内、かつ情報量が下限以上の行動からExperimentを選ぶ（情報量最大、同値は損失小、行動ID昇順）",
    "該当が無ければ最善のPlayを返す（損失0のPlayでも情報量は理由として残す）"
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
                                            const SelectionPolicy& policy);

} /* namespace kadoka::rule_belief */
