#pragma once

#include "kadoka/position.hpp"

#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace kadoka::sage_meta {

/* {"責務": {"PositionDiagnosis": "cheap な局面診断"}, "フィールド": {"in_check": "王手されているか", "legal_moves": "合法手数", "checking_moves": "王手の数", "candidate_gap": "主探索の1位と2位の勝率差", "remaining_ms": "残り時間（負なら無制限）"}} */
struct PositionDiagnosis {
    bool in_check = false;
    std::size_t legal_moves = 0;
    std::size_t checking_moves = 0;
    double candidate_gap = 1.0;
    long long remaining_ms = -1;
};

/* {"責務": {"diagnose": "局面の特徴を求める"}, "引数": {"position": "局面"}, "戻り値": ["gap と残り時間を除く診断"]} */
[[nodiscard]] PositionDiagnosis diagnose(const shogi::Position& position);

/* {"責務": {"context_key": "学習 router の局面区分を作る"}, "引数": {"diagnosis": "診断"}, "戻り値": ["区分名"]} */
[[nodiscard]] std::string context_key(const PositionDiagnosis& diagnosis);

/* {"責務": {"ExpertCost": "router が選べる追加 expert"}, "フィールド": {"id": "expert ID", "cost_ms": "見積り費用"}} */
struct ExpertCost {
    std::string id;
    double cost_ms = 1.0;
};

/* {"責務": {"Router": "追加で呼ぶ expert を選ぶ交換可能な境界"}} */
class Router {
  public:
    /* {"責務": {"~Router": "派生クラスを安全に破棄する"}} */
    virtual ~Router() = default;
    /* {"責務": {"name": "router の版名"}, "戻り値": ["名前"]} */
    [[nodiscard]] virtual std::string name() const = 0;
    /* {"責務": {"route": "呼ぶ expert を順に返す"}, "引数": {"diagnosis": "診断", "available": "追加候補"}, "戻り値": ["expert ID の列"]} */
    [[nodiscard]] virtual std::vector<std::string> route(const PositionDiagnosis& diagnosis,
                                                         const std::vector<ExpertCost>& available) const = 0;
};

/*
{"責務": {"FixedRuleRouter": "固定 rule。王手筋があれば solver、候補差が小さければ他の expert を呼ぶ"},
 "フィールド": {"gap_threshold_": "候補差の閾値（仮の値 0.05、#443）"}}
*/
class FixedRuleRouter final : public Router {
  public:
    /* {"責務": {"FixedRuleRouter": "閾値を受け取る"}, "引数": {"gap_threshold": "候補差"}} */
    explicit FixedRuleRouter(double gap_threshold = 0.05); // 仮の値（#443）
    /* {"責務": {"name": "版名"}, "戻り値": ["fixed_rule.v1"]} */
    [[nodiscard]] std::string name() const override;
    /* {"責務": {"route": "rule で選ぶ。費用が残り時間を超える expert は外す"}, "引数": {"diagnosis": "診断", "available": "候補"}, "戻り値": ["ID の列"]} */
    [[nodiscard]] std::vector<std::string> route(const PositionDiagnosis& diagnosis,
                                                 const std::vector<ExpertCost>& available) const override;

  private:
    double gap_threshold_;
};

/* {"責務": {"Counterfactual": "同一局面で expert を変えた反実仮想の1件（#443）"}, "フィールド": {"position_id": "局面", "context": "区分", "expert_id": "expert", "gain": "独立教師で測った改善", "cost_ms": "費用"}} */
struct Counterfactual {
    std::string position_id;
    std::string context;
    std::string expert_id;
    double gain = 0.0;
    double cost_ms = 1.0;
};

/*
{"責務": {"ContextualRouter": "offline の反実仮想（#443）から区分ごとの期待改善を学習し、費用の上限内で選ぶ"},
 "フィールド": {"budget_ms_": "追加費用の上限（0以下なら費用制約なし）", "gains_": "区分→expert→平均改善"}}
*/
class ContextualRouter final : public Router {
  public:
    /*
    {"責務": {"ContextualRouter": "学習する"},
     "処理": ["区分内の全局面で同じ expert 集合が評価された局面だけを使う（選んだ expert だけのログで優劣を付けない）", "expert ごとの平均改善を求める"],
     "引数": {"samples": "学習データ", "budget_ms": "費用上限"}}
    */
    ContextualRouter(const std::vector<Counterfactual>& samples, double budget_ms);
    /* {"責務": {"name": "版名"}, "戻り値": ["contextual.v1 または cost_constrained.v1"]} */
    [[nodiscard]] std::string name() const override;
    /* {"責務": {"route": "期待改善が正の expert を選ぶ。費用制約があれば改善/費用の順に詰める。未知の区分は固定 rule"}, "引数": {"diagnosis": "診断", "available": "候補"}, "戻り値": ["ID の列"]} */
    [[nodiscard]] std::vector<std::string> route(const PositionDiagnosis& diagnosis,
                                                 const std::vector<ExpertCost>& available) const override;

  private:
    double budget_ms_;
    std::map<std::string, std::map<std::string, double>> gains_;
    FixedRuleRouter fallback_;
};

/*
{"責務": {"router_regret": "holdout の反実仮想（#443）で router の選択損失を求める"},
 "処理": ["局面ごとに最良 expert の改善と、選んだ expert の最良改善の差を平均する"],
 "引数": {"router": "比較対象", "holdout": "独立の評価データ", "diagnoses": "局面ごとの診断"},
 "戻り値": ["平均の損失。対象なしは0"]}
*/
[[nodiscard]] double router_regret(const Router& router, const std::vector<Counterfactual>& holdout,
                                   const std::map<std::string, PositionDiagnosis>& diagnoses);

/* {"責務": {"Ablation": "部品1つの限界寄与"}, "フィールド": {"part": "部品", "contribution": "全体 − 除外時", "keep": "寄与が正なら true"}} */
struct Ablation {
    std::string part;
    double contribution = 0.0;
    bool keep = false;
};

/* {"責務": {"ablate": "部品を1つずつ外して寄与を測る"}, "引数": {"parts": "部品集合", "evaluate": "集合の強さを返す同一条件の評価"}, "戻り値": ["部品ごとの寄与"]} */
[[nodiscard]] std::vector<Ablation> ablate(const std::set<std::string>& parts,
                                           const std::function<double(const std::set<std::string>&)>& evaluate);

} // namespace kadoka::sage_meta
