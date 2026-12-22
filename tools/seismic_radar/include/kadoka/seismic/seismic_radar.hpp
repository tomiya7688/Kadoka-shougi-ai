#pragma once

// {
//   責務: [震度レーダー v0: 構造ノードと依存辺のグラフに固定 probe を加え、有界な伝播で震度マップ・断層線・候補手の攻撃/補強利得を返す],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::seismic {

using NodeId = std::uint32_t;

// {
//   責務: [StructuralFeatureType: 構造ノードが表す盤面特徴の種類],
//   補足: [v0 は種類を記録するだけで、伝播の計算には使わない]
// }
enum class StructuralFeatureType : std::uint8_t {
    SquareControl,
    Defender,
    Attacker,
    PinSupport,
    OpenLine,
    KingZoneCover,
    Mobility,
    EscapeSquare,
    MaterialSupport,
};

// {
//   責務: [StructuralNode: 升に結びついた1つの構造特徴（地点）],
//   フィールド: [id: グラフ内で一意な識別子] [type: 特徴の種類] [square: 升の番号（0〜80）] [own: 自陣の特徴なら true]
//              [stability: 安定度（[0, 1]、1 は強い地盤）] [importance: probe 地点の選択に使う重要度（[0, 1]）]
// }
struct StructuralNode {
    NodeId id = 0;
    StructuralFeatureType type = StructuralFeatureType::SquareControl;
    std::uint8_t square = 0;
    bool own = true;
    double stability = 1.0;
    double importance = 1.0;
};

// {
//   責務: [StructuralEdge: 支えが崩れると依存先が影響を受ける依存辺],
//   フィールド: [support: 支えとなるノード] [dependent: 依存先のノード] [coupling: 伝わりやすさ（[0, 1]）]
// }
struct StructuralEdge {
    NodeId support = 0;
    NodeId dependent = 0;
    double coupling = 0.0;
};

// {
//   責務: [StructuralGraph: 震度計算の入力となる小さな局所依存グラフ],
//   フィールド: [nodes: 構造ノードの列] [edges: 依存辺の列]
//   補足: [入力は検証関数 validate_graph で確かめる。盤面からの生成は v0 の範囲外（#390）]
// }
struct StructuralGraph {
    std::vector<StructuralNode> nodes{};
    std::vector<StructuralEdge> edges{};
};

// {
//   責務: [ProbeKind: 固定 probe の種類（局面を変えない仮想の特徴変更）（#390）],
//   補足: [合法局面とは混同しない。v0 では種類は記録だけに使い、伝播の計算は強さだけで行う（種類ごとの伝播規則は #390 の後続）]
// }
enum class ProbeKind : std::uint8_t {
    ControlPressure,
    DefenderRemoval,
    LineOpen,
    MobilityReduction,
};

// {
//   責務: [Probe: 地点に加える1つの仮想摂動（#390）],
//   フィールド: [kind: probe の種類] [strength: 摂動の強さ（(0, 1]）]
// }
struct Probe {
    ProbeKind kind = ProbeKind::ControlPressure;
    double strength = 0.0;
};

// {
//   責務: [SeismicConfig: 震度計算の有界な上限と重み（すべて仮の値、#390）],
//   フィールド: [important_squares: 重要地点の数の上限（既定 16）] [probes_per_square: 地点ごとの probe 数（1〜4）]
//              [propagation_depth: 伝播の深さの上限（1〜3）] [root_top_n: 震度で測る候補の数]
//              [min_damage: 伝播を打ち切る損傷の下限] [fault_threshold: 断層線とみなす総伝播量の下限]
//              [alpha: 攻撃利得の重み] [beta: 補強利得の重み] [gamma: 基本価値の重み] [strength_floor: 基本価値の下限]
//   補足: [既定値はすべて #390 の仮の値。実測後に決める]
// }
struct SeismicConfig {
    std::size_t important_squares = 16; // #390 仮
    std::size_t probes_per_square = 4;  // #390 仮
    int propagation_depth = 3;          // #390 仮
    std::size_t root_top_n = 8;         // #390 仮
    double min_damage = 0.01;           // #390 仮
    double fault_threshold = 0.1;       // #390 仮
    double alpha = 1.0;                 // #390 仮
    double beta = 1.0;                  // #390 仮
    double gamma = 1.0;                 // #390 仮
    double strength_floor = 0.0;        // #390 仮
};

// {
//   責務: [SeismicResult: 1地点・1 probe の伝播結果],
//   フィールド: [local_damage: 局所損傷] [propagated_damage: 伝播した損傷の総和] [amplification: 増幅率（局所が 0 なら 0）]
//              [propagation_depth: 到達した最大の深さ] [visited_nodes: 訪問したノード数（起点を含む）]
//              [depth_limit_reached: 深さの上限で伝播が止まったか] [path: 最も深く届いた経路（起点から終点まで）]
// }
struct SeismicResult {
    double local_damage = 0.0;
    double propagated_damage = 0.0;
    double amplification = 0.0;
    int propagation_depth = 0;
    std::size_t visited_nodes = 0;
    bool depth_limit_reached = false;
    std::vector<NodeId> path{};
};

// {
//   責務: [SeismicMapEntry: 震度マップの1地点の集計値],
//   フィールド: [node: 地点のノード] [intensity: 震度（probe 平均の局所損傷と伝播損傷の和）]
//              [amplification: 平均増幅率] [propagation_depth: 最大伝播深さ] [stability_reserve: 1 - intensity を [0, 1] に丸めた値]
// }
struct SeismicMapEntry {
    NodeId node = 0;
    double intensity = 0.0;
    double amplification = 0.0;
    int propagation_depth = 0;
    double stability_reserve = 0.0;
};

// {
//   責務: [FaultLine: 依存関係で連なる脆弱な経路],
//   フィールド: [path: 起点から終点までのノード列（2 以上）] [strength: 経路の総伝播量]
// }
struct FaultLine {
    std::vector<NodeId> path{};
    double strength = 0.0;
};

// {
//   責務: [SeismicTelemetry: 震度計算の観測値（調整と検証に使う）],
//   フィールド: [probes_applied: 適用した probe の数] [nodes_visited: 訪問したノードの総数]
//              [max_propagation_depth: 最大伝播深さ] [depth_limit_reached: 深さの上限で止まった probe があるか]
// }
struct SeismicTelemetry {
    std::size_t probes_applied = 0;
    std::size_t nodes_visited = 0;
    int max_propagation_depth = 0;
    bool depth_limit_reached = false;
};

// {
//   責務: [SeismicAnalysis: 1局面で1回だけ作る震度マップ・断層線・テレメトリ（TurnContext で候補間に共有する）],
//   フィールド: [map: 重要地点ごとの震度マップ] [fault_lines: 断層線（強さの降順）] [telemetry: 観測値]
// }
struct SeismicAnalysis {
    std::vector<SeismicMapEntry> map{};
    std::vector<FaultLine> fault_lines{};
    SeismicTelemetry telemetry{};
};

// {
//   責務: [StabilityChange: 候補手が1つの構造ノードの安定度へ与える変化],
//   フィールド: [node: 変化させるノード] [delta: 安定度の加算量（[-1, 1]、結果は [0, 1] に丸める）]
// }
struct StabilityChange {
    NodeId node = 0;
    double delta = 0.0;
};

// {
//   責務: [CandidateEffect: 候補手の基本価値と構造への影響],
//   フィールド: [label: 候補の表示名] [base_value: 基本価値（有限値）] [changes: 安定度の変化の列]
// }
struct CandidateEffect {
    std::string label{};
    double base_value = 0.0;
    std::vector<StabilityChange> changes{};
};

// {
//   責務: [CandidateScore: 候補手1件の震度評価],
//   フィールド: [index: 入力候補の位置] [evaluated: 震度で測ったか（上位 root_top_n 件のみ true）] [eligible: 強さの床を満たし選べるか]
//              [attack_gain: 攻撃震度利得] [reinforcement_gain: 自陣補強利得] [score: SeismicScore] [epicenter: 敵側で震度の増加が最大の地点]
// }
struct CandidateScore {
    std::size_t index = 0;
    bool evaluated = false;
    bool eligible = false;
    double attack_gain = 0.0;
    double reinforcement_gain = 0.0;
    double score = 0.0;
    std::optional<NodeId> epicenter{};
};

// {
//   責務: [SeismicSelection: 候補手の選択結果と各候補の評価],
//   フィールド: [chosen: 選んだ候補の入力位置（有効な候補が無ければ nullopt）] [scores: 入力候補と同じ順の評価]
// }
struct SeismicSelection {
    std::optional<std::size_t> chosen{};
    std::vector<CandidateScore> scores{};
};

// {
//   責務: [validate_graph: グラフと設定が仕様の範囲内かを確かめる],
//   処理: [1: 値が有限で範囲内かを確かめる] [2: id の一意性と辺の端点の存在を確かめる] [3: 自己ループを拒否する] [4: 設定の範囲を確かめる],
//   引数: [graph: 検査するグラフ] [config: 検査する設定],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [範囲外・未知の id・重複 id は std::invalid_argument]
// }
void validate_graph(const StructuralGraph& graph, const SeismicConfig& config);

// {
//   責務: [fixed_probe_set: 固定の probe 集合を返す（決定的で、局面に依存しない）],
//   処理: [1: 4種の probe を既定の強さで並べる],
//   引数: [なし],
//   戻り値: [probes: probe の列（順序は固定）],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<Probe> fixed_probe_set();

// {
//   責務: [probe_node: 1地点に1つの probe を加え、有界な伝播の結果を返す],
//   処理: [1: 局所損傷を計算する] [2: 深さごとに依存辺をたどり、未訪問の依存先へ損傷を伝える] [3: 深さの上限で止める] [4: 最も深く届いた経路を取り出す],
//   引数: [graph: 検証済みのグラフ] [origin: 起点のノード] [probe: 加える probe] [config: 上限の設定],
//   戻り値: [result: 伝播の結果],
//   副作用: [なし],
//   エラー: [起点が存在しない場合は std::invalid_argument]
//   補足: [各ノードは1回の probe で最大1回だけ訪問する。循環があっても止まる]
// }
SeismicResult probe_node(const StructuralGraph& graph, NodeId origin, const Probe& probe, const SeismicConfig& config);

// {
//   責務: [analyze: 重要地点へ固定 probe を加え、震度マップと断層線を1回だけ作る],
//   処理: [1: 設定と入力を検証する] [2: 重要地点を重要度の降順で選ぶ] [3: 地点ごとに probe を適用して震度を集計する] [4: 断層線を抽出し強さの降順に並べる],
//   引数: [graph: 検証済みのグラフ] [config: 震度計算の設定],
//   戻り値: [analysis: 震度マップ・断層線・テレメトリ],
//   副作用: [なし],
//   エラー: [入力の検証に失敗すると std::invalid_argument]
//   補足: [同じ入力と設定なら同じ結果を返す。学習は行わない]
// }
SeismicAnalysis analyze(const StructuralGraph& graph, const SeismicConfig& config);

// {
//   責務: [select_seismic_candidate: 候補手を震度で評価し、強さの床を満たす SeismicScore 最大の候補を選ぶ],
//   処理: [1: 基本価値の高い順に上位 root_top_n 件を選ぶ] [2: 変化後の安定度で震度を再計算する] [3: 攻撃利得・補強利得・震源を求める] [4: 強さの床を満たす候補から最大の SeismicScore を選ぶ],
//   引数: [graph: 検証済みのグラフ] [analysis: 元の局面の震度（analyze の結果）] [candidates: 候補手の列] [config: 震度計算の設定],
//   戻り値: [selection: 選んだ候補と各候補の評価],
//   副作用: [なし],
//   エラー: [変化の未知の id・範囲外の変化量・非有限の基本価値は std::invalid_argument]
//   補足: [同点は入力順で先の候補。候補が無ければ chosen は nullopt]
// }
SeismicSelection select_seismic_candidate(const StructuralGraph& graph, const SeismicAnalysis& analysis,
                                          const std::vector<CandidateEffect>& candidates, const SeismicConfig& config);

} // namespace kadoka::seismic
