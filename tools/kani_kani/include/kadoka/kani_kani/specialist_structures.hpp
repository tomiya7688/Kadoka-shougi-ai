#pragma once

// {
//   責務: [夕焼けガニの専門研究の構造（分岐の優先度・カウンター網羅率・二枚銀の協調攻撃グラフ）を、盤や学習に依存しない純粋な型と関数で提供する],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <string>
#include <vector>

namespace kadoka::kanikani {

/*
{
  "責務": { "BranchSignals": "1つの分岐の優先度の入力（各項 [0,1]）を保持する。仕様 #341 §10 の BranchPriority の各項に対応する" },
  "フィールド": {
    "uncertainty": "Uncertainty。評価値の不確かさ [0,1]。仮の値 #341（対応付けは呼び出し側が決める）",
    "opponent_plausibility": "OpponentPlausibility。相手がその手を指す見込み [0,1]",
    "exploiter_success": "ExploiterSuccess。Anti-Kani 対策がその枝で成功した度合い [0,1]",
    "strategic_importance": "StrategicImportance。戦略上の重要度 [0,1]",
    "novelty": "Novelty。未経験の度合い [0,1]"
  },
  "補足": ["各項は有限な値で [0,1] の範囲でなければならない。範囲外は invalid_argument", "各項の重みは仮の値 #341 として全て1とする"]
}
*/
struct BranchSignals {
    double uncertainty = 0.0;
    double opponent_plausibility = 0.0;
    double exploiter_success = 0.0;
    double strategic_importance = 0.0;
    double novelty = 0.0;
};

// {
//   責務: [branch_priority: BranchPriority（仕様 #341 §10）を5項の単純和として求める],
//   処理: [1: 各項が有限かつ [0,1] の範囲か検査する] [2: 5項を加算する],
//   引数: [signals: 分岐の優先度の入力],
//   戻り値: [priority: 優先度 [0,5]],
//   副作用: [なし],
//   エラー: [いずれかの項が NaN・無限大・範囲外なら invalid_argument]
// }
[[nodiscard]] double branch_priority(const BranchSignals& signals);

// {
//   責務: [rank_branches: 分岐の優先度の高い順に分岐の添字を並べる],
//   処理: [1: 各分岐の優先度を branch_priority で求める] [2: 優先度の降順に並べる] [3: 同点は添字の小さい順にして決定的にする],
//   引数: [branches: 分岐の入力の列],
//   戻り値: [order: 優先度の高い順の添字の列。空入力なら空],
//   副作用: [なし],
//   エラー: [いずれかの分岐が不正なら invalid_argument（branch_priority と同じ）]
// }
[[nodiscard]] std::vector<std::size_t> rank_branches(const std::vector<BranchSignals>& branches);

// {
//   責務: [branch_coverage: 相手の応手のうち検討済みの割合（Branch Saturation の網羅率）を求める],
//   処理: [1: 合計が1以上で検討済みが合計以下か検査する] [2: 検討済み / 合計 を返す],
//   引数: [covered: 検討済みの応手数] [total: 相手の合法応手の総数],
//   戻り値: [coverage: 網羅率 [0,1]],
//   副作用: [なし],
//   エラー: [total が1未満、または covered が負か total を超える時は invalid_argument]
// }
[[nodiscard]] double branch_coverage(std::size_t covered, std::size_t total);

/*
{
  "責務": { "ClawNodeKind": "二枚銀の協調攻撃グラフの頂点の種類（仕様 #341 §4 の Node）を表す" },
  "値": {
    "AttackingSilver": "攻撃する銀",
    "Rook": "飛",
    "Bishop": "角",
    "Knight": "桂",
    "TargetSquare": "攻撃対象のマス",
    "Defender": "相手の守備駒"
  }
}
*/
enum class ClawNodeKind : unsigned char {
    AttackingSilver,
    Rook,
    Bishop,
    Knight,
    TargetSquare,
    Defender,
};

/*
{
  "責務": { "ClawEdgeKind": "二枚銀の協調攻撃グラフの辺の種類（仕様 #341 §4 の Edge）を表す" },
  "値": {
    "Support": "支え（from の駒が to の駒を支える）",
    "ExchangeSequence": "交換列",
    "DiscoveredLine": "開き王手・開き利き等の発見線",
    "SacrificeDependency": "捨て駒への依存",
    "BreakthroughDependency": "突破への依存"
  }
}
*/
enum class ClawEdgeKind : unsigned char {
    Support,
    ExchangeSequence,
    DiscoveredLine,
    SacrificeDependency,
    BreakthroughDependency,
};

/*
{
  "責務": { "ClawNode": "グラフの頂点の種類を保持する" },
  "フィールド": { "kind": "頂点の種類" }
}
*/
struct ClawNode {
    ClawNodeKind kind = ClawNodeKind::AttackingSilver;
};

/*
{
  "責務": { "ClawEdge": "グラフの有向辺を保持する。from は依存元、to は依存先" },
  "フィールド": {
    "from": "辺の始点の頂点の添字",
    "to": "辺の終点の頂点の添字",
    "kind": "辺の種類"
  },
  "補足": ["自己ループ（from と to が同じ）は validate_claw_graph で拒否する"]
}
*/
struct ClawEdge {
    std::size_t from = 0;
    std::size_t to = 0;
    ClawEdgeKind kind = ClawEdgeKind::Support;
};

/*
{
  "責務": { "ClawGraph": "二枚銀の協調攻撃グラフ（Dual-Claw Attack Graph）を頂点と辺の列で保持する" },
  "フィールド": {
    "nodes": "頂点の列",
    "edges": "辺の列。添字は nodes を指す"
  },
  "補足": ["評価（two-claw coordination 等）の式は仕様不足のため未実装。本型は構造のみを扱う"]
}
*/
struct ClawGraph {
    std::vector<ClawNode> nodes;
    std::vector<ClawEdge> edges;
};

// {
//   責務: [validate_claw_graph: グラフの辺の端点が範囲内で、自己ループが無いかを検査する],
//   処理: [1: 各辺の from と to が頂点数未満か確かめる] [2: from と to が同じ辺を拒否する],
//   引数: [graph: 検査するグラフ（変更しない）],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [端点が範囲外、または自己ループなら invalid_argument]
// }
void validate_claw_graph(const ClawGraph& graph);

// {
//   責務: [support_degree: 指定した頂点へ向かう支え（Support）の辺の数を求める],
//   処理: [1: グラフを検査する] [2: to が node で kind が Support の辺を数える],
//   引数: [graph: 対象のグラフ] [node: 頂点の添字],
//   戻り値: [degree: 支えの数],
//   副作用: [なし],
//   エラー: [graph が不正、または node が頂点数以上なら invalid_argument]
// }
[[nodiscard]] std::size_t support_degree(const ClawGraph& graph, std::size_t node);

// {
//   責務: [count_edges: 指定した種類の辺の数を求める],
//   処理: [1: グラフを検査する] [2: kind に一致する辺を数える],
//   引数: [graph: 対象のグラフ] [kind: 数える辺の種類],
//   戻り値: [count: 辺の数],
//   副作用: [なし],
//   エラー: [graph が不正なら invalid_argument]
// }
[[nodiscard]] std::size_t count_edges(const ClawGraph& graph, ClawEdgeKind kind);

/*
{
  "責務": { "LeaderboardEntry": "#323 の専門 leaderboard の1行。専門AIと汎用基準のレーティングを保持する（画面に依存しない純粋な型）" },
  "フィールド": {
    "id": "個体の内部 ID。空文字は不可",
    "rating_specialist": "専門AIのレーティング（有限な値）",
    "rating_general": "汎用基準のレーティング（有限な値）"
  },
  "補足": ["Specialist Elo Delta = rating_specialist - rating_general（仕様 #341 §15）", "territory 内の対局の実測値は本型に含めない（League の実測が必要）"]
}
*/
struct LeaderboardEntry {
    std::string id;
    double rating_specialist = 0.0;
    double rating_general = 0.0;
};

// {
//   責務: [rank_specialist_leaderboard: 専門AIの leaderboard を Specialist Elo Delta の高い順に並べる（#323 の画面に依存しない順位の計算）],
//   処理: [1: 各行の id が空でなく、レーティングが有限か検査する] [2: 各行の delta を求める] [3: delta の降順に並べ、同点は添字の小さい順にする],
//   引数: [entries: leaderboard の行の列],
//   戻り値: [order: 順位の高い順の添字の列。空入力なら空],
//   副作用: [なし],
//   エラー: [id が空、またはレーティングが NaN・無限大の行があれば invalid_argument]
// }
[[nodiscard]] std::vector<std::size_t> rank_specialist_leaderboard(const std::vector<LeaderboardEntry>& entries);

} // namespace kadoka::kanikani
