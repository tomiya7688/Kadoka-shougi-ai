#pragma once

/*
{
  "責務": {
    "seismic_radar": "震度レーダー v0 の純粋層。盤面から抽出済みの構造ノードと依存辺を入力に、固定の仮想摂動（probe）を有界に伝播させ、地点ごとの震度・断層線・震源を返す（#390）"
  },
  "依存": ["標準ライブラリのみ"],
  "補足": [
    "盤面・合法手からの特徴抽出（Core adapter）は含まない。入力の構造グラフは呼び出し側が作る（#390）",
    "摂動は入力の特徴量に対する仮想的な変化だけで、Core の局面は変更しない（#390）",
    "数値の既定値（摂動の大きさ・断層の閾値・伝播の上限）は仮の値で、同じ行に #390 を付ける",
    "探索結果の増幅率・強度下限・攻撃/補強の利得（SeismicScore）は含まない（#390 の後続単位）"
  ]
}
*/

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::seismic {

// 盤面の地点数（9x9）
inline constexpr int kSquareCount = 81;
// 重要地点の上限（#390 の default 案）
inline constexpr int kMaxImportantSquares = 16;
// 1地点あたりの probe 数の上限。固定 probe の種類数（6）以下（#390 の default 案）
inline constexpr int kMaxProbesPerSquare = 4;
// 伝播の深さの上限。無限の伝播は禁止するため、この値で止める（#390 の default 案）
inline constexpr int kMaxPropagationDepth = 3;
// 断層線の数の上限。組合せの爆発を防ぐ仮の値（#390）
inline constexpr std::size_t kMaxFaultLines = 32;

// 構造ノードの種類（v0 の構造特徴）
enum class StructuralFeatureType : std::uint8_t {
    SquareControl = 0,
    Defender = 1,
    Attacker = 2,
    PinnedSupport = 3,
    OpenLine = 4,
    KingZoneCover = 5,
    PieceMobility = 6,
    EscapeSquare = 7,
    MaterialSupport = 8,
};

using StructuralNodeId = std::uint32_t;

/*
{
  "責務": {
    "StructuralNode": "盤面の1つの構造特徴（地点・種類・安定度）を表す"
  },
  "フィールド": {
    "id": "ノードの識別子（グラフ内で一意）",
    "type": "構造特徴の種類",
    "square": "地点（0〜80、9x9 の添字）",
    "stability": "安定度（[0,1]。1が最も安定、0が最も脆い）"
  },
  "副作用": "なし",
  "エラー": "validate_structural_graph が範囲外・重複を検出する"
}
*/
struct StructuralNode {
    StructuralNodeId id{0};
    StructuralFeatureType type{StructuralFeatureType::SquareControl};
    int square{0};
    double stability{1.0};
};

/*
{
  "責務": {
    "StructuralEdge": "支えるノードから依存するノードへの結合（支持関係）を表す"
  },
  "フィールド": {
    "support": "支えるノードの id",
    "dependent": "支えられるノードの id",
    "coupling": "結合の強さ（[0,1]。崩れが伝わる割合）"
  },
  "副作用": "なし",
  "エラー": "validate_structural_graph が未知の id・自己ループ・範囲外を検出する"
}
*/
struct StructuralEdge {
    StructuralNodeId support{0};
    StructuralNodeId dependent{0};
    double coupling{0.0};
};

/*
{
  "責務": {
    "StructuralGraph": "盤面から抽出した小さな局所依存グラフ（ノードと辺）を保持する"
  },
  "フィールド": {
    "nodes": "構造ノードの一覧（入力の順序を保つ）",
    "edges": "依存辺の一覧（入力の順序を保つ）"
  },
  "副作用": "なし",
  "補足": "探索の決定性のため、走査はすべて入力の順序に従う"
}
*/
struct StructuralGraph {
    std::vector<StructuralNode> nodes{};
    std::vector<StructuralEdge> edges{};
};

// 固定 probe の種類（v0 の6種。この順が固定順）
enum class ProbeKind : std::uint8_t {
    ControlPressure = 0,
    DefenderRemoval = 1,
    AttackerAddition = 2,
    LineOpenClose = 3,
    KeySquareOccupation = 4,
    MobilityReduction = 5,
};

/*
{
  "責務": {
    "Probe": "1地点に加える仮想摂動の種類と大きさを表す（#390）"
  },
  "フィールド": {
    "kind": "摂動の種類（固定の6種のどれか）",
    "magnitude": "摂動の大きさ（(0,1]。既定の値は仮の値で #390）"
  },
  "副作用": "なし",
  "エラー": "validate_probe が範囲外を検出する"
}
*/
struct Probe {
    ProbeKind kind{ProbeKind::ControlPressure};
    double magnitude{0.25};
};

/*
{
  "責務": {
    "SeismicResult": "1地点・1 probe の震度の内訳（局所損傷・伝播損傷・増幅率・伝播の深さ・広がり）を表す"
  },
  "フィールド": {
    "local_damage": "摂動を受けた地点での損傷（非負）",
    "propagated_damage": "依存辺を通って別のノードへ伝わった損傷（非負）",
    "amplification": "(局所損傷+伝播損傷)/局所損傷。局所損傷が0なら0",
    "propagation_depth": "損傷が届いた最大の層（0は伝播なし）",
    "propagation_breadth": "損傷が届いた異なるノードの数"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
struct SeismicResult {
    double local_damage{0.0};
    double propagated_damage{0.0};
    double amplification{0.0};
    int propagation_depth{0};
    int propagation_breadth{0};
};

/*
{
  "責務": {
    "SquareSeismic": "重要地点1つの震度（probe 平均）と安定予備力を表す"
  },
  "フィールド": {
    "square": "地点（0〜80）",
    "intensity": "震度 E_p[局所損傷+伝播損傷]（probe の平均。非負）",
    "stability_reserve": "安定予備力 max(0, 1-intensity)（仮の式で #390）",
    "result": "probe の平均による内訳（amplification・損傷は平均、depth・breadth は最大）"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
struct SquareSeismic {
    int square{0};
    double intensity{0.0};
    double stability_reserve{1.0};
    SeismicResult result{};
};

/*
{
  "責務": {
    "FaultLine": "脆い地点のノードが依存辺で連なる経路（断層線）を表す"
  },
  "フィールド": {
    "nodes": "経路上のノードの id（支え → 依存の順）",
    "strength": "経路上のノードの脆さ（1-stability）の平均"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
struct FaultLine {
    std::vector<StructuralNodeId> nodes{};
    double strength{0.0};
};

/*
{
  "責務": {
    "SeismicMap": "震度レーダーの出力（重要地点の震度・断層線・震源）を表す"
  },
  "フィールド": {
    "squares": "重要地点の震度（重要度の順、同点は地点の小さい順）",
    "fault_lines": "断層線（決定的な順序）",
    "epicenter": "最大震度の地点（震度が0を超える地点が無ければ空）"
  },
  "副作用": "なし",
  "エラー": "なし"
}
*/
struct SeismicMap {
    std::vector<SquareSeismic> squares{};
    std::vector<FaultLine> fault_lines{};
    std::optional<int> epicenter{};
};

/*
{
  "責務": {
    "SeismicConfig": "震度レーダーの上限と仮の既定値を表す（#390）"
  },
  "フィールド": {
    "important_squares": "重要地点の数（[1,16]。既定 16 は #390）",
    "probes_per_square": "1地点あたりの probe 数（[1,4]。既定 4 は #390）",
    "propagation_depth": "伝播の深さ（[1,3]。既定 3 は #390）",
    "probe_magnitude": "probe の大きさ（(0,1]。既定 0.25 は #390）",
    "fault_threshold": "断層線の対象とする脆さの下限（[0,1]。既定 0.5 は #390）"
  },
  "副作用": "なし",
  "エラー": "validate_config が範囲外を検出する"
}
*/
struct SeismicConfig {
    int important_squares{kMaxImportantSquares};
    int probes_per_square{kMaxProbesPerSquare};
    int propagation_depth{kMaxPropagationDepth};
    double probe_magnitude{0.25};
    double fault_threshold{0.5};
};

/*
{
  "責務": "構造グラフの範囲（地点 0〜80、安定度・結合が [0,1]、ノード id の重複なし、辺の参照先が存在し自己ループなし）を検査する",
  "処理": ["1: ノードの id の重複と地点・安定度の範囲を確かめる", "2: 辺の参照先の存在・結合の範囲・自己ループを確かめる"],
  "引数": {"graph": "検査する構造グラフ"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "範囲外・重複・未知の id・自己ループがあれば std::invalid_argument"
}
*/
void validate_structural_graph(const StructuralGraph& graph);

/*
{
  "責務": "SeismicConfig の範囲（上限・下限・有限値）を検査する",
  "処理": ["1: 重要地点・probe 数・伝播の深さが範囲内か確かめる", "2: 大きさ・閾値が有限で範囲内か確かめる"],
  "引数": {"config": "検査する設定"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "範囲外があれば std::invalid_argument"
}
*/
void validate_config(const SeismicConfig& config);

/*
{
  "責務": "固定の probe 集合の先頭 count 個を、固定順で返す",
  "処理": ["1: count が [1,4] か確かめる", "2: 固定順の6種の先頭 count 個を magnitude つきで作る"],
  "引数": {"count": "probe の数（[1,4]）", "magnitude": "大きさ（(0,1]）"},
  "戻り値": "固定順の probe の一覧",
  "副作用": "なし",
  "エラー": "範囲外があれば std::invalid_argument"
}
*/
std::vector<Probe> fixed_probe_set(int count, double magnitude);

/*
{
  "責務": "1つの probe を1地点に加え、依存辺を有界に伝播させた震度の内訳を返す",
  "処理": [
    "1: probe の種類に対応する構造ノードのうち、地点が一致するものに magnitude*脆さ の局所損傷を与える",
    "2: 損傷を持つノードから依存辺を通って、結合*脆さ の損傷を次の層へ伝える",
    "3: max_depth 層で止める（無限の伝播はしない）",
    "4: 局所損傷・伝播損傷・増幅率・深さ・広がりをまとめる"
  ],
  "引数": {"graph": "検査済みの構造グラフ", "square": "摂動を加える地点", "probe": "摂動", "max_depth": "伝播の深さ（[1,3]）"},
  "戻り値": "SeismicResult",
  "副作用": "なし（グラフは変更しない）",
  "エラー": "範囲外の地点・max_depth・probe があれば std::invalid_argument"
}
*/
SeismicResult apply_probe(const StructuralGraph& graph, int square, const Probe& probe, int max_depth);

/*
{
  "責務": "重要地点の震度・断層線・震源を、決定的な順序で作る",
  "処理": [
    "1: 設定と構造グラフを検査する",
    "2: 地点ごとの脆さの合計を求め、多い順（同点は地点の小さい順）に重要地点を選ぶ",
    "3: 重要地点ごとに固定 probe を適用し、平均の震度を作る",
    "4: 脆さが閾値以上のノードから依存辺を有界に辿り、2ノード以上の断層線を作る",
    "5: 最大震度の地点を震源にする（震度が0なら空）"
  ],
  "引数": {"graph": "構造グラフ", "config": "設定"},
  "戻り値": "SeismicMap",
  "副作用": "なし",
  "エラー": "グラフ・設定の範囲外があれば std::invalid_argument"
}
*/
SeismicMap build_seismic_map(const StructuralGraph& graph, const SeismicConfig& config);

} // namespace kadoka::seismic
