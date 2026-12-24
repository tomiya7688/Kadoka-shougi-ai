#pragma once

#include <map>
#include <string>
#include <vector>

namespace kadoka::rule_belief {

/*
{
  "責務": { "WorldScores": "競合する1つの仮説（world）のもとで、各行動の評価値を保持する" },
  "フィールド": {
    "hypothesis_id": "このworldの元になった命題ID（一覧内で一意）",
    "value_by_action": "行動IDから評価値（有限値）への対応。全worldで同じ行動集合を持つこと"
  }
}
*/
struct WorldScores {
    std::string hypothesis_id;
    std::map<std::string, double> value_by_action;
};

/*
{
  "責務": { "MoveRobustness": "1手について、全worldでの評価のばらつきと、最悪のworldでの値を保持する" },
  "フィールド": {
    "action_key": "行動ID",
    "worst_value": "全worldのうち最も低い評価値（maximin の基準）",
    "mean_value": "全worldの評価値の平均",
    "spread": "全worldの評価値の最大と最小の差（0以上）",
    "hypothesis_sensitive": "spread が閾値を超えた時true。仮説の取り方で評価が大きく変わる手"
  }
}
*/
struct MoveRobustness {
    std::string action_key;
    double worst_value = 0.0;
    double mean_value = 0.0;
    double spread = 0.0;
    bool hypothesis_sensitive = false;
};

/*
{
  "責務": { "evaluate_move_robustness": "競合する仮説ごとの評価から、頑健な手と仮説に敏感な手を区別する純粋関数" },
  "処理": [
    "worldが空でないこと、仮説IDが一意なこと、行動集合が全worldで同じことを検査する",
    "評価値が全て有限であること、閾値が有限かつ0以上であることを検査する",
    "行動ごとに最悪値、平均、ばらつき（最大と最小の差）を求める",
    "ばらつきが閾値を超える行動を仮説に敏感な手として印を付ける",
    "最悪値の降順、同値は行動ID昇順で並べる"
  ],
  "引数": {
    "worlds": "競合仮説ごとの評価値の一覧",
    "sensitivity_threshold": "仮説に敏感と判定するばらつきの閾値（有限かつ0以上。実測後に定義する）"
  },
  "戻り値": { "ranked": "行動ごとの頑健性の一覧（最悪値の高い手が先頭）" },
  "エラー": { "std::invalid_argument": "worldが空、仮説IDの重複、行動集合の不一致、非有限値、負または非有限の閾値" }
}
*/
std::vector<MoveRobustness> evaluate_move_robustness(const std::vector<WorldScores>& worlds,
                                                     double sensitivity_threshold);

} /* namespace kadoka::rule_belief */
