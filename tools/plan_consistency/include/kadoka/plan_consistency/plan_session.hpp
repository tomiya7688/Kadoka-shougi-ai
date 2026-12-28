#pragma once

#include "kadoka/plan_consistency/plan_consistency.hpp"

#include <array>
#include <optional>
#include <string_view>

namespace kadoka::plan_consistency {

/* {"責務": {"SessionConfig": "対局内の計画の進め方の設定"}, "フィールド": {"score": "候補手の重み", "commitment": "Commitment の更新係数", "revision_threshold": "反証の改訂閾値", "emergency_threshold_cp": "大駒損の緊急閾値", "allow_revision": "反証による改訂を許す", "commitment_scaling": "改訂閾値を Commitment で (0.5 + commitment) 倍する", "emergency_guard": "緊急時に盤面の評価値だけで選ぶ"}} */
struct SessionConfig {
    ScoreParams score;
    CommitmentParams commitment;
    double revision_threshold = kReferenceRevisionThreshold;
    double emergency_threshold_cp = kReferenceMajorLossThresholdCp;
    bool allow_revision = true;
    bool commitment_scaling = true;
    bool emergency_guard = true;
};

/* {"責務": {"TurnCandidate": "1つの合法手についての呼び出し側の見積もり"}, "フィールド": {"move": "着手の表記", "board_value": "盤面の評価値", "effect": "現在の計画への寄与", "next_effect": "代わりの計画への寄与", "switch_cost": "この手で現在の計画から外れる費用"}} */
struct TurnCandidate {
    std::string move;
    double board_value = 0.0;
    CandidateEffect effect;
    CandidateEffect next_effect;
    SwitchCostParts switch_cost;
};

/* {"責務": {"Alternative": "代わりの計画の提案"}, "フィールド": {"plan": "代わりの計画", "margin": "盤面の利得（0以上）", "cost": "乗り換えの費用"}} */
struct Alternative {
    PlanState plan;
    double margin = 0.0;
    SwitchCostParts cost;
};

/* {"責務": {"Turn": "1手番の入力"}, "フィールド": {"candidates": "合法手の見積もり（終局では空）", "alternative": "代わりの計画（無い場合あり）", "emergency": "緊急局面の事実", "cancelled": "取消の要求"}} */
struct Turn {
    std::vector<TurnCandidate> candidates;
    std::optional<Alternative> alternative;
    EmergencyFacts emergency;
    bool cancelled = false;
};

/* {"責務": {"StopReason": "手番の停止理由"}} */
enum class StopReason { Chosen, Cancelled, NoCandidates };

/* {"責務": {"RevisionReason": "計画を変えた理由（達成・継続不能・反証・緊急を区別する）"}} */
enum class RevisionReason { None, Completed, Infeasible, Evidence, Emergency };

/* {"責務": {"Decision": "decide の結果。commit するまで状態は変わらない"}, "フィールド": {"stop": "停止理由", "index": "選んだ候補の添字", "move": "着手", "score": "候補のスコア", "consistency": "選んだ手の一貫性", "tag": "着手の tag", "reason": "改訂の理由", "next_plan": "改訂後の計画", "abandoned_investment": "改訂で放棄した準備", "emergency": "緊急局面か", "ply": "判断した手番の番号"}} */
struct Decision {
    StopReason stop = StopReason::NoCandidates;
    std::size_t index = 0;
    std::string move;
    double score = 0.0;
    double consistency = 0.0;
    MoveTag tag = MoveTag::Neutral;
    RevisionReason reason = RevisionReason::None;
    std::optional<PlanState> next_plan;
    double abandoned_investment = 0.0;
    bool emergency = false;
    std::size_t ply = 0;
};

/* {"責務": {"Outcome": "実際に指した後の観測（相手の応手を含む）"}, "フィールド": {"achieved_subgoals": "達成した中間目標の識別子", "evidence_for": "支持の増分", "evidence_against": "反証の増分", "opponent_resistance": "相手の対策の強さ（0〜1）", "tactical_refutation": "戦術的反証", "eval_drop_cp": "評価値の低下", "infeasible": "計画が継続不能になった"}} */
struct Outcome {
    std::vector<std::string> achieved_subgoals;
    double evidence_for = 0.0;
    double evidence_against = 0.0;
    double opponent_resistance = 0.0;
    bool tactical_refutation = false;
    double eval_drop_cp = 0.0;
    bool infeasible = false;
};

/* {"責務": {"PlyRecord": "実着手1手の記録（timeline・dataset・指標の元）"}, "フィールド": {"ply": "手番の番号", "plan_id": "この手で従った計画", "move": "着手", "tag": "着手の tag", "reason": "改訂の理由", "consistency": "一貫性", "progress": "手の後の進捗", "commitment": "手の後の Commitment", "abandoned_investment": "放棄した準備"}} */
struct PlyRecord {
    std::size_t ply = 0;
    std::string plan_id;
    std::string move;
    MoveTag tag = MoveTag::Neutral;
    RevisionReason reason = RevisionReason::None;
    double consistency = 0.0;
    double progress = 0.0;
    double commitment = 0.0;
    double abandoned_investment = 0.0;
};

/* {"責務": {"classify_move_tag": "寄与の成分と改訂・緊急の有無から着手の tag を決める"}, "処理": ["緊急、改訂、矛盾が前進の和を超える、目的か中間目標の前進、陣形か準備の寄与、中立の順で判定する"], "引数": {"effect": "着手の寄与", "revised": "この手で改訂した", "emergency": "緊急局面"}, "戻り値": {"tag": "着手の tag"}, "エラー": ["成分が範囲外なら invalid_argument"]} */
[[nodiscard]] MoveTag classify_move_tag(const CandidateEffect& effect, bool revised, bool emergency);

/* {"責務": {"PlanSession": "対局内の計画を保持し、実着手だけで状態を進める（探索枝は decide が const のため隔離される）"}} */
class PlanSession {
  public:
    /* {"責務": {"PlanSession": "設定と最初の計画で開始する"}, "引数": {"config": "設定", "initial": "最初の計画"}, "エラー": ["計画が契約に反すれば invalid_argument"]} */
    PlanSession(SessionConfig config, PlanState initial);

    /* {"責務": {"decide": "状態を変えずに改訂の判定と候補手の選択を行う"}, "処理": ["取消と空の候補は停止理由を返す", "達成・継続不能・反証（緊急）の順で改訂を判定する", "一貫性と費用を含むスコアで選ぶ。同点は先の候補"], "引数": {"turn": "手番の入力"}, "戻り値": {"decision": "判断の結果"}, "エラー": ["入力が範囲外なら invalid_argument"]} */
    [[nodiscard]] Decision decide(const Turn& turn) const;

    /* {"責務": {"commit": "実際に指した手の判断と観測を状態へ反映して記録する"}, "処理": ["改訂があれば反映する", "中間目標・進捗・証拠・Commitment を更新する"], "引数": {"decision": "直前の decide の結果", "outcome": "観測"}, "副作用": ["計画の状態と記録を更新する"], "エラー": ["着手が無い判断や古い判断は logic_error、観測が範囲外なら invalid_argument（状態は変えない）"]} */
    void commit(const Decision& decision, const Outcome& outcome);

    /* {"責務": {"plan": "現在の計画を返す"}, "戻り値": {"plan": "現在の計画"}} */
    [[nodiscard]] const PlanState& plan() const {
        return plan_;
    }

    /* {"責務": {"records": "実着手の記録を返す"}, "戻り値": {"records": "記録の列"}} */
    [[nodiscard]] const std::vector<PlyRecord>& records() const {
        return records_;
    }

  private:
    SessionConfig config_;
    PlanState plan_;
    bool infeasible_ = false;
    std::vector<PlyRecord> records_;
};

/* {"責務": {"TrajectoryMetrics": "1局の計画の追従の指標"}, "フィールド": {"coherence": "tag の集計", "average_plan_duration": "区間の平均の手数", "plan_completion_rate": "採用した区間のうち進捗1で終えた割合", "justified_revision_rate": "区間の切り替えのうち理由の記録がある割合", "unnecessary_switch_rate": "切り替えのうち2区間前の計画へ戻った割合", "abandoned_investment": "放棄した準備の合計"}} */
struct TrajectoryMetrics {
    CoherenceSummary coherence;
    double average_plan_duration = 0.0;
    double plan_completion_rate = 0.0;
    double justified_revision_rate = 0.0;
    double unnecessary_switch_rate = 0.0;
    double abandoned_investment = 0.0;
};

/* {"責務": {"measure_trajectory": "記録の列から指標を求める"}, "引数": {"records": "記録の列"}, "戻り値": {"metrics": "指標（空なら全て0）"}} */
[[nodiscard]] TrajectoryMetrics measure_trajectory(std::span<const PlyRecord> records);

/* {"責務": {"render_timeline": "計画の区間と改訂・緊急を文字の timeline にする（#323 の表示へ渡す元）"}, "処理": ["区間ごとに1行にし、開始手数分の空白と手数分の = を置く", "改訂の理由と緊急の手数を添える"], "引数": {"records": "記録の列"}, "戻り値": {"text": "複数行の文字列"}} */
[[nodiscard]] std::string render_timeline(std::span<const PlyRecord> records);

/* {"責務": {"plan_segment_dataset": "記録を計画の区間番号つきの JSON Lines にする（plan segmentation dataset）"}, "引数": {"game_id": "対局の識別子（空不可）", "records": "記録の列"}, "戻り値": {"jsonl": "1手1行の JSON"}, "エラー": ["game_id が空なら invalid_argument"]} */
[[nodiscard]] std::string plan_segment_dataset(std::string_view game_id, std::span<const PlyRecord> records);

} // namespace kadoka::plan_consistency
