#pragma once

/*
{
  "責務": { "seismic_radar": "局面の地点へ仮想摂動を加え、脆弱度・伝播・断層・震源・根候補の評価を、Core に依存しない数値計算として提供する（Issue #390）" },
  "依存": ["標準ライブラリのみ"],
  "補足": [
    "Core の局面から構造グラフや probe の局所ダメージを作る処理は本モジュールの責務ではない（呼び出し側の責務）",
    "同じ入力には同じ出力を返す（乱数を使わない）"
  ]
}
*/

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::pure_seismic {

/* 重要地点の上限。important_squares <= 16 は Issue #390 の v0 既定値。 */
inline constexpr std::size_t kMaxImportantSquares = 16;
/* 1地点あたりの probe 数の上限。probes_per_square <= 4 は Issue #390 の v0 既定値。 */
inline constexpr std::size_t kMaxProbesPerSquare = 4;
/* 伝播の深さの上限。propagation_depth <= 3 は Issue #390 の v0 既定値。 */
inline constexpr std::size_t kMaxPropagationDepth = 3;
/* 根候補の上限。root_top_n <= 8 は Issue #390 の v0 既定値。 */
inline constexpr std::size_t kMaxRootTopN = 8;

/* 構造ノードの種類（Issue #390 の Structural features）。 */
enum class StructuralFeatureType : std::uint8_t {
    SquareControl,
    Defender,
    Attacker,
    PinnedSupport,
    OpenLine,
    KingZoneCover,
    PieceMobility,
    EscapeSquare,
    MaterialSupport
};

/* v0 の仮想摂動（#390）の種類。この順序で固定し、1地点の probe はこの順に並べる。 */
enum class ProbeKind : std::uint8_t {
    ControlPressurePlus,
    ControlPressureMinus,
    DefenderRemoval,
    AttackerAddition,
    LineOpenClose,
    KeySquareOccupation,
    MobilityReduction
};

/* {
  "責務": { "StructuralNode": "盤面の構造ノード（駒・利き・線などの特徴）を1つ表す" },
  "フィールド": {
    "type": "特徴の種類",
    "square": "盤上の升の番号（0 から 80 を想定し、値の範囲は検査しない）",
    "stability": "地盤の強さ。0 から 1 の範囲。1 のとき揺れを伝えない"
  }
}
*/
struct StructuralNode {
    StructuralFeatureType type = StructuralFeatureType::SquareControl;
    std::size_t square = 0;
    double stability = 0.0;
};

/* {
  "責務": { "StructuralEdge": "支えの依存関係（support が崩れると dependent が影響を受ける）を1本表す" },
  "フィールド": {
    "support": "支える側ノードの添字（StructuralGraph::nodes の添字）",
    "dependent": "支えられる側ノードの添字",
    "coupling": "伝達係数。0 以上の有限値。大きいほど伝わりやすい"
  },
  "補足": ["support と dependent は同じにできない"]
}
*/
struct StructuralEdge {
    std::size_t support = 0;
    std::size_t dependent = 0;
    double coupling = 0.0;
};

/* {
  "責務": { "StructuralGraph": "局所的な依存グラフ（ノードと辺）を保持する" },
  "フィールド": {
    "nodes": "構造ノードの一覧。添字がノード番号になる",
    "edges": "依存辺の一覧"
  }
}
*/
struct StructuralGraph {
    std::vector<StructuralNode> nodes;
    std::vector<StructuralEdge> edges;
};

/* {
  "責務": { "ProbeSample": "1地点へ加える1種類の仮想摂動（#390）と、その局所ダメージを表す" },
  "フィールド": {
    "kind": "摂動の種類",
    "local_damage": "この摂動が地点に与える局所ダメージ。0 以上の有限値（Core 側で計算して渡す）"
  }
}
*/
struct ProbeSample {
    ProbeKind kind = ProbeKind::ControlPressurePlus;
    double local_damage = 0.0;
};

/* {
  "責務": { "SquareProbeSample": "重要地点1つ分の probe の集合を表す" },
  "フィールド": {
    "node": "地点に対応するノードの添字",
    "probes": "固定順（ProbeKind の順）に並んだ probe の集合。1個以上 kMaxProbesPerSquare 個以下"
  }
}
*/
struct SquareProbeSample {
    std::size_t node = 0;
    std::vector<ProbeSample> probes;
};

/* {
  "責務": { "SeismicResult": "1回の仮想摂動（#390）の結果（局所ダメージ、伝播ダメージ、増幅率、伝播の深さと広がり）を表す" },
  "フィールド": {
    "local_damage": "震源での局所ダメージ",
    "propagated_damage": "伝播先で生じたダメージの合計",
    "amplification": "(局所 + 伝播) / 局所。局所が 0 のときは 0",
    "propagation_depth": "ダメージが実際に届いた最大の段数",
    "propagation_breadth": "ダメージが届いたノードの数（震源を除く）"
  }
}
*/
struct SeismicResult {
    double local_damage = 0.0;
    double propagated_damage = 0.0;
    double amplification = 0.0;
    std::size_t propagation_depth = 0;
    std::size_t propagation_breadth = 0;
};

/* {
  "責務": { "SquareSeismic": "重要地点1つの震度と、その構造的な意味（増幅・安定度）を表す" },
  "フィールド": {
    "node": "地点に対応するノードの添字",
    "intensity": "SeismicIntensity。各 probe の CollapseMagnitude の平均",
    "amplification": "全 probe の (局所 + 伝播) の合計 / 局所の合計。局所の合計が 0 のときは 0",
    "propagation_depth": "全 probe のうち最大の伝播の深さ",
    "propagation_breadth": "全 probe のうち最大の伝播の広がり",
    "stability_reserve": "StabilityReserve。1 / (1 + intensity)。揺れても評価が変わらない地点ほど 1 に近い"
  },
  "補足": ["StabilityReserve の式は Issue #390 に定義がないため v0 の仮の定義（#390）"]
}
*/
struct SquareSeismic {
    std::size_t node = 0;
    double intensity = 0.0;
    double amplification = 0.0;
    std::size_t propagation_depth = 0;
    std::size_t propagation_breadth = 0;
    double stability_reserve = 0.0;
};

/* {
  "責務": { "FaultLine": "高い震度の地点が依存関係で連なる経路（断層）を表す" },
  "フィールド": { "nodes": "経路上のノードの添字。支えから支えられる順に並ぶ。2個以上" }
}
*/
struct FaultLine {
    std::vector<std::size_t> nodes;
};

/* {
  "責務": { "SeismicScoreWeights": "SeismicScore の重み（alpha, beta, gamma）を表す" },
  "フィールド": {
    "alpha": "敵の震源刺激（AttackSeismicGain）の重み。有限値",
    "beta": "自陣の補強（ReinforcementGain）の重み。有限値",
    "gamma": "基礎評価（BaseValue）の重み。有限値"
  },
  "補足": ["既定値 1.0 は Issue #390 に値がないため仮の値（#390）"]
}
*/
struct SeismicScoreWeights {
    double alpha = 1.0; /* 仮の値（#390） */
    double beta = 1.0;  /* 仮の値（#390） */
    double gamma = 1.0; /* 仮の値（#390） */
};

/* {
  "責務": { "SeismicScoreInput": "候補手1つ分の入力（攻撃の刺激、自陣の補強、基礎評価）を表す" },
  "フィールド": {
    "attack_gain": "AttackSeismicGain。Core 側で計算して渡す有限値",
    "reinforcement_gain": "ReinforcementGain。Core 側で計算して渡す有限値",
    "base_value": "BaseValue。Core 側で計算して渡す有限値"
  }
}
*/
struct SeismicScoreInput {
    double attack_gain = 0.0;
    double reinforcement_gain = 0.0;
    double base_value = 0.0;
};

/* {
  "責務": { "SeismicScore": "候補手1つ分の SeismicScore と、基礎評価の下限を満たすかを表す" },
  "フィールド": {
    "score": "alpha * attack_gain + beta * reinforcement_gain + gamma * base_value",
    "passes_floor": "base_value が下限以上なら true。false の候補は根候補に選ばれない"
  }
}
*/
struct SeismicScore {
    double score = 0.0;
    bool passes_floor = false;
};

/* {
  "責務": { "ValidateGraph": "構造グラフの値（stability、coupling、添字、自己辺）が仕様内か検査する" },
  "処理": [
    "各ノードの stability が 0 以上 1 以下の有限値か確認する",
    "各辺の添字が範囲内で、support と dependent が異なることを確認する",
    "各辺の coupling が 0 以上の有限値か確認する"
  ],
  "引数": { "graph": "検査する構造グラフ" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "値や添字が仕様外のとき" }
}
*/
void ValidateGraph(const StructuralGraph& graph);

/* {
  "責務": { "PropagateShock": "震源1点に局所ダメージを与え、依存辺に沿って有界の段数だけ伝播させる" },
  "処理": [
    "グラフの検査と段数上限の検査を行う",
    "震源を訪問済みにし、現在の段の地点へ依存辺を通して伝達量を計算する",
    "同じ段に届く複数の伝達量は最大値を採る（同じ地点は1段に1回だけ）",
    "訪問済みの地点は再び扱わず、段数が max_depth に達したら止める"
  ],
  "引数": {
    "graph": "構造グラフ",
    "source": "震源のノードの添字",
    "local_damage": "震源の局所ダメージ（0 以上の有限値）",
    "max_depth": "伝播の段数の上限（0 から kMaxPropagationDepth まで）"
  },
  "戻り値": { "result": "局所・伝播ダメージ、増幅率、伝播の深さと広がり" },
  "エラー": { "std::invalid_argument": "グラフが不正、震源の添字が範囲外、局所ダメージが不正、段数が上限を超えるとき" }
}
*/
SeismicResult PropagateShock(const StructuralGraph& graph, std::size_t source, double local_damage,
                             std::size_t max_depth = kMaxPropagationDepth);

/* {
  "責務": { "BuildSeismicMap": "重要地点ごとに固定の probe 集合を適用し、震度（SeismicMap）を作る" },
  "処理": [
    "グラフと段数上限を検査する",
    "各地点の probe が固定順・個数上限内か、ノードが重複しないかを検査する",
    "各 probe について PropagateShock を行い、CollapseMagnitude（局所 + 伝播）を求める",
    "地点ごとに probe の平均を震度とし、増幅率・伝播の深さ・広がり・StabilityReserve を求める",
    "出力を地点の添字の昇順に並べる"
  ],
  "引数": {
    "graph": "構造グラフ",
    "samples": "重要地点ごとの probe の集合（1個以上 kMaxImportantSquares 個以下）",
    "max_depth": "伝播の段数の上限"
  },
  "戻り値": { "map": "地点ごとの震度。添字の昇順" },
  "エラー": { "std::invalid_argument": "入力が仕様外（個数超過、重複、固定順違反、値の不正など）のとき" }
}
*/
std::vector<SquareSeismic> BuildSeismicMap(const StructuralGraph& graph, const std::vector<SquareProbeSample>& samples,
                                           std::size_t max_depth = kMaxPropagationDepth);

/* {
  "責務": { "FindEpicenter": "震度が最大の地点（震源）を探す" },
  "処理": ["震度が最大の地点を選ぶ", "同点のときはノードの添字が小さい方を選ぶ"],
  "引数": { "map": "震度の一覧" },
  "戻り値": { "epicenter": "震源のノードの添字。一覧が空なら nullopt" }
}
*/
std::optional<std::size_t> FindEpicenter(const std::vector<SquareSeismic>& map);

/* {
  "責務": { "ExtractFaultLines": "震度が閾値以上の地点が依存辺で連なる、極大の経路（断層）を抽出する" },
  "処理": [
    "震度が threshold 以上の地点を高脆弱地点とする",
    "高脆弱地点のうち、高脆弱な支えを持たない地点を添字の昇順に始点として、依存辺に沿って高脆弱地点だけを辿る",
    "経路は段数上限（max_depth + 1 ノード）まで、同じノードを2回含まない",
    "2ノード以上で、これ以上延ばせない経路を断層として記録する"
  ],
  "引数": {
    "graph": "構造グラフ",
    "map": "BuildSeismicMap の結果",
    "threshold": "高脆弱とみなす震度の下限（0 以上の有限値）",
    "max_depth": "伝播の段数の上限"
  },
  "戻り値": { "lines": "断層の一覧。始点の添字の昇順" },
  "エラー": { "std::invalid_argument": "グラフや閾値が不正、地点の添字が範囲外、段数が上限を超えるとき" }
}
*/
std::vector<FaultLine> ExtractFaultLines(const StructuralGraph& graph, const std::vector<SquareSeismic>& map,
                                         double threshold, std::size_t max_depth = kMaxPropagationDepth);

/* {
  "責務": { "ComputeSeismicScore": "候補手の攻撃刺激・自陣補強・基礎評価を重み付きで合成し、基礎評価の下限を判定する" },
  "処理": [
    "入力と重みが有限値か検査する",
    "alpha * attack_gain + beta * reinforcement_gain + gamma * base_value を計算する",
    "base_value が base_floor 以上かを判定する"
  ],
  "引数": {
    "input": "候補手の入力",
    "weights": "重み（alpha, beta, gamma）",
    "base_floor": "基礎評価の下限"
  },
  "戻り値": { "score": "SeismicScore（score と passes_floor）" },
  "エラー": { "std::invalid_argument": "入力・重み・下限に有限でない値があるとき" }
}
*/
SeismicScore ComputeSeismicScore(const SeismicScoreInput& input, const SeismicScoreWeights& weights, double base_floor);

/* {
  "責務": { "SelectRootCandidates": "下限を満たす候補のうち SeismicScore が高いものを根候補として選ぶ" },
  "処理": [
    "top_n が 1 以上 kMaxRootTopN 以下か検査する",
    "passes_floor が false の候補を除く",
    "score の降順に並べ、同点は入力の添字が小さい方を先にする",
    "先頭 top_n 個の添字を返す"
  ],
  "引数": {
    "scores": "候補手ごとの SeismicScore（入力と同じ添字）",
    "top_n": "選ぶ候補数（1 から kMaxRootTopN まで）"
  },
  "戻り値": { "indices": "選ばれた候補の添字。score の降順" },
  "エラー": { "std::invalid_argument": "top_n が範囲外のとき" }
}
*/
std::vector<std::size_t> SelectRootCandidates(const std::vector<SeismicScore>& scores, std::size_t top_n);

} // namespace kadoka::pure_seismic
