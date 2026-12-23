#pragma once

/* {
  "責務": "[SeismicRadar: 局面の構造グラフへ固定の仮想摂動（probe）を加え、有界な伝播で脆弱地点・断層・震源を求める。盤面やCoreに依存しない純粋な計算（#390 v0）]",
  "依存": "[標準ライブラリのみ]"
} */

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace kadoka::seismic_radar {

/* {
  "責務": "[kMaxPropagationDepth: 伝播の深さ（ラウンド数）の上限。Aftershock を含めて有界にする（#390 の v0 は depth 上限 2〜3。上限は 3）]"
} */
inline constexpr int kMaxPropagationDepth = 3;

/* {
  "責務": "[kMaxImportantSquares: 重要地点（SeismicMap の対象）の上限（#390 の default 16）]"
} */
inline constexpr int kMaxImportantSquares = 16;

/* {
  "責務": "[kMaxRootTopN: 根の候補を評価する数の上限（#390 の default 8）]"
} */
inline constexpr int kMaxRootTopN = 8;

/* {
  "責務": "[kSquareCount: 盤面の地点数（9 x 9 = 81）。square は 0 以上この値未満とする]"
} */
inline constexpr int kSquareCount = 81;

/* {
  "責務": "[kFixedProbeSetSize: 固定 ProbeSet の数（v0 の probe の数は 7）]"
} */
inline constexpr std::size_t kFixedProbeSetSize = 7;

/* {
  "責務": "[StructuralFeatureType: 構造グラフの節が表す盤面特徴の種類（#390 v0 の structural features）]",
  "値": "[SquareControl: 利き] [Defender: 守り駒] [Attacker: 攻め駒] [SupportDependency: 支えの依存] [OpenLine: 開いた筋] [KingZoneCover: 王域の守り] [Mobility: 駒の利き数] [EscapeSquare: 逃げ道] [MaterialSupport: 駒の支えの関係]"
} */
enum class StructuralFeatureType : std::uint8_t {
    SquareControl,
    Defender,
    Attacker,
    SupportDependency,
    OpenLine,
    KingZoneCover,
    Mobility,
    EscapeSquare,
    MaterialSupport,
};

/* {
  "責務": "[ProbeKind: 固定の仮想摂動の種類（#390 v0 の probe の7件）。盤面を改変せず、節の安定度へ与える減衰として扱う]",
  "値": "[ControlPressurePlus: 利きの圧力+1] [ControlPressureMinus: 利きの圧力-1] [DefenderRemoval: 守りの除去感度] [AttackerAddition: 攻めの追加感度] [LineOpenClose: 筋の開閉感度] [KeySquareOccupation: 要所の占有感度] [MobilityReduction: 利き数の減少感度]"
} */
enum class ProbeKind : std::uint8_t {
    ControlPressurePlus,
    ControlPressureMinus,
    DefenderRemoval,
    AttackerAddition,
    LineOpenClose,
    KeySquareOccupation,
    MobilityReduction,
};

/* {
  "責務": "[StructuralNode: 構造グラフの節（盤面特徴の1つ）を表す。id は節の添字と一致させる]",
  "フィールド": "[id: 節の識別子（0 始まりの添字）] [type: 特徴の種類] [square: 地点（0 以上 81 未満）] [stability: 安定度（[0,1]、高いほど揺れに強い）]"
} */
struct StructuralNode {
    // 節の識別子（0 始まりの添字と一致させる）
    std::uint32_t id = 0;
    // 特徴の種類
    StructuralFeatureType type = StructuralFeatureType::SquareControl;
    // 地点（0 以上 81 未満）
    std::uint8_t square = 0;
    // 安定度（[0,1]）
    double stability = 1.0;
};

/* {
  "責務": "[StructuralEdge: 支えの依存（support が揺れると dependent へ伝わる）を表す有向の辺]",
  "フィールド": "[support: 支えの節の識別子] [dependent: 依存する節の識別子] [coupling: 伝達の強さ（[0,1]）]"
} */
struct StructuralEdge {
    // 支えの節の識別子
    std::uint32_t support = 0;
    // 依存する節の識別子
    std::uint32_t dependent = 0;
    // 伝達の強さ（[0,1]）
    double coupling = 0.0;
};

/* {
  "責務": "[StructuralGraph: 局面の小さな局所依存グラフ。新しい巨大 graph system ではなく、盤面特徴から作る節と辺の集まり]",
  "フィールド": "[nodes: 節の一覧（id は添字と一致）] [edges: 辺の一覧]"
} */
struct StructuralGraph {
    // 節の一覧（id は添字と一致）
    std::vector<StructuralNode> nodes;
    // 辺の一覧
    std::vector<StructuralEdge> edges;
};

/* {
  "責務": "[SeismicParams: 震度レーダーの調整値をまとめる。既定値は #390 の default 案。仮の値は同じ行に Issue 番号を書く]",
  "フィールド": "[important_squares: 重要地点の数（1 以上 kMaxImportantSquares 以下）] [probes_per_square: 地点あたりの probe の数（1 以上 kFixedProbeSetSize 以下）] [propagation_depth: 伝播の深さ（1 以上 kMaxPropagationDepth 以下）] [root_top_n: 根の候補の評価数（1 以上 kMaxRootTopN 以下）] [collapse_threshold: 崩壊とみなす残存安定度の下限（仮 #390）] [fault_coupling_threshold: 断層の辺とみなす伝達の下限（仮 #390）] [fault_intensity_threshold: 断層の震源とみなす震度の下限（仮 #390）] [max_fault_lines: 断層の出力数の上限（仮 #390）] [fault_expansion_budget: 断層探索の展開数の上限（仮 #390）] [reinforcement_delta: 補強による安定度の増分（仮 #390）] [alpha: 敵の震源刺激の重み（仮 #390）] [beta: 自陣補強の重み（仮 #390）] [gamma: 基本評価の重み（仮 #390）] [base_strength_floor: 基本評価の下限。下回る候補は選ばない（仮 #390）]"
} */
struct SeismicParams {
    // 重要地点の数
    int important_squares = 16;
    // 地点あたりの probe の数
    int probes_per_square = 4;
    // 伝播の深さ（ラウンド数）
    int propagation_depth = 3;
    // 根の候補の評価数
    int root_top_n = 8;
    // 崩壊とみなす残存安定度の下限（仮 #390）
    double collapse_threshold = 0.1;
    // 断層の辺とみなす伝達の下限（仮 #390）
    double fault_coupling_threshold = 0.5;
    // 断層の震源とみなす震度の下限（仮 #390）
    double fault_intensity_threshold = 0.2;
    // 断層の出力数の上限（仮 #390）
    int max_fault_lines = 8;
    // 断層探索の展開数の上限（仮 #390）
    int fault_expansion_budget = 4096;
    // 補強による安定度の増分（仮 #390）
    double reinforcement_delta = 0.2;
    // 敵の震源刺激の重み（仮 #390）
    double alpha = 1.0;
    // 自陣補強の重み（仮 #390）
    double beta = 0.5;
    // 基本評価の重み（仮 #390）
    double gamma = 1.0;
    // 基本評価の下限。下回る候補は選ばない（仮 #390）
    double base_strength_floor = -0.5;
};

/* {
  "責務": "[SeismicTelemetry: 1回の計算の観測値（telemetry）。伝播の広がり・深さ・探索の打ち切りを記録する]",
  "フィールド": "[probes_evaluated: 評価した probe の数] [nodes_visited: 損失を受けた節の延べ数] [max_propagation_depth: 実際に伝播したラウンドの最大] [fault_expansions: 断層探索の展開数] [budget_exhausted: 断層探索が予算で打ち切られたか]"
} */
struct SeismicTelemetry {
    // 評価した probe の数
    std::uint64_t probes_evaluated = 0;
    // 損失を受けた節の延べ数
    std::uint64_t nodes_visited = 0;
    // 実際に伝播したラウンドの最大
    int max_propagation_depth = 0;
    // 断層探索の展開数
    std::uint64_t fault_expansions = 0;
    // 断層探索が予算で打ち切られたか
    bool budget_exhausted = false;
};

/* {
  "責務": "[SeismicResult: 1つの節に1つの probe を加えた結果（局所の損傷・伝播による損傷・増幅率・伝播の深さ）]",
  "フィールド": "[local_damage: 震源の節の損失] [propagated_damage: 他の節へ伝わった損失の合計] [amplification: 伝播損傷の局所損傷に対する比（局所が0なら0）] [propagation_depth: 伝達が起きたラウンド数（0 から伝播深さの上限まで）] [collapsed_count: 残存安定度が崩壊の下限を下回った節の数]"
} */
struct SeismicResult {
    // 震源の節の損失
    double local_damage = 0.0;
    // 他の節へ伝わった損失の合計
    double propagated_damage = 0.0;
    // 伝播損傷の局所損傷に対する比
    double amplification = 0.0;
    // 伝達が起きたラウンド数
    int propagation_depth = 0;
    // 残存安定度が崩壊の下限を下回った節の数
    int collapsed_count = 0;
};

/* {
  "責務": "[SeismicMapEntry: SeismicMap の1地点分。重要地点の震度と安定の余裕を持つ]",
  "フィールド": "[node: 節の識別子] [square: 地点] [intensity: SeismicIntensity（probe ごとの CollapseMagnitude の平均。連続値）] [stability_reserve: StabilityReserve（1 / (1 + intensity)。揺れに強いほど1に近い）] [amplification: probe ごとの増幅率の平均]"
} */
struct SeismicMapEntry {
    // 節の識別子
    std::uint32_t node = 0;
    // 地点
    std::uint8_t square = 0;
    // SeismicIntensity（連続値）
    double intensity = 0.0;
    // StabilityReserve（[0,1]）
    double stability_reserve = 1.0;
    // 増幅率の平均
    double amplification = 0.0;
};

/* {
  "責務": "[FaultLine: 高震度の震源から、辺をたどって伝わる節の並び（断層）]",
  "フィールド": "[node_ids: 節の識別子の並び（先頭が震源）] [epicenter_intensity: 震源の震度]"
} */
struct FaultLine {
    // 節の識別子の並び（先頭が震源）
    std::vector<std::uint32_t> node_ids;
    // 震源の震度
    double epicenter_intensity = 0.0;
};

/* {
  "責務": "[TurnContext: 1手番で一度だけ作る震度の解析結果（SeismicMap と FaultLine）。候補手の間で共有し、候補ごとに再計算しない]",
  "フィールド": "[graph: 入力の構造グラフ] [params: 使った調整値] [map: 重要地点の SeismicMap] [fault_lines: 断層の一覧（震源の震度の降順）] [telemetry: 観測値] [stability: 節の安定度の写し] [adjacency: 辺の隣接表]"
} */
struct TurnContext {
    // 入力の構造グラフ
    StructuralGraph graph;
    // 使った調整値
    SeismicParams params;
    // 重要地点の SeismicMap
    std::vector<SeismicMapEntry> map;
    // 断層の一覧
    std::vector<FaultLine> fault_lines;
    // 観測値
    SeismicTelemetry telemetry;
    // 節の安定度の写し
    std::vector<double> stability;
    // 辺の隣接表（支えの節ごとの（依存する節, 伝達の強さ））
    std::vector<std::vector<std::pair<std::uint32_t, double>>> adjacency;
};

/* {
  "責務": "[CandidateSignal: 候補手が盤面の節へ与える刺激と補強。根の候補の評価に使う]",
  "フィールド": "[stimulated_nodes: 敵の震源として刺激する節] [reinforced_nodes: 自陣として補強する節] [base_value: 基本評価（[-1,1]）]"
} */
struct CandidateSignal {
    // 刺激する節
    std::vector<std::uint32_t> stimulated_nodes;
    // 補強する節
    std::vector<std::uint32_t> reinforced_nodes;
    // 基本評価（[-1,1]）
    double base_value = 0.0;
};

/* {
  "責務": "[CandidateScore: 候補手の震度評価の内訳（AttackSeismicGain・ReinforcementGain・SeismicScore・下限を満たすか）]",
  "フィールド": "[attack_gain: 刺激した節の震度の最大] [reinforcement_gain: 補強による震度の低下の合計] [score: SeismicScore] [eligible: 基本評価が下限以上か]"
} */
struct CandidateScore {
    // AttackSeismicGain
    double attack_gain = 0.0;
    // ReinforcementGain
    double reinforcement_gain = 0.0;
    // SeismicScore
    double score = 0.0;
    // 基本評価が下限以上か
    bool eligible = false;
};

/* {
  "責務": "[validate_graph: 構造グラフの整合（id と添字の一致、地点の範囲、安定度と伝達の範囲、自己ループの禁止）を検査する]",
  "処理": "[1: 節の id と地点と安定度を検査する] [2: 辺の参照先と伝達の範囲を検査する]",
  "引数": "[graph: 検査する構造グラフ]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不正な入力は std::invalid_argument を投げる]"
} */
void validate_graph(const StructuralGraph& graph);

/* {
  "責務": "[validate_params: 調整値が #390 の上限の内にあるかを検査する]",
  "処理": "[1: 個数の上限と下限を検査する] [2: 重みと閾値の範囲を検査する]",
  "引数": "[params: 検査する調整値]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[範囲外は std::invalid_argument を投げる]"
} */
void validate_params(const SeismicParams& params);

/* {
  "責務": "[fixed_probe_set: 固定の ProbeSet（順序つき）を返す。probes_per_square はこの先頭から取る]",
  "処理": "[1: 固定の7件を順序どおりに返す]",
  "引数": "[なし]",
  "戻り値": "[probes: ProbeKind の静的な配列]",
  "副作用": "[なし]"
} */
std::span<const ProbeKind> fixed_probe_set();

/* {
  "責務": "[probe_magnitude: probe の損失の大きさを返す（仮の値、#390）]",
  "処理": "[1: probe の種類ごとの固定値を返す]",
  "引数": "[kind: probe の種類]",
  "戻り値": "[magnitude: 損失の大きさ（(0,1]）]",
  "副作用": "[なし]"
} */
double probe_magnitude(ProbeKind kind);

/* {
  "責務": "[probe_node: 1つの節へ1つの probe を加え、有界な伝播の結果を返す（盤面は改変しない）]",
  "処理": "[1: 震源の節に probe の損失を与える] [2: 伝達の強さで隣の節へ、深さの上限まで伝える] [3: 局所と伝播の損傷と増幅率を集計する]",
  "引数": "[graph: 構造グラフ] [adjacency: 辺の隣接表] [stability: 節の安定度（reinforcement の反映後の値）] [root: 震源の節の添字] [kind: probe の種類] [params: 調整値] [telemetry: 観測値の書き込み先]",
  "戻り値": "[result: 結果]",
  "副作用": "[telemetry を更新する]",
  "エラー": "[root が範囲外、または stability の長さが合わない時は std::invalid_argument を投げる]"
} */
SeismicResult probe_node(const StructuralGraph& graph,
                         const std::vector<std::vector<std::pair<std::uint32_t, double>>>& adjacency,
                         std::span<const double> stability, std::uint32_t root, ProbeKind kind,
                         const SeismicParams& params, SeismicTelemetry& telemetry);

/* {
  "責務": "[node_intensity: 1つの節の SeismicIntensity（固定 ProbeSet の先頭 probes_per_square 件の CollapseMagnitude の平均）を返す]",
  "処理": "[1: 固定 ProbeSet の先頭から probe を加える] [2: CollapseMagnitude（局所＋伝播）の平均を求める]",
  "引数": "[context: 解析の文脈（隣接表と安定度を使う）] [stability: 節の安定度（reinforcement の反映後の値）] [root: 節の添字] [amplification: 増幅率の平均の書き込み先]",
  "戻り値": "[intensity: 震度（連続値）]",
  "副作用": "[context.telemetry を更新する]"
} */
double node_intensity(TurnContext& context, std::span<const double> stability, std::uint32_t root,
                      double& amplification);

/* {
  "責務": "[build_turn_context: 1手番の SeismicMap と FaultLine を作る。重要地点は安定度の低い順に上限まで選ぶ]",
  "処理": "[1: 入力を検査する] [2: 重要地点を安定度の昇順（同点は節の添字の昇順）で選ぶ] [3: 各重要地点の震度と安定の余裕を求める] [4: 震度の高い震源から、有界な辺の探索で断層を求める]",
  "引数": "[graph: 構造グラフ] [params: 調整値]",
  "戻り値": "[context: 解析の文脈]",
  "副作用": "[なし]",
  "エラー": "[validate_graph と validate_params の失敗を伝える]"
} */
TurnContext build_turn_context(const StructuralGraph& graph, const SeismicParams& params);

/* {
  "責務": "[evaluate_candidate: 候補手の AttackSeismicGain・ReinforcementGain・SeismicScore を求める（TurnContext を共有して再計算は補強の差分のみ）]",
  "処理": "[1: 刺激した節の震度の最大を AttackSeismicGain とする] [2: 補強した安定度で重要地点の震度を再計算し、低下の合計を ReinforcementGain とする] [3: alpha と beta と gamma の重み付き和を SeismicScore とする] [4: 基本評価が下限以上かを判定する]",
  "引数": "[context: 解析の文脈] [candidate: 候補手の刺激と補強と基本評価]",
  "戻り値": "[score: 震度評価の内訳]",
  "副作用": "[context.telemetry を更新する]",
  "エラー": "[節の識別子が範囲外なら std::invalid_argument を投げる]"
} */
CandidateScore evaluate_candidate(TurnContext& context, const CandidateSignal& candidate);

/* {
  "責務": "[choose_seismic_candidate: 上位 root_top_n 件の候補から、下限を満たし SeismicScore が最大のものを選ぶ]",
  "処理": "[1: 入力順（基本評価の順を想定）の先頭 root_top_n 件を評価する] [2: 下限を満たす候補の中で最大を選ぶ（同点は先に出た候補）]",
  "引数": "[context: 解析の文脈] [candidates: 候補手の一覧（基本評価の降順を想定）]",
  "戻り値": "[index: 選んだ候補の添字。下限を満たす候補が無ければ空]",
  "副作用": "[context.telemetry を更新する]",
  "エラー": "[evaluate_candidate の失敗を伝える]"
} */
std::optional<std::size_t> choose_seismic_candidate(TurnContext& context, std::span<const CandidateSignal> candidates);

} // namespace kadoka::seismic_radar
