#pragma once

/*
{
  "責務": {
    "fate_graph": "相手の望ましい未来（FutureEvent）の前提条件を、複数の未来で共有される依存グラフ（FateGraph）として表し、予算の適用と統計を提供する（#387 の v0 の一部）"
  },
  "依存": ["標準ライブラリのみ"],
  "補足": [
    "盤面・PV・合法手からの未来の検出（FutureEventDetector）と前提の抽出（PrerequisiteExtractor）は Core が必要なため含まない。入力は呼び出し側が作る（後続単位）",
    "成立経路は routes で表す。外側の配列は OR（代替経路）、内側の配列は AND（同時に必要な前提キー）",
    "前提キーは呼び出し側が付ける文字列。同じ前提は同じキーで表し、複数の未来で共有させる"
  ]
}
*/

#include <cstddef>
#include <string>
#include <vector>

namespace kadoka::fate {

/*
{
  "責務": { "FutureEventKind": "相手の望ましい未来の種類を表す（v0 の対象8種）" },
  "補足": ["種類ごとの検出条件は呼び出し側の検出器が決める。本モジュールは種類を識別子として扱うだけ"]
}
*/
enum class FutureEventKind {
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
  "責務": { "FateNodeType": "前提条件の種類を表す（v0 の7種）" }
}
*/
enum class FateNodeType {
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
  "責務": { "EvidenceLevel": "前提が未確定か証明済みかを表す。未確定の辺は信頼度を割り引いて扱う" }
}
*/
enum class EvidenceLevel {
    Hypothesis,
    Proven,
};

/*
{
  "責務": { "FutureEvent": "相手の望ましい未来1つを表す（呼び出し側が検出した結果）" },
  "フィールド": {
    "id": "未来の識別子（空は不可）",
    "kind": "未来の種類",
    "line_index": "相手の有望な線の番号（小さいほど優先。予算の K 本の判定に使う）",
    "value": "未来が成立した時の危険度（0 以上の有限値）",
    "confidence": "未来の確からしさ（0 以上 1 以下）",
    "routes": "成立経路の一覧。外側は OR（代替経路）、内側は AND（同時に必要な前提キー）。空は不可"
  }
}
*/
struct FutureEvent {
    std::string id;
    FutureEventKind kind = FutureEventKind::MateAttack;
    std::size_t line_index = 0;
    double value = 0.0;
    double confidence = 1.0;
    std::vector<std::vector<std::string>> routes;
};

/*
{
  "責務": { "PrerequisiteInput": "前提条件1つの特徴量を表す（呼び出し側が局面から作る）" },
  "フィールド": {
    "key": "前提の識別子（空と重複は不可）",
    "type": "前提の種類",
    "evidence": "未確定か証明済みか",
    "confidence": "前提の確からしさ（0 以上 1 以下）",
    "destroy_cost": "こちらがこの前提を壊す費用（0 以上の有限値）"
  }
}
*/
struct PrerequisiteInput {
    std::string key;
    FateNodeType type = FateNodeType::SquareControl;
    EvidenceLevel evidence = EvidenceLevel::Hypothesis;
    double confidence = 0.0;
    double destroy_cost = 0.0;
};

/*
{
  "責務": { "FateBudget": "グラフの大きさの上限を表す（探索予算の一部）" },
  "フィールド": {
    "max_opponent_lines": "使う相手の有望な線の本数 K。line_index が K 未満の未来だけを使う",
    "max_fate_nodes": "予算内として扱う前提の数 N。入力の順に先頭 N 個が予算内で、残りは予算外（破壊の対象にしない）"
  }
}
*/
struct FateBudget {
    std::size_t max_opponent_lines = 4;
    std::size_t max_fate_nodes = 32;
};

/*
{
  "責務": { "FateBuildInput": "FateGraph の構築入力（未来の一覧と前提の一覧）を表す" },
  "フィールド": {
    "events": "相手の未来の一覧（入力の順が検出順）",
    "prerequisites": "前提の一覧（入力の順が予算の優先順。routes が参照する前提だけをグラフに載せる）"
  }
}
*/
struct FateBuildInput {
    std::vector<FutureEvent> events;
    std::vector<PrerequisiteInput> prerequisites;
};

/*
{
  "責務": { "FateNode": "グラフ上の前提1つを表す" },
  "フィールド": {
    "key": "前提の識別子",
    "type": "前提の種類",
    "evidence": "未確定か証明済みか",
    "confidence": "前提の確からしさ（入力のまま）",
    "destroy_cost": "こちらがこの前提を壊す費用（入力のまま）",
    "budget_excluded": "予算外なら true。予算外の前提は未来の成立条件には使うが、破壊の対象にはしない"
  }
}
*/
struct FateNode {
    std::string key;
    FateNodeType type = FateNodeType::SquareControl;
    EvidenceLevel evidence = EvidenceLevel::Hypothesis;
    double confidence = 0.0;
    double destroy_cost = 0.0;
    bool budget_excluded = false;
};

/*
{
  "責務": { "FateEdge": "前提と未来の依存を表す辺1本を表す" },
  "フィールド": {
    "prerequisite": "前提の識別子",
    "event_id": "未来の識別子",
    "dependency_strength": "未来の経路のうち、その前提を含む経路の割合（0 より大きく 1 以下）"
  }
}
*/
struct FateEdge {
    std::string prerequisite;
    std::string event_id;
    double dependency_strength = 0.0;
};

/*
{
  "責務": { "FateGraph": "予算内の未来と前提の共有依存グラフを表す。候補手の評価の間で共有する（局面由来で、候補ごとには作らない）" },
  "フィールド": {
    "nodes": "前提の一覧（共有される前提は1回だけ載る）",
    "events": "予算内の未来の一覧（routes は入力のまま）",
    "edges": "前提と未来の辺の一覧"
  }
}
*/
struct FateGraph {
    std::vector<FateNode> nodes;
    std::vector<FutureEvent> events;
    std::vector<FateEdge> edges;
};

/*
{
  "責務": { "FateGraphStats": "グラフの大きさを表す（テレメトリの入口）" },
  "フィールド": {
    "events": "予算内の未来の数",
    "nodes": "前提の数（予算外を含む）",
    "budget_excluded_nodes": "予算外の前提の数",
    "shared_nodes": "2つ以上の未来に依存する前提の数",
    "edges": "辺の数"
  }
}
*/
struct FateGraphStats {
    std::size_t events = 0;
    std::size_t nodes = 0;
    std::size_t budget_excluded_nodes = 0;
    std::size_t shared_nodes = 0;
    std::size_t edges = 0;
};

/*
{
  "責務": {
    "build_fate_graph": "未来と前提の入力から、予算内の共有依存グラフを作る"
  },
  "処理": [
    "1: 前提の識別子・信頼度・費用を検証する（重複と範囲外は拒否）",
    "2: 未来の値・信頼度・経路を検証する（空の経路と未知の前提キーは拒否）",
    "3: line_index が K 未満の未来だけを残す",
    "4: 残った未来の経路が参照する前提だけを入力の順に集める",
    "5: 先頭 N 個を予算内、残りを予算外として前提を載せる",
    "6: 未来ごとに前提の経路の割合を辺にする"
  ],
  "引数": {
    "input": "未来と前提の入力",
    "budget": "予算（K 本の線と N 個の前提）"
  },
  "戻り値": {
    "graph": "予算内の FateGraph"
  },
  "副作用": {},
  "エラー": {
    "invalid_argument": "前提キーが空・重複、信頼度や費用が範囲外、未来の値が範囲外、経路が空、経路内に重複キー、未知の前提キーを含む"
  },
  "補足": ["入力の順は呼び出し側の優先順位として扱う。順序を変えると予算外になる前提が変わる"]
}
*/
FateGraph build_fate_graph(const FateBuildInput& input, const FateBudget& budget);

/*
{
  "責務": {
    "graph_stats": "FateGraph の大きさを数える（テレメトリ用）"
  },
  "処理": [
    "1: 未来・前提・辺の数を数える",
    "2: 予算外の前提の数を数える",
    "3: 2つ以上の未来に現れる前提の数を数える"
  ],
  "引数": {
    "graph": "対象の FateGraph"
  },
  "戻り値": {
    "stats": "グラフの大きさ"
  },
  "副作用": {},
  "エラー": {}
}
*/
FateGraphStats graph_stats(const FateGraph& graph);

} // namespace kadoka::fate
