#pragma once

#include "kadoka/plan_consistency/plan_session.hpp"

namespace kadoka::plan_consistency {

/* {"責務": {"handcrafted_templates": "最初の PlanGenerator が使う手書きの戦略テンプレート（Issue #375 の例の7件）を返す"}, "戻り値": {"templates": "テンプレート"}, "補足": ["事実の名前を Core（#217）の盤面から作る接続は未実装。価値と想定寿命は仮の値 #375"]} */
[[nodiscard]] std::vector<PlanTemplate> handcrafted_templates();

/* {"責務": {"build_grand_plan": "計画の識別子の順から GrandPlan を作る"}, "処理": ["各計画を候補の実現度で作る。候補に無い計画は確信度0にする", "現在の計画は最初の実行可能な計画にする"], "引数": {"grand_id": "上位計画の識別子", "objective": "目的", "plan_ids": "実行順の計画の識別子", "templates": "テンプレート", "facts": "局面の事実", "start_ply": "手数"}, "戻り値": {"hierarchy": "階層計画。実行可能な計画が無ければ値なし"}, "エラー": ["未知の識別子や契約違反は invalid_argument"]} */
[[nodiscard]] std::optional<HierarchicalPlan>
build_grand_plan(const std::string& grand_id, const std::string& objective, std::span<const std::string> plan_ids,
                 std::span<const PlanTemplate> templates, const PositionFacts& facts, std::int32_t start_ply);

/* {"責務": {"advance_grand_plan": "現在の計画の中間目標が全て達成なら次の計画へ進める"}, "引数": {"hierarchy": "階層計画"}, "戻り値": {"hierarchy": "進めた結果。未達か最後の計画なら同じ内容"}, "エラー": ["契約違反は invalid_argument"]} */
[[nodiscard]] HierarchicalPlan advance_grand_plan(const HierarchicalPlan& hierarchy);

/* {"責務": {"PureReference": "Pure/Reference（#317）の1件。技法を1つだけ働かせる設定"}, "フィールド": {"name": "機械名", "config": "対局内の設定", "hierarchical": "GrandPlan を使う"}} */
struct PureReference {
    std::string_view name;
    SessionConfig config;
    bool hierarchical = false;
};

/* {"責務": {"pure_references": "Issue #375 の Pure/Reference の6件を返す"}, "戻り値": {"references": "6件"}, "補足": ["Registry への登録は未接続（#317）"]} */
[[nodiscard]] std::array<PureReference, 6> pure_references();

/* {"責務": {"AntiCommitmentScenario": "計画を読んで対策する相手の合成場面。値は仮の値 #375"}, "フィールド": {"plies": "手数", "counter_ply": "対策を始める手番", "plan_bonus_cp": "計画の手の盤面の見かけの不足", "counter_loss_cp": "対策後に計画の手が実際に失う値", "evidence_per_ply": "対策後の1手の反証の増分"}} */
struct AntiCommitmentScenario {
    std::size_t plies = 12;         // 仮の値 #375
    std::size_t counter_ply = 4;    // 仮の値 #375
    double plan_bonus_cp = 10.0;    // 仮の値 #375
    double counter_loss_cp = 200.0; // 仮の値 #375
    double evidence_per_ply = 0.6;  // 仮の値 #375
};

/* {"責務": {"AntiCommitmentResult": "合成場面の結果"}, "フィールド": {"stubbornness_loss_cp": "対策後に失った値の合計", "exploited_plies": "対策された計画の手を指した回数", "metrics": "計画の追従の指標"}} */
struct AntiCommitmentResult {
    double stubbornness_loss_cp = 0.0;
    std::size_t exploited_plies = 0;
    TrajectoryMetrics metrics;
};

/* {"責務": {"run_anti_commitment": "合成場面で設定を動かし、方針固定を突かれた損失を測る"}, "処理": ["毎手、計画の手と最善の手の2候補を与える", "対策の手番以降は計画の手の評価を下げ、指せば反証を加える"], "引数": {"config": "対局内の設定", "scenario": "場面"}, "戻り値": {"result": "結果（決定的）"}, "エラー": ["契約違反は invalid_argument"]} */
[[nodiscard]] AntiCommitmentResult run_anti_commitment(const SessionConfig& config,
                                                       const AntiCommitmentScenario& scenario);

} // namespace kadoka::plan_consistency
