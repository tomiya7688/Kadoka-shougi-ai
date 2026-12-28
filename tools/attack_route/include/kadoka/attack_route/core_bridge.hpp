#pragma once

// Core（kadoka::shogi）の Position を攻撃路の盤面（CorridorBoard）へ変換し、
// 合法手で攻撃路を検証し、候補手の RouteGain を合法手生成へ接続する。

#include "kadoka/attack_route/attack_route.hpp"
#include "kadoka/position.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

namespace kadoka::attack_route {

/* {"責務": {"ObstacleWeights": "局面の駒と利きから工事費の各項を決める重みを保持する"}, "フィールド": {"capture_base": "相手駒を取る基本費用", "support_weight": "守りの利き1つあたりの交換費用", "relocation": "自駒をどかす渋滞費用", "tempo": "どかすのに余分にかかる手の費用", "uncertainty": "守られた相手駒の応手の不確実性の費用", "support_benefit": "味方の利きがある升の減額", "promotion_benefit": "成れる駒が敵陣へ入る時の減額"}, "補足": ["既定値は実測前の仮値（#377）。非負の有限値でなければ invalid_argument"]} */
struct ObstacleWeights {
    double capture_base = 1.0;      // 仮値 #377
    double support_weight = 1.0;    // 仮値 #377
    double relocation = 2.0;        // 仮値 #377
    double tempo = 1.0;             // 仮値 #377
    double uncertainty = 0.5;       // 仮値 #377
    double support_benefit = 0.5;   // 仮値 #377
    double promotion_benefit = 0.5; // 仮値 #377
};

/* {"責務": {"BridgeOptions": "Core の局面を工事費へ換算する費用の設定を保持する"}, "フィールド": {"move_cost": "1手の非負の費用（既定 1.0）", "drop_cost": "持駒の打ち込みの非負の費用（既定 1.0）", "danger_cost": "相手の利きがある升へ入る危険費用（既定 1.0）", "escape_control_cost": "玉の逃げ道の升を目標にする時の補正費用（既定 1.0）", "check_goal_cost": "王手の升を目標にする時の補正費用。既定は nullopt（王手の目標を作らない。値は呼び出し側が決める）", "obstacle": "相手駒の除去費用の候補。既定は ObstacleOptions の既定値（0）のまま", "unreachable_cost": "攻撃路が無い時に RouteGain で使う代用費用（既定 1000.0）", "net_entry_cost": "詰みの網の入口を目標にする時の補正費用。既定は nullopt（網の目標を作らない）", "obstacle_model": "駒と利きから工事費を決める重み。既定は nullopt（obstacle の一律の除去費用だけを使う）"}, "補足": ["既存の ObstacleOptions と route_switch_cost の既定値は変えていない", "各値は非負の有限値でなければ invalid_argument"]} */
struct BridgeOptions {
    double move_cost = 1.0;
    double drop_cost = 1.0;
    double danger_cost = 1.0;
    double escape_control_cost = 1.0;
    // 王手の目標を作らない既定値（nullopt）。費用の値は推測せず呼び出し側が指定する。
    std::optional<double> check_goal_cost;
    ObstacleOptions obstacle{};
    double unreachable_cost = 1000.0;
    std::optional<double> net_entry_cost;
    std::optional<ObstacleWeights> obstacle_model;
};

/* {"責務": {"side_of": "手番の色を攻撃する側へ対応させる（先手は Sente、後手は Gote）"}, "引数": {"color": "攻撃する側の色"}, "戻り値": {"side": "対応する攻撃側"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] Side side_of(shogi::Color color) noexcept;

/* {"責務": {"attack_piece_of": "Core の駒種を攻撃駒の動きの種類へ対応させる（と・成香・成桂・成銀は金の動き）"}, "引数": {"type": "Core の駒種"}, "戻り値": {"piece": "対応する攻撃駒。駒が無い時は nullopt"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::optional<AttackPiece> attack_piece_of(shogi::PieceType type) noexcept;

/* {"責務": {"drop_type_of": "攻撃駒を持駒の駒種へ対応させる（打ち込みに使う。玉・馬・竜は持駒にならない）"}, "引数": {"piece": "攻撃駒"}, "戻り値": {"type": "対応する持駒の駒種。無い時は nullopt"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::optional<shogi::PieceType> drop_type_of(AttackPiece piece) noexcept;

/* {"責務": {"material_value": "駒種ごとの価値（損得の記録に使う既定値の表）を返す"}, "処理": ["1: 歩1 香3 桂3 銀5 金6 角8 飛10 を返す", "2: 成駒は金と同じ6、馬10、竜12とする", "3: 玉と空は0とする"], "引数": {"type": "駒種"}, "戻り値": {"value": "駒の価値"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] double material_value(shogi::PieceType type) noexcept;

/* {"責務": {"node_of_square": "Core の升を盤面の節点（段 * 9 + 筋、0始まり）へ変換する"}, "引数": {"square": "Core の升（筋・段は1始まり）"}, "戻り値": {"node": "升目の添字"}, "副作用": "なし", "エラー": "升が盤外なら out_of_range"} */
[[nodiscard]] NodeId node_of_square(shogi::Square square);

/* {"責務": {"square_of_node": "盤面の節点を Core の升（筋・段は1始まり）へ戻す"}, "引数": {"node": "升目の添字（0〜80）"}, "戻り値": {"square": "Core の升"}, "副作用": "なし", "エラー": "範囲外で out_of_range"} */
[[nodiscard]] shogi::Square square_of_node(NodeId node);

/* {"責務": {"corridor_board_from_position": "Core の局面を、攻撃側から見た CorridorBoard（占有・危険・除去費用）へ変換する"}, "処理": ["1: 除去費用の候補を検査して1升の除去費用を求める", "2: 各升の占有を自駒・相手駒・空で分ける", "3: 相手の利きがある升へ危険費用を置く", "4: 相手駒の升へ除去費用を置く"], "引数": {"position": "Core の局面", "attacker": "攻撃する側の色", "options": "費用の設定"}, "戻り値": {"board": "攻撃側から見た盤面"}, "副作用": "なし", "エラー": "不正な費用で invalid_argument"} */
[[nodiscard]] CorridorBoard corridor_board_from_position(const shogi::Position& position, shogi::Color attacker,
                                                         const BridgeOptions& options);

/* {"責務": {"king_goal_set": "相手玉の GoalSet（玉の升と、玉の周りで自駒がない升）を作る"}, "処理": ["1: 相手玉の升を探す", "2: 玉の升を King の目標にする", "3: 玉の周り8方向で盤内かつ自駒でない升を EscapeControl の目標にする", "4: check_goal_cost があれば、玉へ辺が張れる升（自駒の升を除く）を Check の目標にする", "5: net_entry_cost があれば、玉から2升の環で空いた逃げ道に隣り合う升（自駒の升を除く）を NetEntry の目標にする"], "引数": {"position": "Core の局面", "attacker": "攻撃する側の色", "options": "費用の設定"}, "戻り値": {"goals": "目標の列。相手玉が無ければ空"}, "副作用": "なし", "エラー": "不正な費用で invalid_argument"} */
[[nodiscard]] std::vector<GoalTarget> king_goal_set(const shogi::Position& position, shogi::Color attacker,
                                                    const BridgeOptions& options);

/* {"責務": {"control_counts": "指定した色の駒が各升へ利かせている数を数える（味方の駒の升は守りとして数える）"}, "処理": ["1: 全ての駒を相手駒とみなした盤面で、駒種ごとの辺を張る", "2: 指定した色の駒の出辺の終点を数える"], "引数": {"position": "Core の局面", "color": "利きを数える色"}, "戻り値": {"counts": "升ごとの利きの数"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::array<int, kSquareCount> control_counts(const shogi::Position& position, shogi::Color color);

/* {"責務": {"Obstacle": "相手駒1枚を道の障害物として扱う費用の内訳を保持する"}, "フィールド": {"node": "障害物の升", "piece": "相手の駒種", "capture_cost": "取る費用（守られていれば交換と駒損を含む）", "displacement_cost": "どかす費用（取る費用に余分な手を足す）", "support_strength": "相手の守りの利きの数", "bypass_cost": "迂回の費用（迂回は路の探索が比べるので取る費用と同じ値を置く）", "breakthrough_cost": "犠牲で突破する費用（攻撃駒の価値）"}} */
struct Obstacle {
    NodeId node = 0;
    shogi::PieceType piece = shogi::PieceType::None;
    double capture_cost = 0.0;
    double displacement_cost = 0.0;
    double support_strength = 0.0;
    double bypass_cost = 0.0;
    double breakthrough_cost = 0.0;
};

/* {"責務": {"evaluate_obstacle": "相手駒1枚の取る・どかす・迂回・犠牲の費用を、守りの利きと駒の価値から求める"}, "処理": ["1: 守られていなければ取る費用は基本費用", "2: 守られていれば交換費用（利き数×重み）と駒損（攻撃駒の価値が相手駒を超える分）を足す", "3: 突破の費用は攻撃駒の価値（下限は基本費用）"], "引数": {"node": "障害物の升", "piece": "相手の駒種", "support": "守りの利きの数", "attacker_value": "攻撃駒の価値", "weights": "重み"}, "戻り値": {"obstacle": "費用の内訳"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] Obstacle evaluate_obstacle(NodeId node, shogi::PieceType piece, int support, double attacker_value,
                                         const ObstacleWeights& weights);

/* {"責務": {"piece_corridor_board": "攻撃駒の種類ごとの盤面を作る（obstacle_model があれば工事費の各項を上乗せする）"}, "処理": ["1: corridor_board_from_position の盤面を作る", "2: 相手駒の升は evaluate_obstacle の最安案を除去・交換・駒損へ分ける", "3: 動ける自駒の升へ渋滞費用を置く", "4: 味方の利きと成りの減額を置く"], "引数": {"position": "Core の局面", "attacker": "攻撃する側", "piece": "攻撃駒", "options": "費用の設定"}, "戻り値": {"board": "盤面"}, "副作用": "なし", "エラー": "不正な費用で invalid_argument"} */
[[nodiscard]] CorridorBoard piece_corridor_board(const shogi::Position& position, shogi::Color attacker,
                                                 AttackPiece piece, const BridgeOptions& options);

/* {"責務": {"PieceSearch": "1種類の攻撃駒の探索に使う graph・供給元・目標を保持する"}, "フィールド": {"piece": "攻撃駒", "drop_piece": "打ち込む持駒（無ければ nullopt）", "graph": "攻撃路グラフ", "sources": "供給元", "goals": "GoalSet"}} */
struct PieceSearch {
    AttackPiece piece = AttackPiece::Rook;
    std::optional<shogi::PieceType> drop_piece;
    AttackGraph graph;
    std::vector<NodeId> sources;
    std::vector<GoalTarget> goals;
};

/* {"責務": {"position_searches": "局面の全ての攻撃駒（盤上と打ち込み）の探索の材料を作る"}, "処理": ["1: GoalSet を作る", "2: 駒種ごとに、盤上の駒の探索と、持駒があれば打ち込みの探索を作る", "3: 供給元が無いものは除く"], "引数": {"position": "Core の局面", "attacker": "攻撃する側", "options": "費用の設定"}, "戻り値": {"searches": "探索の材料の列。相手玉が無ければ空"}, "副作用": "なし", "エラー": "不正な費用で invalid_argument"} */
[[nodiscard]] std::vector<PieceSearch> position_searches(const shogi::Position& position, shogi::Color attacker,
                                                         const BridgeOptions& options);

/* {"責務": {"PieceRoute": "攻撃駒の種類・持駒からの打ち込みの有無と、その攻撃路を保持する"}, "フィールド": {"piece": "工事に使った攻撃駒の種類", "drop_piece": "打ち込みに使う持駒の駒種（盤上の駒なら nullopt）", "route": "攻撃路"}, "処理": ["なし（保持のみ）"]} */
struct PieceRoute {
    AttackPiece piece = AttackPiece::Rook;
    std::optional<shogi::PieceType> drop_piece;
    AttackRoute route;
};

/* {"責務": {"plan_piece_route": "1種類の攻撃駒（盤上の駒か持駒の打ち込み）で、相手玉の GoalSet までの最小費用の攻撃路を求める"}, "処理": ["1: 局面から盤面を作る", "2: 攻撃駒の動きで graph を作る", "3: 盤上の同種の自駒と、持駒があれば打ち込みの供給元を集める", "4: GoalSet を作り plan_route で最小費用の路を求める"], "引数": {"position": "Core の局面", "attacker": "攻撃する側の色", "piece": "攻撃駒", "drop_piece": "打ち込みに使う持駒の駒種（使わない時は nullopt）", "options": "費用の設定"}, "戻り値": {"route": "攻撃路。供給元・目標・路が無ければ nullopt"}, "副作用": "なし", "エラー": "drop_piece と piece が対応しない・不正な費用で invalid_argument"} */
[[nodiscard]] std::optional<PieceRoute> plan_piece_route(const shogi::Position& position, shogi::Color attacker,
                                                         AttackPiece piece, std::optional<shogi::PieceType> drop_piece,
                                                         const BridgeOptions& options);

/* {"責務": {"plan_position_route": "局面の攻撃側の全ての攻撃駒（盤上・持駒）から、総工事費が最小の攻撃路を1本選ぶ"}, "処理": ["1: 攻撃駒の種類ごとに、盤上の駒の経路を求める", "2: 持駒がある種類は打ち込みの経路も求める", "3: 総工事費が厳密に小さい路だけ採用する（同点は先の候補）"], "引数": {"position": "Core の局面", "attacker": "攻撃する側の色", "options": "費用の設定"}, "戻り値": {"route": "最小費用の攻撃路。無ければ nullopt"}, "副作用": "なし", "エラー": "不正な費用で invalid_argument"} */
[[nodiscard]] std::optional<PieceRoute> plan_position_route(const shogi::Position& position, shogi::Color attacker,
                                                            const BridgeOptions& options);

/* {"責務": {"first_legal_step": "攻撃路の最初の辺（供給元から次の升、または打ち込み）が Core の合法手に一致するかを検証する"}, "処理": ["1: 路の最初の辺の始点と終点を取り出す", "2: 合法手を生成し、終点と（盤上の移動か打ち込みか）が一致する手を探す", "3: 一致する手を返す"], "引数": {"position": "Core の局面（路を求めた局面）", "piece_route": "検証する攻撃路"}, "戻り値": {"move": "対応する合法手。無い時は nullopt"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::optional<shogi::Move> first_legal_step(const shogi::Position& position,
                                                          const PieceRoute& piece_route);

/* {"責務": {"LegalMoveGain": "合法手1つの指した後の総工事費と、その RouteGain を保持する"}, "フィールド": {"move": "合法手", "route_cost_after": "指した後の総工事費", "route_gain": "指す前との差（大きいほど工事が進む）"}, "処理": ["なし（保持のみ）"]} */
struct LegalMoveGain {
    shogi::Move move;
    double route_cost_after = 0.0;
    double route_gain = 0.0;
};

/* {"責務": {"LegalMoveGainReport": "候補手の RouteGain の一覧と、最も良い候補の添字を保持する"}, "フィールド": {"route_cost_before": "指す前の総工事費（路が無い時は unreachable_cost）", "candidates": "合法手ごとの結果（生成順）", "best": "RouteGain が最大の候補の添字。候補が無ければ nullopt"}, "処理": ["なし（保持のみ）"]} */
struct LegalMoveGainReport {
    double route_cost_before = 0.0;
    std::vector<LegalMoveGain> candidates;
    std::optional<std::size_t> best;
};

/* {"責務": {"evaluate_legal_move_gains": "局面の手番側の合法手を生成し、指す前後の攻撃路の総工事費の差（RouteGain）を求める"}, "処理": ["1: 指す前の総工事費を求める（路が無ければ unreachable_cost）", "2: generate_legal_moves の各手を指した後の総工事費を求める", "3: evaluate_route_gains で差を求め、最良の候補を選ぶ"], "引数": {"position": "Core の局面（手番側が攻撃側）", "options": "費用の設定"}, "戻り値": {"report": "候補手の結果と最良の候補"}, "副作用": "なし", "エラー": "不正な費用で invalid_argument"} */
[[nodiscard]] LegalMoveGainReport evaluate_legal_move_gains(const shogi::Position& position,
                                                            const BridgeOptions& options);

/* {"責務": {"BloodTaxRecorder": "対局中の各手を観測し、攻撃側の手数と駒損を BloodTaxLedger へ自動で記録する入口"}, "フィールド": {"attacker_": "攻撃する側の色", "move_cost_": "1手の手数費用", "ledger_": "計画と支払いの記録"}, "処理": ["1: 攻撃側の手なら手数費用を払う", "2: 手の前後で攻撃側の駒の価値の減少を払う（攻撃側が直前に駒を取った升での取り返しは交換、それ以外は駒損）", "3: 手数・交換の回数・失った駒を数える"], "副作用": "ledger_ に計画と支払いが増える", "エラー": "負または非有限の費用で invalid_argument", "補足": ["対局の各手について on_ply を呼ぶ", "計画の費用は plan で積む"]} */
class BloodTaxRecorder {
  public:
    /* {"責務": {"BloodTaxRecorder": "攻撃側の色と1手の手数費用を受け取り、空の記録を作る"}, "引数": {"attacker": "攻撃する側の色", "move_cost": "1手の非負の費用"}, "副作用": "なし", "エラー": "move_cost が負または非有限で invalid_argument"} */
    BloodTaxRecorder(shogi::Color attacker, double move_cost);

    /* {"責務": {"plan": "攻撃路の計画の総工事費を記録に積む"}, "引数": {"planned_cost": "計画の総工事費"}, "副作用": "計画の合計が増える", "エラー": "負または非有限で invalid_argument"} */
    void plan(double planned_cost);

    /* {"責務": {"on_ply": "1手ぶんの前局面と指された手を観測し、手数と駒損を記録する"}, "処理": ["1: 手番が攻撃側なら手数費用を払う", "2: 手の後の局面を作る", "3: 攻撃側の駒の価値（盤上と持駒）の減少を駒損として払う"], "引数": {"before": "手の前の局面", "move": "指された手"}, "副作用": "ledger に支払いが増える", "エラー": "不正な手で Core が例外を送出する場合はそのまま伝える"} */
    void on_ply(const shogi::Position& before, const shogi::Move& move);

    /* {"責務": {"ledger": "記録の参照を返す"}, "戻り値": {"ledger": "計画と支払いの記録"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] const BloodTaxLedger& ledger() const noexcept;

    /* {"責務": {"tempos": "攻撃側が指した手数を返す"}, "戻り値": {"count": "手数"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] std::size_t tempos() const noexcept {
        return tempos_;
    }

    /* {"責務": {"exchanges": "取った直後に同じ升で取り返された回数を返す"}, "戻り値": {"count": "交換の回数"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] std::size_t exchanges() const noexcept {
        return exchanges_;
    }

    /* {"責務": {"lost_pieces": "取られた攻撃側の駒種の列を返す"}, "戻り値": {"pieces": "取られた順の駒種"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] const std::vector<shogi::PieceType>& lost_pieces() const noexcept {
        return lost_;
    }

    /* {"責務": {"material_of": "局面の指定した色の駒の価値（盤上と持駒の合計）を返す"}, "引数": {"position": "Core の局面", "color": "対象の色"}, "戻り値": {"value": "駒の価値の合計"}, "副作用": "なし", "エラー": "持駒の参照が範囲外なら out_of_range"} */
    [[nodiscard]] static double material_of(const shogi::Position& position, shogi::Color color);

  private:
    shogi::Color attacker_;
    double move_cost_ = 0.0;
    BloodTaxLedger ledger_;
    std::size_t tempos_ = 0;
    std::size_t exchanges_ = 0;
    std::vector<shogi::PieceType> lost_;
    // 攻撃側が直前の手で駒を取った升（取り返しの判定に使う）。
    std::optional<shogi::Square> last_capture_;
};

} // namespace kadoka::attack_route
