#pragma once

/* {
  "責務": "[震度レーダー（#390）の純粋部分: 盤面の構造を節点と依存辺の小さなグラフで表し、固定の摂動 ProbeSet の伝播から SeismicMap・FaultLine・Epicenter・SeismicScore を求める。Core の局面と合法手には依存しない]",
  "依存": "[標準ライブラリのみ]"
} */

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace kadoka::seismic {

/* {
  "責務": "[StructuralFeatureType: 構造節点が表す盤面構造の種類（#390 の v0 の structural features）]",
  "値": "[SquareControl: 升の利き] [Defender: 守り駒] [Attacker: 攻め駒] [PinSupport: 釘付けと支えの依存] [OpenLine: 開いた筋] [KingZoneCover: 王域の守り] [PieceMobility: 駒の利き数] [EscapeSquare: 王の逃げ道] [MaterialSupport: 駒の支えの関係]"
} */
enum class StructuralFeatureType : std::uint8_t {
    SquareControl,
    Defender,
    Attacker,
    PinSupport,
    OpenLine,
    KingZoneCover,
    PieceMobility,
    EscapeSquare,
    MaterialSupport,
};

/* {
  "責務": "[ProbeKind: 固定 ProbeSet の摂動の種類（#390 の v0 probe の先頭4件）]",
  "値": "[ControlPressure: 利きへの圧力] [DefenderRemoval: 守りの除去感度] [AttackerAddition: 攻めの追加感度] [LineOpenClose: 筋の開閉感度]",
  "補足": "[KeySquareOccupation と MobilityReduction は合法手と駒の可動域（Core）に依存するため未実装（依存: #217 の Core 情報）]"
} */
enum class ProbeKind : std::uint8_t {
    ControlPressure,
    DefenderRemoval,
    AttackerAddition,
    LineOpenClose,
};

/* {
  "責務": "[PropagationDirection: 摂動が依存辺をたどる向き。Forward は支えから依存先へ、Backward は依存先から支えへ、Both は両方]",
  "値": "[Forward] [Backward] [Both]"
} */
enum class PropagationDirection : std::uint8_t {
    Forward,
    Backward,
    Both,
};

/* {
  "責務": "[StructuralNode: 盤面の構造を表す節点（種類・升・安定度）]",
  "フィールド": "[id: 節点の識別子（グラフ内で一意）] [type: 構造の種類] [square: 升の番号（0以上80以下の9x9の添字。Core の升との対応は adapter の責務）] [stability: 安定度（[0,1]。1 は揺れに強く、0 は崩れやすい）]",
  "補足": "[Core 非依存の入力。局面から節点を作る adapter は未実装（依存: #217 Core・探索）]"
} */
struct StructuralNode {
    // 節点の識別子（グラフ内で一意）
    std::uint32_t id = 0;
    // 構造の種類
    StructuralFeatureType type = StructuralFeatureType::SquareControl;
    // 升の番号（0以上80以下）
    int square = 0;
    // 安定度（[0,1]）
    double stability = 1.0;
};

/* {
  "責務": "[StructuralEdge: 支えと依存の関係を表す辺。支えが崩れると依存先へ伝わる]",
  "フィールド": "[support: 支え側の節点の識別子] [dependent: 依存先の節点の識別子] [coupling: 伝わりやすさ（[0,1]）]"
} */
struct StructuralEdge {
    // 支え側の節点の識別子
    std::uint32_t support = 0;
    // 依存先の節点の識別子
    std::uint32_t dependent = 0;
    // 伝わりやすさ（[0,1]）
    double coupling = 0.0;
};

/* {
  "責務": "[StructuralGraph: 局所の構造依存グラフ（節点と辺）をまとめる]",
  "フィールド": "[nodes: 節点の一覧（最大256件）] [edges: 依存辺の一覧]"
} */
struct StructuralGraph {
    // 節点の一覧（最大256件）
    std::vector<StructuralNode> nodes;
    // 依存辺の一覧
    std::vector<StructuralEdge> edges;
};

/* {
  "責務": "[SeismicParams: 震度レーダーの調整値をまとめる。既定値は #390 の上限と、同じ桁の既存の既定値（根拠は補足）]",
  "フィールド": "[probe_magnitude: 摂動の大きさ（[0,1]。既定 0.5 は fear_lab の既定の桁）] [propagation_depth: 伝播の深さ（1以上3以下。#390 の上限）] [collapse_threshold: 崩壊とみなす損傷の下限（[0,1)。既定 0.1 は specialty の既定の桁）] [important_squares: SeismicMap に残す升の数（1以上16以下）] [probes_per_square: 1升あたりの probe の数（1以上4以下）] [fault_threshold: 高震度とみなす強さの下限（[0,1]）] [fault_lines_max: 残す FaultLine の数（1以上）] [alpha: AttackSeismicGain の重み] [beta: ReinforcementGain の重み] [gamma: BaseValue の重み] [strength_floor: 候補の BaseValue の下限（[-1,1]）] [root_top_n: 評価する根の候補数（1以上8以下）]",
  "補足": "[alpha・beta・gamma は score_fusion の既定の重み 1.0 に合わせた値（#390）。strength_floor は評価値の範囲 [-1,1] の半分（#390）。fault_threshold と fault_lines_max は仕様が未確定のため既存の桁に合わせた値（#390）]"
} */
struct SeismicParams {
    // 摂動の大きさ（[0,1]）。既定値は fear_lab の既定の桁 0.5 に合わせた
    double probe_magnitude = 0.5; // #390
    // 伝播の深さ（1以上3以下）。上限は #390 の v0 の値
    int propagation_depth = 3; // #390
    // 崩壊とみなす損傷の下限（[0,1)）。既定値は specialty の既定の桁 0.1 に合わせた
    double collapse_threshold = 0.1; // #390
    // SeismicMap に残す升の数（1以上）。既定値は #390 の important_squares
    int important_squares = 16; // #390
    // 1升あたりの probe の数（1以上4以下）。上限は #390 の probes_per_square
    int probes_per_square = 4; // #390
    // 高震度とみなす強さの下限（[0,1]）。既定値は collapse_threshold と同じ桁に合わせた
    double fault_threshold = 0.1; // #390
    // 残す FaultLine の数（1以上）。既定値は #390 の桁（根の候補数の上限と同程度）
    std::size_t fault_lines_max = 8; // #390
    // AttackSeismicGain の重み（0以上）。既定値は score_fusion の既定の重み 1.0 に合わせた
    double alpha = 1.0; // #390
    // ReinforcementGain の重み（0以上）。既定値は score_fusion の既定の重み 1.0 に合わせた
    double beta = 1.0; // #390
    // BaseValue の重み（0以上）。既定値は score_fusion の既定の重み 1.0 に合わせた
    double gamma = 1.0; // #390
    // 候補の BaseValue の下限（[-1,1]）。既定値は評価値の範囲の半分に合わせた
    double strength_floor = -0.5; // #390
    // 評価する根の候補数（1以上8以下）。上限は #390 の root_top_n
    int root_top_n = 8; // #390

    /* {
      "責務": "[operator==: 2つの調整値が全てのフィールドで等しいかを返す（TurnSeismicCache が調整値の変更を検知するために使う）]",
      "処理": "[1: 全フィールドを既定の比較で比べる]",
      "引数": "[lhs: 比べる調整値] [rhs: 比べる調整値]",
      "戻り値": "[equal: 全て等しければ真]",
      "副作用": "[なし]",
      "エラー": "[なし]"
    } */
    friend bool operator==(const SeismicParams& lhs, const SeismicParams& rhs) = default;
};

/* {
  "責務": "[SeismicResult: 1つの節点への摂動の結果（局所の損傷・伝播の損傷・増幅率・伝播の深さ・広がり）]",
  "フィールド": "[local_damage: 摂動した節点の局所の損傷（0以上）] [propagated_damage: 他の節点へ伝わった損傷の合計（0以上）] [amplification: 増幅率（(局所+伝播)/局所。局所が0なら0）] [propagation_depth: 損傷が閾値を超えて伝わった最も深い層（0は伝わらない）] [propagation_breadth: 閾値を超えた節点の数]"
} */
struct SeismicResult {
    // 摂動した節点の局所の損傷
    double local_damage = 0.0;
    // 他の節点へ伝わった損傷の合計
    double propagated_damage = 0.0;
    // 増幅率（局所が0なら0）
    double amplification = 0.0;
    // 損傷が閾値を超えて伝わった最も深い層
    int propagation_depth = 0;
    // 閾値を超えた節点の数
    int propagation_breadth = 0;
};

/* {
  "責務": "[NodeSeismic: 節点ごとの震度（probe を平均した結果と地盤の強さ）]",
  "フィールド": "[node_id: 節点の識別子] [stability: 入力の安定度] [intensity: SeismicIntensity（probe の崩壊量の平均、連続値）] [stability_reserve: StabilityReserve（1 - intensity を [0,1] に頭打ちした値）] [result: probe の結果の平均（深さと広がりは最大）]"
} */
struct NodeSeismic {
    // 節点の識別子
    std::uint32_t node_id = 0;
    // 入力の安定度
    double stability = 1.0;
    // SeismicIntensity（連続値）
    double intensity = 0.0;
    // StabilityReserve（[0,1]）
    double stability_reserve = 1.0;
    // probe の結果の平均
    SeismicResult result;
};

/* {
  "責務": "[SquareIntensity: 升ごとの最大震度]",
  "フィールド": "[square: 升の番号] [intensity: その升にある節点の SeismicIntensity の最大]"
} */
struct SquareIntensity {
    // 升の番号
    int square = 0;
    // 最大の SeismicIntensity
    double intensity = 0.0;
};

/* {
  "責務": "[SeismicMap: 節点ごとの震度と、震度の高い重要な升の一覧]",
  "フィールド": "[nodes: 節点の震度（節点の識別子の昇順）] [squares: 重要な升（震度の降順、同点は升の昇順）]"
} */
struct SeismicMap {
    // 節点の震度（節点の識別子の昇順）
    std::vector<NodeSeismic> nodes;
    // 重要な升（震度の降順）
    std::vector<SquareIntensity> squares;
};

/* {
  "責務": "[FaultLine: 高震度の節点が支えの辺で連なる断層線]",
  "フィールド": "[path: 支えから依存先へ並ぶ節点の識別子] [score: 経路上の SeismicIntensity の平均]"
} */
struct FaultLine {
    // 支えから依存先へ並ぶ節点の識別子
    std::vector<std::uint32_t> path;
    // 経路上の SeismicIntensity の平均
    double score = 0.0;
};

/* {
  "責務": "[SeismicAnalysis: 盤面の震度解析の結果（震度地図と断層線）をまとめる。候補の評価の入力に使う]",
  "フィールド": "[map: SeismicMap] [fault_lines: FaultLine の一覧（スコアの降順、同点は経路の昇順）]"
} */
struct SeismicAnalysis {
    // 震度地図
    SeismicMap map;
    // 断層線
    std::vector<FaultLine> fault_lines;
};

/* {
  "責務": "[CandidateEffect: 根の候補手の効果。Core の着手から作る adapter は未実装のため、呼び出し側が節点の集合で与える]",
  "フィールド": "[index: 候補の添字] [stimulated_nodes: 揺さぶる節点（敵側の刺激）] [reinforced_nodes: 補強する節点（自陣側）] [reinforce_amount: 補強の大きさ（[0,1]）] [base_value: 候補の基礎評価（[-1,1]）]"
} */
struct CandidateEffect {
    // 候補の添字
    std::size_t index = 0;
    // 揺さぶる節点（敵側の刺激）
    std::vector<std::uint32_t> stimulated_nodes;
    // 補強する節点（自陣側）
    std::vector<std::uint32_t> reinforced_nodes;
    // 補強の大きさ（[0,1]）
    double reinforce_amount = 0.0;
    // 候補の基礎評価（[-1,1]）
    double base_value = 0.0;
};

/* {
  "責務": "[CandidateScore: 候補の震度スコアと、その内訳（震源・攻めの利得・守りの利得）]",
  "フィールド": "[index: 候補の添字] [attack_seismic_gain: 揺さぶった節点の最大の強さ（断層線に含まれる節点は断層線のスコアも比べる）] [epicenter: 利得が最大の節点（刺激が無ければ nothing）] [reinforcement_gain: 補強による利得の合計] [base_value: 基礎評価] [seismic_score: alpha*攻め + beta*守り + gamma*基礎評価] [above_floor: 基礎評価が strength_floor 以上か]"
} */
struct CandidateScore {
    // 候補の添字
    std::size_t index = 0;
    // 揺さぶった節点の最大の強さ
    double attack_seismic_gain = 0.0;
    // 利得が最大の節点（震源）
    std::optional<std::uint32_t> epicenter;
    // 補強による利得の合計
    double reinforcement_gain = 0.0;
    // 候補の基礎評価
    double base_value = 0.0;
    // SeismicScore
    double seismic_score = 0.0;
    // 基礎評価が strength_floor 以上か
    bool above_floor = false;
};

/* {
  "責務": "[probe_kind_name: 摂動の種類の機械名を返す]",
  "処理": "[1: 種類ごとの固定の名前を返す]",
  "引数": "[kind: 摂動の種類]",
  "戻り値": "[name: 機械名（静的な領域）]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
[[nodiscard]] std::string_view probe_kind_name(ProbeKind kind);

/* {
  "責務": "[fixed_probe_set: 固定の順序の ProbeSet の先頭 count 件を返す]",
  "処理": "[1: count が 1 以上 4 以下か確かめ、外れたら invalid_argument] [2: 固定の順序（ControlPressure・DefenderRemoval・AttackerAddition・LineOpenClose）の先頭 count 件を返す]",
  "引数": "[count: 1升あたりの probe の数（1以上4以下）]",
  "戻り値": "[kinds: 摂動の種類の列]",
  "副作用": "[なし]",
  "エラー": "[count が 1 未満または 4 を超える場合は invalid_argument]"
} */
[[nodiscard]] std::vector<ProbeKind> fixed_probe_set(int count);

/* {
  "責務": "[analyze_seismic: 構造グラフから、固定 ProbeSet の伝播で SeismicMap と FaultLine を求める]",
  "処理": "[1: グラフと調整値を検査する] [2: 節点の識別子の昇順に並べ、辺を支えと依存の両方向の隣接表にする] [3: 節点と probe ごとに、局所の損傷と有界な層の伝播を求める] [4: 節点の震度を probe の平均で求め、StabilityReserve を作る] [5: 升ごとの最大震度から重要な升を選ぶ] [6: 震度が閾値以上の節点を支えの辺でたどり、断層線を列挙して上位を残す]",
  "引数": "[graph: 構造グラフ] [params: 調整値]",
  "戻り値": "[analysis: 震度地図と断層線]",
  "副作用": "[なし]",
  "エラー": "[節点や辺が不正（識別子の重複・範囲外の値・未知の節点）や調整値が範囲外の場合は invalid_argument。節点が256件を超える場合も invalid_argument]",
  "補足": "[伝播は Core の局面を変えず、節点の値だけを読む。探索の数は有界（深さ・断層線の列挙数の上限）で、無限の伝播はしない]"
} */
[[nodiscard]] SeismicAnalysis analyze_seismic(const StructuralGraph& graph, const SeismicParams& params);

/* {
  "責務": "[score_candidates: 根の候補ごとに、攻めの利得・震源・守りの利得・SeismicScore を求める]",
  "処理": "[1: 候補の数が root_top_n 以下か、各値が範囲内かを確かめる] [2: 断層線に含まれる節点ごとの最大の断層線スコアを作る] [3: 揺さぶる節点の強さ（震度と断層線スコアの大きい方）の最大を攻めの利得とし、その節点を震源にする] [4: 補強する節点ごとに min(補強量, 1 - 安定度) * 震度 を合計する] [5: alpha・beta・gamma で SeismicScore を求め、基礎評価が strength_floor 以上かを記録する]",
  "引数": "[analysis: analyze_seismic の結果] [candidates: 根の候補の効果] [params: 調整値]",
  "戻り値": "[scores: 候補ごとの CandidateScore（入力の順）]",
  "副作用": "[なし]",
  "エラー": "[候補が root_top_n を超える、補強量や基礎評価が範囲外、値が非有限の場合は invalid_argument。未知の節点を参照する場合は out_of_range]",
  "補足": "[候補ごとに震度を再計算しない。SeismicMap は根で一度だけ作り、候補間で共有する]"
} */
[[nodiscard]] std::vector<CandidateScore> score_candidates(const SeismicAnalysis& analysis,
                                                           std::span<const CandidateEffect> candidates,
                                                           const SeismicParams& params);

/* {
  "責務": "[choose_candidate: 基礎評価の下限を満たす候補のうち、SeismicScore が最大のものを選ぶ]",
  "処理": "[1: above_floor が真の候補だけを対象にする] [2: SeismicScore の最大を選ぶ。同点は先に並ぶ候補（入力の順）を選ぶ] [3: 対象が無ければ nothing を返す]",
  "引数": "[scores: score_candidates の結果]",
  "戻り値": "[position: 選んだ候補の scores 内の位置。対象が無ければ nothing]",
  "副作用": "[なし]",
  "エラー": "[なし]",
  "補足": "[下限を満たす候補が無い場合の扱い（既存の手へ戻すか、評価を外すか）は呼び出し側が決める]"
} */
[[nodiscard]] std::optional<std::size_t> choose_candidate(std::span<const CandidateScore> scores);

/* {
  "責務": "[SeismicTelemetry: 震度解析の観測値（#390 の telemetry: PropagationDepth・PropagationBreadth・Amplification と震度の要約）]",
  "フィールド": "[node_count: 節点の数] [fault_line_count: 断層線の数] [max_propagation_depth: 節点の伝播の深さの最大] [max_propagation_breadth: 節点の伝播の広がりの最大] [max_amplification: 節点の増幅率の最大] [max_intensity: SeismicIntensity の最大]",
  "補足": "[出力先（探索の telemetry 規約 #384）は未実装のため、集計値の構造体だけを定義する]"
} */
struct SeismicTelemetry {
    // 節点の数
    std::size_t node_count = 0;
    // 断層線の数
    std::size_t fault_line_count = 0;
    // 節点の伝播の深さの最大
    int max_propagation_depth = 0;
    // 節点の伝播の広がりの最大
    int max_propagation_breadth = 0;
    // 節点の増幅率の最大
    double max_amplification = 0.0;
    // SeismicIntensity の最大
    double max_intensity = 0.0;
};

/* {
  "責務": "[summarize_telemetry: 震度解析の結果から telemetry の要約（深さ・広がり・増幅率・震度の最大）を求める]",
  "処理": "[1: 節点ごとの probe の結果の深さ・広がり・増幅率と震度の最大を取る] [2: 節点数と断層線数を数える] [3: 節点が無ければ全て0の要約を返す]",
  "引数": "[analysis: analyze_seismic の結果]",
  "戻り値": "[telemetry: 要約]",
  "副作用": "[なし]",
  "エラー": "[なし]",
  "補足": "[Core の局面を読まず、解析結果の値だけから作る]"
} */
[[nodiscard]] SeismicTelemetry summarize_telemetry(const SeismicAnalysis& analysis);

/* {
  "責務": "[TurnSeismicCache: 1手の文脈の中で震度解析（SeismicAnalysis）を1回だけ作り、候補ごとに共有する単一枠のキャッシュ（#390 の TurnContext cache）]",
  "フィールド": "[key_: 呼び出し側が与えた手の識別子（局面の識別子など。未設定は nothing）] [params_: 解析に使った調整値] [analysis_: 保持している解析結果] [compute_count_: 解析を実行した回数]",
  "補足": "[手の識別子は呼び出し側が与える。同じ識別子で節点グラフを変えた場合の一致の確認は行わない（呼び出し側の責務）。Core の局面からの識別子の作成は未実装（依存: #217）]"
} */
class TurnSeismicCache {
  public:
    /* {
      "責務": "[analysis_for: 手の識別子と調整値が前回と同じなら保持している解析を返し、違えば解析を作り直す]",
      "処理": "[1: 識別子と調整値が前回と同じで解析を保持していれば、その解析を返す] [2: 違えば analyze_seismic で解析を作り直し、識別子と調整値を記録する] [3: 解析の実行回数を1増やす]",
      "引数": "[turn_key: 手の識別子] [graph: 構造グラフ（作り直す時だけ使う）] [params: 調整値]",
      "戻り値": "[analysis: 保持している解析への参照（次の呼び出しまで有効）]",
      "副作用": "[キャッシュの内容と解析の実行回数を変更する]",
      "エラー": "[analyze_seismic と同じ（不正な入力は invalid_argument、未知の節点は out_of_range）。エラー時はキャッシュを変更しない]"
    } */
    [[nodiscard]] const SeismicAnalysis& analysis_for(std::uint64_t turn_key, const StructuralGraph& graph,
                                                      const SeismicParams& params);

    /* {
      "責務": "[compute_count: これまでに analyze_seismic を実行した回数を返す（キャッシュが効いているかの検査に使う）]",
      "処理": "[1: 実行回数を返す]",
      "引数": "[なし]",
      "戻り値": "[count: 実行回数]",
      "副作用": "[なし]",
      "エラー": "[なし]"
    } */
    [[nodiscard]] std::size_t compute_count() const noexcept;

    /* {
      "責務": "[clear: キャッシュの内容を捨てる（次の analysis_for は必ず解析を作る）]",
      "処理": "[1: 手の識別子と解析を未設定にする] [2: 実行回数は保つ]",
      "引数": "[なし]",
      "戻り値": "[なし]",
      "副作用": "[キャッシュの内容を変更する]",
      "エラー": "[なし]"
    } */
    void clear() noexcept;

  private:
    // 保持している手の識別子（未設定は nothing）
    std::optional<std::uint64_t> key_;
    // 解析に使った調整値
    SeismicParams params_;
    // 保持している解析結果
    std::optional<SeismicAnalysis> analysis_;
    // 解析を実行した回数
    std::size_t compute_count_ = 0;
};

} // namespace kadoka::seismic
