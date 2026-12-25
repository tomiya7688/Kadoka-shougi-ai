#pragma once

/*
{
  "責務": {
    "fate_graph": "相手の望ましい未来（FutureGoal）と、その前提条件（FateNode・FateEdge）の依存グラフを表し、共有依存・臨界度・前提破壊の得点・予算つきの着手選択を、標準ライブラリだけの純粋関数として提供する"
  },
  "依存": ["標準ライブラリのみ"],
  "補足": [
    "局面からの未来事象の検出、前提の抽出、反事実の探索は含まない。呼び出し側が Core と探索から作って渡す（未実装、依存: 探索・Core 接続の後続単位）",
    "未証明の辺を証明済みとして扱わない。共有依存は辺の状態に関係なく数え、未証明の辺の数は別に報告する"
  ]
}
*/

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace kadoka::fate {

// 前提ノードの識別子。グラフ内で一意であること
using FateNodeId = std::uint32_t;

/*
{
  "責務": { "FutureEventType": "相手の望ましい未来の種類（v0 の対象8種）を表す" },
  "補足": ["v0 の対象は詰み・玉周辺への侵入・大きな駒得・成り・筋の開通・突破・要所の占有・玉の逃げ道の除去"]
}
*/
enum class FutureEventType : std::uint8_t {
    MateAttack,
    KingZoneInvasion,
    MajorMaterialGain,
    Promotion,
    LineOpening,
    Breakthrough,
    ImportantSquareOccupation,
    EscapeSquareRemoval,
};

/*
{
  "責務": { "FateNodeType": "前提ノードの種類（v0 の7種）を表す" }
}
*/
enum class FateNodeType : std::uint8_t {
    SquareControl,
    PiecePresence,
    PieceAbsence,
    OpenLine,
    MaterialResource,
    PromotionAccess,
    KingEscapeRemoved,
};

/*
{
  "責務": { "FateEdgeStatus": "前提の辺が証明されているかを表す" },
  "補足": [
    "Unproven は因果の相関からの推定にとどまる辺で、証明済みとは扱わない",
    "Proven は反事実の確認などで前提の必要性が確かめられた辺"
  ]
}
*/
enum class FateEdgeStatus : std::uint8_t {
    Unproven,
    Proven,
};

/*
{
  "責務": { "FateJoin": "同じ結果ノードへ入る前提の辺が、全部必要（And）か代替の組（Or）かを表す" },
  "補足": [
    "And の辺は全部必要。Or の辺は同じ結果ノードへ入る Or の辺の組の、どれか1つが成立すれば足りる",
    "有効な Or の辺が2本以上ある組の前提は、共有依存として数えない（1つを壊しても結果は残るため）",
    "有効な Or の辺が1本だけなら And と同じに扱う（決定の根拠は設計書 FATE_GRAPH_V1.md の AND/OR の節）"
  ]
}
*/
enum class FateJoin : std::uint8_t {
    And,
    Or,
};

/*
{
  "責務": { "FateNode": "相手の未来を成立させる前提条件の1つを表す" },
  "フィールド": {
    "id": "前提の識別子",
    "type": "前提の種類",
    "necessity": "その未来に必要な度合い（0以上1以下）",
    "damage": "成立した場合の危険の大きさ（0以上の有限値）",
    "confidence": "この前提の推定の確からしさ（0以上1以下）",
    "destroy_cost": "今こちらがこの前提を壊す費用（0以上の有限値）"
  },
  "補足": ["共有依存（SharedDependency）は保持せず、evaluate_criticality が辺から計算する"]
}
*/
struct FateNode {
    FateNodeId id{0};
    FateNodeType type{FateNodeType::SquareControl};
    double necessity{0.0};
    double damage{0.0};
    double confidence{0.0};
    double destroy_cost{0.0};
};

/*
{
  "責務": { "FateEdge": "前提ノードから結果ノードへの依存の辺を表す" },
  "フィールド": {
    "prerequisite": "前提側のノードの識別子",
    "consequence": "結果側のノードの識別子",
    "dependency_strength": "依存の強さ（0以上1以下）。0 の辺は依存として数えない",
    "status": "辺が証明されているかの状態",
    "join": "この辺が全部必要（And、既定）か代替の組の1つ（Or）か。#387 の AND/OR の決定による"
  }
}
*/
struct FateEdge {
    FateNodeId prerequisite{0};
    FateNodeId consequence{0};
    double dependency_strength{1.0};
    FateEdgeStatus status{FateEdgeStatus::Unproven};
    FateJoin join{FateJoin::And};
};

/*
{
  "責務": { "FutureGoal": "相手の望ましい未来1件を、その成立を表すノードとして表す" },
  "フィールド": {
    "goal_id": "未来の識別子",
    "event_type": "未来事象の種類",
    "root": "未来事象を表すノードの識別子。前提はここへ辺をたどって結ばれる"
  }
}
*/
struct FutureGoal {
    std::uint32_t goal_id{0};
    FutureEventType event_type{FutureEventType::MateAttack};
    FateNodeId root{0};
};

/*
{
  "責務": { "FateGraph": "相手の未来と前提条件の依存グラフを保持する" },
  "フィールド": {
    "nodes": "前提ノードと未来ノードの一覧",
    "edges": "前提から結果への依存の辺の一覧",
    "goals": "相手の未来の一覧"
  },
  "補足": ["グラフは有向非巡回（DAG）であること。検査は validate_fate_graph が行う"]
}
*/
struct FateGraph {
    std::vector<FateNode> nodes;
    std::vector<FateEdge> edges;
    std::vector<FutureGoal> goals;
};

/*
{
  "責務": { "NodeCriticality": "1つの前提ノードの臨界度と、その計算に使った値を表す" },
  "フィールド": {
    "node": "前提ノードの識別子",
    "necessity": "必要度",
    "damage": "危険の大きさ",
    "shared_dependency": "このノードに依存する相手の未来の数（同じ未来は1回だけ数える）",
    "confidence": "確からしさ",
    "destroy_cost": "壊す費用",
    "criticality": "臨界度",
    "unproven_incoming_edges": "このノードへ入る未証明の辺の数"
  }
}
*/
struct NodeCriticality {
    FateNodeId node{0};
    double necessity{0.0};
    double damage{0.0};
    std::size_t shared_dependency{0};
    double confidence{0.0};
    double destroy_cost{0.0};
    double criticality{0.0};
    std::size_t unproven_incoming_edges{0};
};

/*
{
  "責務": { "NodeStateAfterMove": "候補手の後に変わる1つの前提ノードの値を表す" },
  "フィールド": {
    "node": "変わる前提ノードの識別子",
    "necessity": "候補手の後の必要度",
    "confidence": "候補手の後の確からしさ",
    "destroy_cost": "候補手の後の壊す費用"
  },
  "補足": ["一覧にないノードは候補手で変わらないものとして扱う"]
}
*/
struct NodeStateAfterMove {
    FateNodeId node{0};
    double necessity{0.0};
    double confidence{0.0};
    double destroy_cost{0.0};
};

/*
{
  "責務": { "CandidateMove": "自分の合法手1つと、その基礎評価と前提ノードへの影響を表す" },
  "フィールド": {
    "move_index": "候補手の識別子（同点の決着に使う。一覧内で一意であること）",
    "base_score": "通常の基礎評価（大きいほど良い）",
    "after": "候補手の後に変わる前提ノードの値の一覧"
  }
}
*/
struct CandidateMove {
    std::uint32_t move_index{0};
    double base_score{0.0};
    std::vector<NodeStateAfterMove> after;
};

/*
{
  "責務": { "FateSelectionConfig": "予算と強さの下限を表す設定" },
  "フィールド": {
    "top_n": "基礎評価の上位何手を前提破壊の評価対象にするか（1以上）",
    "max_fate_nodes": "グラフの前提ノードの上限（1以上）",
    "epsilon_cp": "強さの下限の許容差（評価値の単位、0以上の有限値）",
    "apply_strength_floor": "true なら基礎評価が最良から epsilon_cp 以内の手だけを選ぶ"
  },
  "補足": ["既定値は予算の提案値（top_n 8、max_fate_nodes 32、epsilon_cp 0.05）。値の根拠は設計書に書く"]
}
*/
struct FateSelectionConfig {
    std::size_t top_n{8};           // #387 提案値。N <= 8 の上限を既定にする
    std::size_t max_fate_nodes{32}; // #387 提案値。max_fate_nodes <= 32 の上限を既定にする
    double epsilon_cp{0.05};        // #387 鳴の許容差 epsilon_promotion と同じ桁（評価値の単位）
    bool apply_strength_floor{true};
};

/*
{
  "責務": { "FateCandidateScore": "評価対象にした候補手1つの得点を表す" },
  "フィールド": {
    "move_index": "候補手の識別子",
    "base_score": "基礎評価",
    "fate_break_score": "前提破壊の得点",
    "within_floor": "強さの下限を満たし、選択の対象になれたか"
  }
}
*/
struct FateCandidateScore {
    std::uint32_t move_index{0};
    double base_score{0.0};
    double fate_break_score{0.0};
    bool within_floor{false};
};

/*
{
  "責務": { "FateStopReason": "着手選択が止まった理由を表す" }
}
*/
enum class FateStopReason : std::uint8_t {
    Selected,
    NoCandidates,
};

/*
{
  "責務": { "FateSelection": "前提破壊による着手選択の結果を表す" },
  "フィールド": {
    "stop_reason": "選択が完了したか、候補がなく止まったか",
    "move_index": "選ばれた手の識別子。候補がない時は空",
    "evaluated": "予算内で評価した候補の得点（基礎評価の高い順）"
  }
}
*/
struct FateSelection {
    FateStopReason stop_reason{FateStopReason::NoCandidates};
    std::optional<std::uint32_t> move_index;
    std::vector<FateCandidateScore> evaluated;
};

/*
{
  "責務": { "FateBudget": "探索に依存しない予算（基礎評価の上位手数・相手の PV 本数・前提ノード数）を表す" },
  "フィールド": {
    "top_n": "基礎評価の上位何手を前提破壊の評価対象にするか（1以上8以下）",
    "top_k": "相手の PV を何本まで前提抽出に使うか（1以上4以下）。探索の後続単位で使う値",
    "max_fate_nodes": "グラフの前提ノードの上限（1以上32以下）"
  },
  "補足": ["上限は #387 の提案値（N <= 8、K <= 4、max_fate_nodes <= 32）。既定値も同じ値にする"]
}
*/
struct FateBudget {
    std::size_t top_n{8};           // #387 提案値 N <= 8
    std::size_t top_k{4};           // #387 提案値 K <= 4
    std::size_t max_fate_nodes{32}; // #387 提案値 max_fate_nodes <= 32
};

/*
{
  "責務": { "FateTrace": "1手の前提破壊の着手選択を、後から追える数値の要約として表す（テレメトリの純粋部分）" },
  "フィールド": {
    "node_count": "前提ノードの数",
    "edge_count": "辺の数（dependency_strength が 0 の辺を含む）",
    "goal_count": "相手の未来の数",
    "unproven_edge_count": "依存として数える（dependency_strength が 0 より大きい）未証明の辺の数",
    "evaluated_count": "予算内で前提破壊の得点を求めた候補の数",
    "within_floor_count": "強さの下限を満たした候補の数",
    "stop_reason": "着手選択の停止理由",
    "selected_move_index": "選ばれた手の識別子。候補がない時は空"
  }
}
*/
struct FateTrace {
    std::size_t node_count{0};
    std::size_t edge_count{0};
    std::size_t goal_count{0};
    std::size_t unproven_edge_count{0};
    std::size_t evaluated_count{0};
    std::size_t within_floor_count{0};
    FateStopReason stop_reason{FateStopReason::NoCandidates};
    std::optional<std::uint32_t> selected_move_index;
};

/*
{
  "責務": { "to_string(FutureEventType)": "未来事象の種類の名前を返す" },
  "引数": { "type": "未来事象の種類" },
  "戻り値": ["種類の英語の識別名"]
}
*/
[[nodiscard]] std::string_view to_string(FutureEventType type);

/*
{
  "責務": { "to_string(FateNodeType)": "前提ノードの種類の名前を返す" },
  "引数": { "type": "前提ノードの種類" },
  "戻り値": ["種類の英語の識別名"]
}
*/
[[nodiscard]] std::string_view to_string(FateNodeType type);

/*
{
  "責務": { "validate_fate_graph": "グラフの整合性と予算を検査する" },
  "処理": [
    "1: 前提ノードの数が max_fate_nodes 以下かを確認する",
    "2: 識別子の重複、値の範囲（必要度・確からしさは0以上1以下、費用・危険は0以上の有限値）を確認する",
    "3: 辺と未来の参照先が存在し、自己ループがないことを確認する",
    "4: 辺を全部たどって、有向非巡回であることを確認する"
  ],
  "引数": {
    "graph": "検査するグラフ",
    "max_fate_nodes": "前提ノードの上限"
  },
  "戻り値": [],
  "エラー": { "std::invalid_argument": "上の条件のどれかに違反する" },
  "補足": ["副作用はない"]
}
*/
void validate_fate_graph(const FateGraph& graph, std::size_t max_fate_nodes);

/*
{
  "責務": { "evaluate_criticality": "各前提ノードの共有依存と臨界度を計算する" },
  "処理": [
    "1: validate_fate_graph の構造の検査を行う（予算は見ない）",
    "2: 各未来について、結果ノードから前提の辺を逆向きにたどり、到達した前提ノードを1回ずつ数える",
    "3: 各前提ノードの臨界度を criticality_value で計算する"
  ],
  "引数": { "graph": "評価するグラフ" },
  "戻り値": {
    "一覧": "グラフのノードの順に並んだ NodeCriticality の一覧"
  },
  "エラー": { "std::invalid_argument": "グラフの構造が不正" },
  "補足": ["未来ノード自身は前提として数えない。dependency_strength が 0 の辺はたどらない"]
}
*/
[[nodiscard]] std::vector<NodeCriticality> evaluate_criticality(const FateGraph& graph);

/*
{
  "責務": { "criticality_value": "臨界度の式を計算する" },
  "処理": [
    "1: necessity × damage × shared_dependency × confidence を求める",
    "2: destroy_cost に小さな正の値を加えた分母で割る"
  ],
  "引数": {
    "necessity": "必要度",
    "damage": "危険の大きさ",
    "shared_dependency": "共有依存の数",
    "confidence": "確からしさ",
    "destroy_cost": "壊す費用"
  },
  "戻り値": { "臨界度": "式の値" },
  "補足": [
    "分母に足す下限は 1e-9 とする（#387 既存の比率の許容誤差 kRatioTolerance と同じ桁）",
    "値の検査は呼び出し側の責務"
  ]
}
*/
[[nodiscard]] double criticality_value(double necessity, double damage, std::size_t shared_dependency,
                                       double confidence, double destroy_cost);

/*
{
  "責務": { "fate_break_score": "候補手による前提破壊の得点（各前提の臨界度の減少の和）を計算する" },
  "処理": [
    "1: 候補手に含まれる各前提ノードについて、候補手の前後の臨界度の差（DestroyGain）を求める",
    "2: 差を全部足す"
  ],
  "引数": {
    "before": "evaluate_criticality の結果（候補手の前の状態）",
    "candidate": "候補手と、変わる前提ノードの値"
  },
  "戻り値": { "得点": "前提破壊の得点。大きいほど相手の未来の前提を多く壊す" },
  "エラー": {
    "std::invalid_argument": "候補手の値が範囲外、同じノードが重複、または before に無いノード"
  },
  "副作用": "なし"
}
*/
[[nodiscard]] double fate_break_score(const std::vector<NodeCriticality>& before, const CandidateMove& candidate);

/*
{
  "責務": { "select_fate_break_move": "基礎評価の上位手の中から、前提破壊の得点が最大の手を予算つきで選ぶ" },
  "処理": [
    "1: グラフと設定を検査する",
    "2: 候補を基礎評価の高い順（同点は move_index の小さい順）に並べ、top_n 手に絞る",
    "3: 強さの下限が有効なら、最良の基礎評価から epsilon_cp 以内の手だけを選択の対象にする",
    "4: 対象の手について前提破壊の得点を計算し、最大の手を選ぶ（同点は並び順の先頭）"
  ],
  "引数": {
    "graph": "相手の未来と前提のグラフ",
    "candidates": "自分の合法手の候補",
    "config": "予算と強さの下限の設定"
  },
  "戻り値": { "結果": "選ばれた手、停止理由、評価した候補の得点" },
  "エラー": {
    "std::invalid_argument": "グラフ・設定・候補の値が不正、または move_index が重複"
  },
  "副作用": "なし。候補の一覧は呼び出し側の値を変えない",
  "補足": ["候補が空なら NoCandidates を返し、手は選ばない"]
}
*/
[[nodiscard]] FateSelection select_fate_break_move(const FateGraph& graph, const std::vector<CandidateMove>& candidates,
                                                   const FateSelectionConfig& config);

/*
{
  "責務": { "validate_fate_budget": "予算の値が1以上、かつ #387 の提案上限以下であることを検査する" },
  "処理": [
    "1: top_n が 1 以上 8 以下であることを確認する",
    "2: top_k が 1 以上 4 以下であることを確認する",
    "3: max_fate_nodes が 1 以上 32 以下であることを確認する"
  ],
  "引数": { "budget": "検査する予算" },
  "戻り値": [],
  "エラー": { "std::invalid_argument": "上の範囲のどれかに違反する" },
  "副作用": "なし"
}
*/
void validate_fate_budget(const FateBudget& budget);

/*
{
  "責務": { "summarize_fate_trace": "グラフと着手選択の結果から、数値の要約（FateTrace）を作る" },
  "処理": [
    "1: 前提ノード・辺・未来の数を数える",
    "2: dependency_strength が 0 より大きい未証明の辺を数える",
    "3: 評価した候補と強さの下限を満たした候補の数、停止理由、選ばれた手を写す"
  ],
  "引数": {
    "graph": "相手の未来と前提のグラフ",
    "selection": "select_fate_break_move の結果"
  },
  "戻り値": { "要約": "数値の要約" },
  "副作用": "なし",
  "補足": ["グラフの検査は行わない。検査は select_fate_break_move が済ませている前提で使う"]
}
*/
[[nodiscard]] FateTrace summarize_fate_trace(const FateGraph& graph, const FateSelection& selection);

} // namespace kadoka::fate
