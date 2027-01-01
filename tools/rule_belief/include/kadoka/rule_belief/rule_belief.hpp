#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::rule_belief {

/*
{
  "責務": { "HypothesisStatus": "ルール命題の確定・未確定・競合の状態を表す" },
  "値": {
    "Uncertain": "証拠が不足している",
    "Confirmed": "支持が十分で反例が無く、前提も全て確定している",
    "Contested": "反例を含み、予測と食い違っている"
  }
}
*/
enum class HypothesisStatus { Uncertain, Confirmed, Contested };

/*
{
  "責務": { "BeliefPolicy": "命題の確定と再学習の閾値を保持する。値は設定値で、実測後に定義する" },
  "フィールド": {
    "min_support": "確定に必要な最小支持件数",
    "confirm_confidence": "確定に必要な信頼度の下限",
    "reopen_contradictions": "反例がこの件数に達すると命題を未確定へ戻す件数"
  }
}
*/
struct BeliefPolicy {
    std::size_t min_support = 5;           /* #330 初期値。実測後に定義する */
    double confirm_confidence = 0.8;       /* #330 初期値。実測後に定義する */
    std::size_t reopen_contradictions = 3; /* #330 初期値。実測後に定義する */
};

/*
{
  "責務": { "RuleHypothesis": "1つのルール命題の証拠と前提関係を保持する" },
  "フィールド": {
    "id": "一意な命題ID",
    "kind": "legality / transition / terminal のいずれか",
    "depends_on": "前提となる登録済みの命題ID",
    "support": "予測と観測が一致した件数",
    "contradictions": "予測と観測が食い違った件数（再学習で0に戻る）",
    "reopen_count": "反例蓄積で未確定へ戻された回数"
  }
}
*/
struct RuleHypothesis {
    std::string id;
    std::string kind;
    std::vector<std::string> depends_on;
    std::size_t support = 0;
    std::size_t contradictions = 0;
    std::size_t reopen_count = 0;
};

/*
{
  "責務": { "PredictionFeedback": "1局面1手について、各命題の予測と環境の実際の合法性を結びつける" },
  "フィールド": {
    "sample_id": "観測サンプルID",
    "state_key": "局面の識別子",
    "action_key": "行動の識別子",
    "observed_legal": "環境が返した合法性",
    "predicted_legal": "命題IDから予測合法性への対応"
  }
}
*/
struct PredictionFeedback {
    std::string sample_id;
    std::string state_key;
    std::string action_key;
    bool observed_legal = false;
    std::map<std::string, bool> predicted_legal;
};

/*
{
  "責務": { "Counterexample": "予測と環境feedbackが食い違った最重要サンプルを表す" },
  "フィールド": {
    "sample_id": "元の観測サンプルID",
    "state_key": "局面",
    "action_key": "行動",
    "hypothesis_id": "食い違った命題ID",
    "predicted": "命題の予測値",
    "observed": "環境の実際の値"
  }
}
*/
struct Counterexample {
    std::string sample_id;
    std::string state_key;
    std::string action_key;
    std::string hypothesis_id;
    bool predicted = false;
    bool observed = false;
};

/*
{
  "責務": { "RuleBeliefGraph": "命題同士の前提関係と証拠を保持し、確定・未確定・競合を判定する" },
  "処理": [
    "命題を前提付きで登録する",
    "支持と反例で証拠を更新する",
    "反例が閾値に達した命題を未確定へ戻して再学習させる"
  ],
  "フィールド": {
    "policy_": "確定と再学習の閾値",
    "hypotheses_": "命題IDから命題への対応（昇順で走査するため std::map を使う）"
  }
}
*/
class RuleBeliefGraph {
  public:
    /*
    {
      "責務": { "RuleBeliefGraph": "方針を設定して空のgraphを作る" },
      "引数": { "policy": "確定と再学習の閾値" }
    }
    */
    explicit RuleBeliefGraph(BeliefPolicy policy = {});

    /*
    {
      "責務": { "add_hypothesis": "命題を登録する。前提は既に登録済みのものだけを認める" },
      "処理": [
        "IDが空または重複ならエラーにする",
        "未登録の前提があればエラーにする",
        "命題を登録する"
      ],
      "引数": { "hypothesis": "登録する命題" },
      "エラー": { "std::invalid_argument": "空ID、重複ID、未登録の前提" }
    }
    */
    void add_hypothesis(RuleHypothesis hypothesis);

    /*
    {
      "責務": { "record_support": "予測と観測が一致した件数を1増やす" },
      "処理": ["命題を探す", "supportを1増やす"],
      "引数": { "id": "命題ID" },
      "エラー": { "std::out_of_range": "未登録のID" }
    }
    */
    void record_support(const std::string& id);

    /*
    {
      "責務": { "record_contradiction": "予測と観測が食い違った件数を1増やし、閾値に達したら命題を未確定へ戻す" },
      "処理": [
        "命題を探す",
        "contradictionsを1増やす",
        "閾値に達したら支持と反例を0に戻し、reopen_countを1増やす"
      ],
      "引数": { "id": "命題ID" },
      "エラー": { "std::out_of_range": "未登録のID" }
    }
    */
    void record_contradiction(const std::string& id);

    /*
    {
      "責務": { "confidence": "Beta(1,1)事前分布の事後平均として信頼度を返す" },
      "処理": ["(support+1)/(support+contradictions+2) を計算する"],
      "引数": { "id": "命題ID" },
      "戻り値": { "confidence": "0より大きく1未満の値" },
      "エラー": { "std::out_of_range": "未登録のID" }
    }
    */
    double confidence(const std::string& id) const;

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
    HypothesisStatus status(const std::string& id) const;

    /*
    {
      "責務": { "hypothesis": "登録済み命題の現在の内容を参照で返す" },
      "引数": { "id": "命題ID" },
      "戻り値": { "hypothesis": "登録済み命題への参照" },
      "エラー": { "std::out_of_range": "未登録のID" }
    }
    */
    const RuleHypothesis& hypothesis(const std::string& id) const;

    /*
    {
      "責務": { "ids": "登録済みの命題IDを昇順で列挙する（処理順を決定的にするため）" },
      "戻り値": { "ids": "昇順の命題ID一覧" }
    }
    */
    std::vector<std::string> ids() const;

    /*
    {
      "責務": { "policy": "登録時の閾値を参照で返す" },
      "戻り値": { "policy": "登録時の方針" }
    }
    */
    const BeliefPolicy& policy() const;

  private:
    BeliefPolicy policy_;
    std::map<std::string, RuleHypothesis> hypotheses_;
};

/*
{
  "責務": { "apply_feedback": "予測と環境の結果を比較して証拠を更新し、食い違った命題を反例として返す" },
  "処理": [
    "予測の命題IDを昇順に処理する",
    "一致ならsupportを増やす",
    "不一致ならcontradictionを増やし反例に入れる"
  ],
  "引数": {
    "graph": "更新対象のgraph",
    "feedback": "予測と環境の結果"
  },
  "戻り値": { "counterexamples": "不一致だった反例の一覧（命題ID昇順）" },
  "エラー": { "std::out_of_range": "予測に未登録の命題が含まれる" }
}
*/
std::vector<Counterexample> apply_feedback(RuleBeliefGraph& graph, const PredictionFeedback& feedback);

/*
{
  "責務": { "nearby_counterfactuals": "反例の近傍にある反事実の行動を近い順に選ぶ" },
  "処理": [
    "元の行動と同じ行動を除外する",
    "距離と行動IDの昇順に並べる",
    "先頭count件を返す"
  ],
  "引数": {
    "original_action": "反例の行動",
    "neighbors": "行動IDと距離の組（距離は呼び出し側が計算する非負の値）",
    "count": "返す最大件数"
  },
  "戻り値": { "actions": "近い順の行動ID一覧" },
  "エラー": { "std::invalid_argument": "負の距離を含む" }
}
*/
std::vector<std::string> nearby_counterfactuals(const std::string& original_action,
                                                const std::vector<std::pair<std::string, int>>& neighbors,
                                                std::size_t count);

/*
{
  "責務": { "CompiledRuleSet": "確定命題を高速な合法性フィルタへ変換した結果を保持する" },
  "フィールド": {
    "programs": "命題IDから行動の合法性を返す関数",
    "uncovered_ids": "同じkindだが確定していない、または関数が無い命題ID"
  }
}
*/
struct CompiledRuleSet {
    std::map<std::string, std::function<bool(const std::string&)>> programs;
    std::vector<std::string> uncovered_ids;
};

/*
{
  "責務": { "compile_confirmed": "指定kindの確定命題だけを、対応する関数とともにコンパイルする" },
  "処理": [
    "kindが一致する命題を昇順に走査する",
    "確定かつ関数ありならprogramsへ入れる",
    "それ以外はuncovered_idsへ入れる"
  ],
  "引数": {
    "graph": "命題graph",
    "kind": "対象のkind",
    "implementations": "命題IDから合法性判定関数への対応"
  },
  "戻り値": { "compiled": "コンパイル結果" }
}
*/
CompiledRuleSet
compile_confirmed(const RuleBeliefGraph& graph, const std::string& kind,
                  const std::map<std::string, std::function<bool(const std::string&)>>& implementations);

/*
{
  "責務": { "filter_legal": "コンパイル済み命題で行動の合法性を判定する。判断できない時はnulloptを返し、呼び出し側が正式なエンジンへ戻す" },
  "処理": [
    "いずれかの関数が違法と判定すればfalseを返す",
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
std::optional<bool> filter_legal(const CompiledRuleSet& compiled, const std::string& action_key);

} /* namespace kadoka::rule_belief */
