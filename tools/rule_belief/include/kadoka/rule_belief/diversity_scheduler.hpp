#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace kadoka::rule_belief {

/*
{
  "責務": { "OpponentCandidate": "相手候補の多様性指標を保持する。レーティングは入力に含めない" },
  "フィールド": {
    "id": "相手ID",
    "held_out": "未見の評価用相手ならtrue。学習の選択から除外する",
    "rule_novelty など7指標": "それぞれ [0,1] の値"
  }
}
*/
struct OpponentCandidate {
    std::string id;
    bool held_out = false;
    double rule_novelty = 0.0;
    double state_novelty = 0.0;
    double action_novelty = 0.0;
    double hypothesis_disagreement = 0.0;
    double rare_rule_activation = 0.0;
    double strategic_usefulness = 0.0;
    double style_diversity = 0.0;
};

/*
{
  "責務": { "DiversityWeights": "多様性指標の重みを保持する" },
  "フィールド": { "各指標の重み": "0以上の有限値。合計は正であること" }
}
*/
struct DiversityWeights {
    double rule_novelty = 1.0;
    double state_novelty = 1.0;
    double action_novelty = 1.0;
    double hypothesis_disagreement = 1.0;
    double rare_rule_activation = 1.0;
    double strategic_usefulness = 1.0;
    double style_diversity = 1.0;
};

/*
{
  "責務": { "diversity_score": "相手候補の多様性指標を重み付き平均で1つの値にする" },
  "処理": [
    "重みを検査する",
    "各指標の範囲を検査する",
    "重み付き和を重みの合計で割る"
  ],
  "引数": {
    "candidate": "相手候補",
    "weights": "指標の重み"
  },
  "戻り値": { "score": "[0,1] の多様性スコア" },
  "エラー": { "std::invalid_argument": "指標が[0,1]外または非有限、重みが負・非有限・合計0" }
}
*/
double diversity_score(const OpponentCandidate& candidate, const DiversityWeights& weights);

/*
{
  "責務": { "schedule_opponents": "学習用の相手を多様性スコアの高い順に選ぶ。未見の相手は選ばない" },
  "処理": [
    "held_outを除いた候補を集める",
    "スコア降順、同値はID昇順で並べる",
    "先頭count件のIDを返す"
  ],
  "引数": {
    "candidates": "相手候補一覧",
    "weights": "指標の重み",
    "count": "選ぶ件数"
  },
  "戻り値": { "ids": "選ばれた相手IDの一覧。学習用候補が少なければ候補数まで" },
  "エラー": { "std::invalid_argument": "countが0、または指標・重みが不正" }
}
*/
std::vector<std::string> schedule_opponents(const std::vector<OpponentCandidate>& candidates,
                                            const DiversityWeights& weights, std::size_t count);

} /* namespace kadoka::rule_belief */
