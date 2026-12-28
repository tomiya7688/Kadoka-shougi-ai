#pragma once

/* {"責務": "盤面を通行コスト付き有向グラフ（AttackGraph）として扱い、相手玉の GoalSet までの攻撃路を工事費の最小化で求める（大工の血税）", "依存": "標準ライブラリのみ"} */

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::attack_route {

// 盤面の筋・段の数（将棋盤は 9 x 9）と、升目の総数。
inline constexpr std::size_t kBoardFiles = 9;
inline constexpr std::size_t kBoardRanks = 9;
inline constexpr std::size_t kSquareCount = kBoardFiles * kBoardRanks;

using NodeId = std::size_t;
using EdgeId = std::size_t;

/* {"責務": {"CostKind": "工事費の内訳の種類を表す。ledger と内訳の添字に使う"}, "処理": ["なし（列挙体）"]} */
enum class CostKind : std::size_t {
    Move = 0,
    ObstacleRemoval,
    Exchange,
    Sacrifice,
    Danger,
    Tempo,
    Congestion,
    Uncertainty,
};

// 工事費の種類の数。
inline constexpr std::size_t kCostKindCount = 8;

/* {"責務": {"EdgeCost": "辺1本の工事費の内訳（非負の費用と、成り・支援による減額 benefit）を保持する"}, "処理": ["1: 費用の各項を非負の有限値として保持する", "2: benefit は費用合計からの減額として扱う"], "フィールド": {"move": "攻撃駒を運ぶ手数の費用", "obstacle_removal": "相手駒を除去する費用", "exchange": "交換の費用", "sacrifice": "駒を捨てる費用", "danger": "相手の利きの危険", "tempo": "完成までの時間", "congestion": "自駒が道を塞ぐ費用", "uncertainty": "不確実性", "benefit": "成り・支援による減額"}, "副作用": "なし", "エラー": "AttackGraph::add_edge が値の不正を検査する"} */
struct EdgeCost {
    double move = 0.0;
    double obstacle_removal = 0.0;
    double exchange = 0.0;
    double sacrifice = 0.0;
    double danger = 0.0;
    double tempo = 0.0;
    double congestion = 0.0;
    double uncertainty = 0.0;
    double benefit = 0.0;
};

/* {"責務": {"construction_total": "費用の8項の合計（benefit を含まない）を返す"}, "処理": ["1: 各費用の項を加算する"], "引数": {"cost": "辺の工事費の内訳"}, "戻り値": {"total": "費用の合計"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] double construction_total(const EdgeCost& cost) noexcept;

/* {"責務": {"edge_weight": "Dijkstra に渡す非負の辺重みを求める"}, "処理": ["1: 費用の合計から benefit を引く", "2: 0 未満になる場合は 0 に切り上げ、負辺を作らない"], "引数": {"cost": "辺の工事費の内訳"}, "戻り値": {"weight": "非負の辺重み"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] double edge_weight(const EdgeCost& cost) noexcept;

/* {"責務": {"Edge": "有向辺1本（始点・終点・工事費・Dijkstra 用の重み）を保持する"}, "フィールド": {"from": "始点の節点", "to": "終点の節点", "cost": "工事費の内訳", "weight": "edge_weight の結果"}} */
struct Edge {
    NodeId from = 0;
    NodeId to = 0;
    EdgeCost cost;
    double weight = 0.0;
};

/* {"責務": {"AttackGraph": "節点と有向辺からなる攻撃路グラフを保持し、辺の追加時に値を検査する"}, "処理": ["1: 節点と辺の添字を範囲内に保つ", "2: 辺の費用を非負の有限値として検査する", "3: 隣接の辺一覧を保つ"], "フィールド": {"edges_": "全辺", "out_": "節点ごとの出辺の添字"}, "副作用": "なし", "エラー": "範囲外の節点・不正な費用で invalid_argument"} */
class AttackGraph {
  public:
    /* {"責務": {"AttackGraph": "節点数を指定して辺のない有向グラフを作る"}, "引数": {"node_count": "初期の節点数"}, "戻り値": {"graph": "作ったグラフ"}, "副作用": "なし", "エラー": "なし"} */
    explicit AttackGraph(std::size_t node_count = 0);

    /* {"責務": {"add_node": "新しい節点を1つ追加する（補助の供給元や目標の節点に使う）"}, "戻り値": {"node": "追加した節点の添字"}, "副作用": "節点数が1増える", "エラー": "なし"} */
    NodeId add_node();

    /* {"責務": {"add_edge": "有向辺を1本追加する"}, "処理": ["1: 節点の範囲を確かめる", "2: 費用の各項を非負の有限値として検査する", "3: 重みを求めて登録する"], "引数": {"from": "始点", "to": "終点", "cost": "工事費の内訳"}, "戻り値": {"id": "追加した辺の添字"}, "副作用": "辺が1本増える", "エラー": "範囲外の節点・不正な費用で invalid_argument"} */
    EdgeId add_edge(NodeId from, NodeId to, const EdgeCost& cost);

    /* {"責務": {"node_count": "節点数を返す"}, "戻り値": {"count": "節点数"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] std::size_t node_count() const noexcept;

    /* {"責務": {"edge_count": "辺の数を返す"}, "戻り値": {"count": "辺の数"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] std::size_t edge_count() const noexcept;

    /* {"責務": {"edge": "添字の辺を返す"}, "引数": {"id": "辺の添字"}, "戻り値": {"edge": "辺への参照"}, "副作用": "なし", "エラー": "範囲外で out_of_range"} */
    [[nodiscard]] const Edge& edge(EdgeId id) const;

    /* {"責務": {"out_edges": "節点から出る辺の添字の列を返す"}, "引数": {"node": "節点"}, "戻り値": {"edges": "出辺の添字の列"}, "副作用": "なし", "エラー": "範囲外の節点で out_of_range"} */
    [[nodiscard]] std::span<const EdgeId> out_edges(NodeId node) const;

  private:
    std::vector<Edge> edges_;
    std::vector<std::vector<EdgeId>> out_;
};

/* {"責務": {"GoalKind": "相手玉の GoalSet の目標の種類（玉・王手・逃げ道の支配・詰みの網の入口）を表す"}, "処理": ["なし（列挙体）"]} */
enum class GoalKind {
    King,
    Check,
    EscapeControl,
    NetEntry,
};

/* {"責務": {"GoalTarget": "GoalSet の1つの目標（節点・種類・目標ごとの費用補正）を保持する"}, "フィールド": {"node": "目標の節点", "kind": "目標の種類", "goal_cost": "目標に到達した後に払う非負の費用（種類ごとの補正を含む）"}, "副作用": "なし", "エラー": "plan_route などが範囲と費用を検査する"} */
struct GoalTarget {
    NodeId node = 0;
    GoalKind kind = GoalKind::King;
    double goal_cost = 0.0;
};

/* {"責務": {"RouteBreakdown": "攻撃路の工事費の内訳（辺の費用項の合計）を保持する"}, "フィールド": {"move, obstacle_removal, exchange, sacrifice, danger, tempo, congestion, uncertainty": "各項の合計", "benefit": "減額の合計"}, "副作用": "なし", "エラー": "なし"} */
struct RouteBreakdown {
    double move = 0.0;
    double obstacle_removal = 0.0;
    double exchange = 0.0;
    double sacrifice = 0.0;
    double danger = 0.0;
    double tempo = 0.0;
    double congestion = 0.0;
    double uncertainty = 0.0;
    double benefit = 0.0;
};

/* {"責務": {"AttackRoute": "供給元から目標までの攻撃路（節点列・辺列・総工事費・内訳）を保持する"}, "処理": ["なし（保持のみ）"], "フィールド": {"source": "供給元の節点", "goal": "目標の節点", "goal_index": "目標の添字", "goal_kind": "目標の種類", "nodes": "節点列（供給元から目標まで）", "edges": "辺の添字の列", "goal_cost": "目標の費用", "total_cost": "辺の重みの合計と目標の費用の和", "breakdown": "内訳"}, "副作用": "なし", "エラー": "なし"} */
struct AttackRoute {
    NodeId source = 0;
    NodeId goal = 0;
    std::size_t goal_index = 0;
    GoalKind goal_kind = GoalKind::King;
    std::vector<NodeId> nodes;
    std::vector<EdgeId> edges;
    double goal_cost = 0.0;
    double total_cost = 0.0;
    RouteBreakdown breakdown;
};

/* {"責務": {"SearchMask": "探索で使わない節点・辺を指定する（Yen の偏差探索用）"}, "フィールド": {"banned_nodes": "節点ごとの禁止フラグ（空なら禁止なし）", "banned_edges": "辺ごとの禁止フラグ（空なら禁止なし）"}, "副作用": "なし", "エラー": "サイズが節点数・辺数と合わなければ shortest 系関数が invalid_argument"} */
struct SearchMask {
    std::vector<bool> banned_nodes;
    std::vector<bool> banned_edges;
};

/* {"責務": {"ShortestPathTree": "複数供給元からの最短距離と、各節点へ来る直前の辺を保持する"}, "フィールド": {"distance": "節点ごとの最短距離（到達不能は無限大）", "via_edge": "節点へ来る直前の辺（供給元と到達不能は nullopt）"}, "副作用": "なし", "エラー": "なし"} */
struct ShortestPathTree {
    std::vector<double> distance;
    std::vector<std::optional<EdgeId>> via_edge;
};

/* {"責務": {"multi_source_dijkstra": "複数の供給元から非負の辺重みで最短距離を求める（Dijkstra 法）"}, "処理": ["1: 供給元を距離0で登録する", "2: 距離の小さい節点から出辺を緩和する", "3: 禁止された節点・辺を飛ばす"], "引数": {"graph": "攻撃路グラフ", "sources": "供給元の節点の列", "mask": "禁止する節点・辺"}, "戻り値": {"tree": "最短距離の木"}, "副作用": "なし", "エラー": "範囲外の節点・mask の不一致で invalid_argument"} */
[[nodiscard]] ShortestPathTree multi_source_dijkstra(const AttackGraph& graph, std::span<const NodeId> sources,
                                                     const SearchMask& mask = {});

/* {"責務": {"plan_route": "供給元から GoalSet への総工事費が最小の攻撃路を1本求める"}, "処理": ["1: 供給元と目標を補助の起点・終点へつなぐ", "2: 多元 Dijkstra で最小費用を求める", "3: 節点列と内訳へ戻す"], "引数": {"graph": "攻撃路グラフ", "sources": "供給元の節点の列", "goals": "目標の列"}, "戻り値": {"route": "最小費用の攻撃路。到達不能・供給元や目標が空なら nullopt"}, "副作用": "なし", "エラー": "範囲外の節点・不正な目標費用で invalid_argument"} */
[[nodiscard]] std::optional<AttackRoute> plan_route(const AttackGraph& graph, std::span<const NodeId> sources,
                                                    std::span<const GoalTarget> goals);

/* {"責務": {"k_shortest_routes": "総工事費の小さい順に最大 k 本の相異なる攻撃路を求める（Yen の方法）"}, "処理": ["1: 最短路を1本求める", "2: 採用した路の各枝で偏差路を探す", "3: 候補から最小費用のものを採用する", "4: k 本または候補切れまで繰り返す"], "引数": {"graph": "攻撃路グラフ", "sources": "供給元の節点の列（重複は除いて扱う）", "goals": "目標の列", "k": "求める本数（1以上）"}, "戻り値": {"routes": "費用の小さい順の攻撃路。無ければ空"}, "副作用": "なし", "エラー": "k が0・範囲外の節点・不正な目標費用で invalid_argument"} */
[[nodiscard]] std::vector<AttackRoute> k_shortest_routes(const AttackGraph& graph, std::span<const NodeId> sources,
                                                         std::span<const GoalTarget> goals, std::size_t k);

/* {"責務": {"Bottleneck": "攻撃路の中で最も高い局所工事費の辺（まずこの工事が必要な地点）を保持する"}, "フィールド": {"position": "辺列の中の位置", "edge": "辺の添字", "local_cost": "その辺の重み"}} */
struct Bottleneck {
    std::size_t position = 0;
    EdgeId edge = 0;
    double local_cost = 0.0;
};

/* {"責務": {"find_bottleneck": "攻撃路上で最も高い局所工事費の辺を求める"}, "処理": ["1: 辺の重みを比べる", "2: 同点は経路の手前を選ぶ"], "引数": {"graph": "攻撃路グラフ", "route": "攻撃路"}, "戻り値": {"bottleneck": "見つかった辺。辺が無ければ nullopt"}, "副作用": "なし", "エラー": "範囲外の辺の添字で invalid_argument"} */
[[nodiscard]] std::optional<Bottleneck> find_bottleneck(const AttackGraph& graph, const AttackRoute& route);

/* {"責務": {"refresh_route": "盤面変化後のグラフで既存の攻撃路を再評価し、費用と内訳を更新する"}, "処理": ["1: 目標の添字と節点を goals で確かめる", "2: 隣接する節点の対ごとに最も安い辺を選ぶ", "3: 辺が無ければ無効とする", "4: 費用と内訳を求め直す"], "引数": {"graph": "変化後のグラフ", "route": "既存の攻撃路", "goals": "現在の目標の列"}, "戻り値": {"route": "更新した攻撃路。道が途切れた・目標が無効なら nullopt"}, "副作用": "なし", "エラー": "範囲外の節点で invalid_argument"} */
[[nodiscard]] std::optional<AttackRoute> refresh_route(const AttackGraph& graph, const AttackRoute& route,
                                                       std::span<const GoalTarget> goals);

/* {"責務": {"ReplanResult": "再計画の結果（採用した攻撃路と、工事現場を変えたかどうか）を保持する"}, "フィールド": {"route": "採用した攻撃路（無ければ nullopt）", "switched": "前の攻撃路から別の攻撃路へ変えたか"}} */
struct ReplanResult {
    std::optional<AttackRoute> route;
    bool switched = false;
};

/* {"責務": {"replan_route": "盤面変化後に攻撃路を再計画し、工事現場の変更費用を見て既存の路を残すか決める（動的再計画）"}, "処理": ["1: 最小費用の攻撃路を求める", "2: 既存の路が残っていて最小費用に切替費用を足した以内なら既存の路を残す", "3: それ以外は最小費用の路へ変える"], "引数": {"graph": "変化後のグラフ", "sources": "供給元の列", "goals": "目標の列", "previous": "直前の攻撃路（無ければ nullopt）", "route_switch_cost": "工事現場を変える非負の費用"}, "戻り値": {"result": "採用した路と切替の有無"}, "副作用": "なし", "エラー": "route_switch_cost が負または非有限なら invalid_argument"} */
[[nodiscard]] ReplanResult replan_route(const AttackGraph& graph, std::span<const NodeId> sources,
                                        std::span<const GoalTarget> goals, const std::optional<AttackRoute>& previous,
                                        double route_switch_cost);

/* {"責務": {"RouteGainCandidate": "候補手を指した後の攻撃路費用と、その減少量（RouteGain）を保持する"}, "フィールド": {"index": "候補手の添字", "route_cost_after": "指した後の総工事費", "route_gain": "指す前との差（大きいほど道路工事が進む）"}} */
struct RouteGainCandidate {
    std::size_t index = 0;
    double route_cost_after = 0.0;
    double route_gain = 0.0;
};

/* {"責務": {"evaluate_route_gains": "候補手ごとの RouteGain（指す前の費用 - 指した後の費用）を求める"}, "処理": ["1: 費用が有限かつ非負か検査する", "2: 候補ごとに差を求める"], "引数": {"route_cost_before": "指す前の総工事費", "route_costs_after": "候補手を指した後の総工事費の列"}, "戻り値": {"gains": "候補ごとの結果（添字順）"}, "副作用": "なし", "エラー": "費用が負または非有限なら invalid_argument"} */
[[nodiscard]] std::vector<RouteGainCandidate> evaluate_route_gains(double route_cost_before,
                                                                   std::span<const double> route_costs_after);

/* {"責務": {"select_best_route_gain": "RouteGain が最大の候補手の添字を選ぶ"}, "処理": ["1: 厳密に大きい時だけ更新する", "2: 同点は先の候補を残す"], "引数": {"gains": "候補ごとの結果"}, "戻り値": {"index": "選んだ候補の添字（候補が無ければ nullopt）"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::optional<std::size_t> select_best_route_gain(std::span<const RouteGainCandidate> gains);

/* {"責務": {"ObstacleOptions": "相手駒を道から外す4つの方法の費用（取る・交換・迂回・犠牲で突破）を保持する"}, "フィールド": {"capture_cost": "取る費用", "displacement_cost": "どかす費用", "bypass_cost": "迂回の費用", "breakthrough_cost": "犠牲で突破する費用"}} */
struct ObstacleOptions {
    double capture_cost = 0.0;
    double displacement_cost = 0.0;
    double bypass_cost = 0.0;
    double breakthrough_cost = 0.0;
};

/* {"責務": {"obstacle_removal_cost": "相手駒を除去する費用として、4つの方法のうち最も安いものを返す"}, "処理": ["1: 4つの費用が非負かつ有限か検査する", "2: 最小値を返す"], "引数": {"options": "障害物の費用の候補"}, "戻り値": {"cost": "最小の除去費用"}, "副作用": "なし", "エラー": "負または非有限の費用で invalid_argument"} */
[[nodiscard]] double obstacle_removal_cost(const ObstacleOptions& options);

/* {"責務": {"Side": "攻撃する側（先手は段が小さい方へ、後手は大きい方へ進む）を表す"}, "処理": ["なし（列挙体）"]} */
enum class Side {
    Sente,
    Gote,
};

/* {"責務": {"AttackPiece": "工事に使う攻撃駒の種類を表す（飛・角・香・桂・歩に加え、銀・金・玉と、成駒の馬・竜）"}, "処理": ["なし（列挙体）"], "補足": ["成駒のと・成香・成桂・成銀は金と同じ動きなので Gold を使う", "値は既存の5種の添字を変えないよう末尾に追加した"]} */
enum class AttackPiece {
    Rook,
    Bishop,
    Lance,
    Knight,
    Pawn,
    Silver,
    Gold,
    King,
    Horse,
    Dragon,
};

/* {"責務": {"Occupant": "升目の占有（空・自駒・相手駒）を表す"}, "処理": ["なし（列挙体）"]} */
enum class Occupant {
    Empty,
    Own,
    Enemy,
};

/* {"責務": {"CorridorCell": "升目1つの占有・利きの危険・相手駒の除去費用と、工事費の各項の上乗せを保持する"}, "フィールド": {"occupant": "占有", "danger_cost": "その升へ入る時の危険費用（非負）", "obstacle_removal": "相手駒がある時に取る・どかす非負の費用", "relocation_cost": "自駒をどかして通る非負の費用（nullopt なら通れない）", "exchange_cost": "相手駒がある時の交換の非負の費用", "sacrifice_cost": "相手駒がある時の駒を捨てる非負の費用", "tempo_cost": "相手駒・自駒をどかすのに余分にかかる手の非負の費用", "uncertainty_cost": "相手駒がある時の応手の不確実性の非負の費用", "benefit": "成り・支援による非負の減額"}, "副作用": "なし", "エラー": "build_piece_graph が値を検査する"} */
struct CorridorCell {
    Occupant occupant = Occupant::Empty;
    double danger_cost = 0.0;
    double obstacle_removal = 0.0;
    std::optional<double> relocation_cost;
    double exchange_cost = 0.0;
    double sacrifice_cost = 0.0;
    double tempo_cost = 0.0;
    double uncertainty_cost = 0.0;
    double benefit = 0.0;
};

// 盤面の升目の配列。添字は段 * 9 + 筋（0始まり）。
using CorridorBoard = std::array<CorridorCell, kSquareCount>;

/* {"責務": {"square_index": "筋と段（0始まり）から升目の添字を求める"}, "処理": ["1: 範囲を確かめる", "2: 段 * 9 + 筋 を返す"], "引数": {"file": "筋（0〜8）", "rank": "段（0〜8）"}, "戻り値": {"index": "升目の添字"}, "副作用": "なし", "エラー": "範囲外で out_of_range"} */
[[nodiscard]] NodeId square_index(std::size_t file, std::size_t rank);

/* {"責務": {"build_piece_graph": "盤面と攻撃駒の動きから、升目を節点とする攻撃路グラフを作る（駒種ごとの topology）"}, "処理": ["1: 盤面と費用を検査する", "2: 駒の動きの方向ごとに、滑る駒は次の駒まで、跳ぶ・歩は1手だけ辺を張る", "3: 自駒の升は relocation_cost がある時だけ渋滞費用を払って入って止まり、相手駒の升では除去・交換・犠牲・不確実性の費用を加えて止まる"], "引数": {"board": "盤面", "piece": "攻撃駒", "side": "攻撃する側", "move_cost": "1手の非負の費用"}, "戻り値": {"graph": "81節点の攻撃路グラフ"}, "副作用": "なし", "エラー": "不正な費用で invalid_argument"} */
[[nodiscard]] AttackGraph build_piece_graph(const CorridorBoard& board, AttackPiece piece, Side side, double move_cost);

/* {"責務": {"add_drop_source": "持駒の打ち込みを補助の供給元（1節点）として、空の升への辺を張る"}, "処理": ["1: グラフが81節点か検査する", "2: 補助節点を追加する", "3: 空の升ごとに、打ち込み費用と入る升の危険費用を合計した辺を張る"], "引数": {"graph": "build_piece_graph の結果", "board": "盤面", "drop_cost": "打ち込みの非負の費用"}, "戻り値": {"node": "補助の供給元の節点"}, "副作用": "graph に節点と辺が増える", "エラー": "節点数の不一致・不正な費用で invalid_argument"} */
[[nodiscard]] NodeId add_drop_source(AttackGraph& graph, const CorridorBoard& board, double drop_cost);

/* {"責務": {"BloodTaxLedger": "計画した工事費と、実際に払った血税（駒損・交換・手数・危険など）を種類ごとに記録する"}, "処理": ["1: 計画の費用を積む", "2: 支払いを種類ごとに積む", "3: 支払い合計と計画の差を返す"], "フィールド": {"planned_": "計画の総工事費", "paid_": "種類ごとの支払い"}} */
class BloodTaxLedger {
  public:
    /* {"責務": {"plan": "計画の総工事費を積む"}, "引数": {"planned_cost": "計画の非負の費用"}, "副作用": "計画の合計が増える", "エラー": "負または非有限で invalid_argument"} */
    void plan(double planned_cost);

    /* {"責務": {"pay": "種類を指定して実際に払った費用を積む"}, "引数": {"kind": "費用の種類", "amount": "非負の支払い額"}, "副作用": "種類ごとの支払いが増える", "エラー": "負・非有限・種類が範囲外（kCostKindCount 以上）で invalid_argument"} */
    void pay(CostKind kind, double amount);

    /* {"責務": {"planned_total": "計画の総工事費の合計を返す"}, "戻り値": {"total": "計画の合計"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] double planned_total() const noexcept;

    /* {"責務": {"paid_total": "払った費用の合計を返す"}, "戻り値": {"total": "支払いの合計"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] double paid_total() const noexcept;

    /* {"責務": {"paid": "種類ごとの支払いを返す"}, "引数": {"kind": "費用の種類"}, "戻り値": {"amount": "その種類の支払い（範囲外の種類は0）"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] double paid(CostKind kind) const noexcept;

    /* {"責務": {"gap": "払った費用から計画の費用を引いた差（正なら計画より高くついた）を返す"}, "戻り値": {"gap": "支払い合計 - 計画合計"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] double gap() const noexcept;

  private:
    double planned_ = 0.0;
    std::array<double, kCostKindCount> paid_{};
};

} // namespace kadoka::attack_route
