#pragma once

// 大工の血税の手の選択（RouteGain・突破・戦術の守り・動的再計画）と、#323 向けの道路 overlay の JSON。

#include "kadoka/attack_route/core_bridge.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::attack_route {

// 手の選択の版（trace と overlay に入れる）。
inline constexpr const char* kSelectorVersion = "attack_route_selector_v1";

/* {"責務": {"SelectorConfig": "手の選択の設定を保持する"}, "フィールド": {"options": "工事費の設定（重みと目標の費用を含む）", "lambda": "RouteGain の重み", "mu": "突破の重み", "guard_weight": "戦術の守り（駒を取られる損）の重み", "route_switch_cost": "工事現場を変える費用", "alternatives": "代替路を含めて trace に残す路の本数", "max_candidates": "調べる合法手の上限（0は全て）", "seed": "同点の手を選ぶ種"}, "補足": ["重みと費用は実測前の仮値（#377）"]} */
struct SelectorConfig {
    BridgeOptions options;
    double lambda = 1.0;            // 仮値 #377
    double mu = 1.0;                // 仮値 #377
    double guard_weight = 0.5;      // 仮値 #377
    double route_switch_cost = 1.0; // 仮値 #377
    std::size_t alternatives = 3;
    std::size_t max_candidates = 0;
    std::uint64_t seed = 0;
};

/* {"責務": {"default_selector_config": "工事費の重み・王手と網の目標を有効にした既定の設定を返す"}, "戻り値": {"config": "既定の設定"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] SelectorConfig default_selector_config();

/* {"責務": {"StopReason": "手の選択が終わった理由を表す"}, "処理": ["なし（列挙体）"]} */
enum class StopReason {
    Completed,
    BudgetExhausted,
    Cancelled,
    NoLegalMoves,
    ImmediateMate,
};

/* {"責務": {"CandidateTrace": "候補手1つの評価の内訳を保持する"}, "フィールド": {"move": "合法手", "route_cost_after": "指した後の実効の工事費", "route_gain": "指す前との差", "breakthrough": "路の障害物を取る・王手なら正", "tactical_guard": "駒を取られる損（0以下）", "score": "合計"}} */
struct CandidateTrace {
    shogi::Move move;
    double route_cost_after = 0.0;
    double route_gain = 0.0;
    double breakthrough = 0.0;
    double tactical_guard = 0.0;
    double score = 0.0;
};

/* {"責務": {"RouteDetail": "路1本と、辺ごとの費用・ボトルネック・路上の障害物を保持する"}, "フィールド": {"route": "攻撃路", "edge_costs": "路の辺の順の費用", "bottleneck": "最も高い工事の辺", "obstacles": "路の上の相手駒"}} */
struct RouteDetail {
    PieceRoute route;
    std::vector<EdgeCost> edge_costs;
    std::optional<Bottleneck> bottleneck;
    std::vector<Obstacle> obstacles;
};

/* {"責務": {"DecisionTrace": "1手の選択の根拠を保持する"}, "フィールド": {"seed": "種", "attacker": "攻撃する側", "route_cost_before": "指す前の実効の工事費", "switched": "工事現場を変えたか", "goals": "相手玉の目標の列", "routes": "先頭が採用中の路、続きが代替路", "candidates": "調べた候補", "chosen": "選んだ候補の添字"}} */
struct DecisionTrace {
    std::uint64_t seed = 0;
    shogi::Color attacker = shogi::Color::Black;
    double route_cost_before = 0.0;
    bool switched = false;
    std::vector<GoalTarget> goals;
    std::vector<RouteDetail> routes;
    std::vector<CandidateTrace> candidates;
    std::optional<std::size_t> chosen;
};

/* {"責務": {"Decision": "選んだ手・停止理由・根拠を保持する"}, "フィールド": {"move": "選んだ手（無ければ nullopt）", "stop": "停止理由", "trace": "根拠"}} */
struct Decision {
    std::optional<shogi::Move> move;
    StopReason stop = StopReason::Completed;
    DecisionTrace trace;
};

/* {"責務": {"AttackRoutePlanner": "毎手、盤面から路を作り直し、工事費を最も減らす手を選ぶ（receding horizon）"}, "フィールド": {"config_": "設定", "previous_": "直前に採用した路"}, "処理": ["1: 全ての攻撃駒の路を作り直す", "2: 直前の路が切替費用以内なら残す", "3: 合法手を RouteGain・突破・守りで評価して最良を選ぶ"], "副作用": "previous_ を更新する", "エラー": "不正な設定で invalid_argument"} */
class AttackRoutePlanner {
  public:
    /* {"責務": {"AttackRoutePlanner": "設定を検査して保持する"}, "引数": {"config": "設定"}, "副作用": "なし", "エラー": "重み・切替費用が負か非有限、alternatives が0なら invalid_argument"} */
    explicit AttackRoutePlanner(SelectorConfig config);

    /* {"責務": {"decide": "手番側を攻撃側として1手を選ぶ"}, "処理": ["1: 合法手が無ければ NoLegalMoves", "2: 取消済みなら手を返さず Cancelled", "3: 詰ませる手があれば ImmediateMate", "4: 上限か取消で打ち切った時は調べた中の最良を返す"], "引数": {"position": "局面", "cancel": "取消の旗（nullptr 可）"}, "戻り値": {"decision": "手・停止理由・根拠"}, "副作用": "採用した路を覚える", "エラー": "不正な費用で invalid_argument"} */
    [[nodiscard]] Decision decide(const shogi::Position& position, const std::atomic<bool>* cancel = nullptr);

    /* {"責務": {"reset": "対局の開始に向けて直前の路を忘れる"}, "副作用": "previous_ が空になる", "エラー": "なし"} */
    void reset() noexcept {
        previous_.reset();
    }

  private:
    SelectorConfig config_;
    std::optional<PieceRoute> previous_;
};

/* {"責務": {"build_route_overlay_json": "#323 の盤面の道路 overlay に渡す JSON を作る"}, "処理": ["1: 版・目標・路（費用の内訳・辺ごとの費用・色分け用の強度・ボトルネック・障害物）を書く", "2: 候補手ごとの RouteGain と指した後の費用（preview）を書く", "3: 記録があれば PaidBloodTax を書く"], "引数": {"trace": "選択の根拠", "ledger": "血税の記録（nullptr なら null）"}, "戻り値": {"json": "UTF-8 の JSON 文字列。升は段*9+筋（0始まり）で、81は持駒"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::string build_route_overlay_json(const DecisionTrace& trace, const BloodTaxLedger* ledger = nullptr);

} // namespace kadoka::attack_route
