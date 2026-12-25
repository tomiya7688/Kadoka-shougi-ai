#include "kadoka/attack_route/benchmark.hpp"
#include "kadoka/attack_route/core_bridge.hpp"
#include "kadoka/attack_route/pure_registry.hpp"
#include "kadoka/movegen.hpp"

#include <cmath>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::attack_route;
namespace shogi = kadoka::shogi;

/* {"責務": {"require": "条件が偽なら失敗理由つきで例外を送出する（Release でも評価する）"}, "処理": ["1: 条件が偽なら runtime_error を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": "", "副作用": "なし", "エラー": "期待条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": {"near": "2つの浮動小数が許容誤差内で等しいかを判定する"}, "処理": ["1: 差の絶対値を許容誤差と比べる"], "引数": {"lhs": "比較値", "rhs": "比較値"}, "戻り値": {"same": "許容誤差内ならtrue"}, "副作用": "なし", "エラー": "なし"} */
bool near(const double lhs, const double rhs) {
    return std::fabs(lhs - rhs) < 1e-6;
}

/* {"責務": {"square": "筋と段（1始まり、Core の表記）から Core の升を作る"}, "引数": {"file": "筋（1〜9）", "rank": "段（1〜9）"}, "戻り値": {"square": "Core の升"}, "副作用": "なし", "エラー": "なし"} */
shogi::Square square(const std::uint8_t file, const std::uint8_t rank) {
    return shogi::Square{file, rank};
}

/* {"責務": {"move_of": "Core の盤上の移動の手を作る"}, "引数": {"from": "移動元", "to": "移動先"}, "戻り値": {"move": "盤上の移動の手"}, "副作用": "なし", "エラー": "なし"} */
shogi::Move move_of(const shogi::Square from, const shogi::Square to) {
    shogi::Move move;
    move.from = from;
    move.to = to;
    return move;
}

/* {"責務": {"test_piece_topology_extension": "銀・金・玉・馬・竜の辺の数と向きを、先手・後手と盤の端で確かめる"}, "処理": ["1: 中央の先手の銀は5本、金は6本、玉は8本、馬と竜は20本", "2: 後手の銀は先手と前後が逆になる", "3: 隅の先手の金は2本だけになる"], "引数": {"なし": ""}, "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_piece_topology_extension() {
    const CorridorBoard empty{};
    const NodeId center = square_index(4, 4);
    require(build_piece_graph(empty, AttackPiece::Silver, Side::Sente, 1.0).out_edges(center).size() == 5,
            "a sente silver must have five steps from the center");
    require(build_piece_graph(empty, AttackPiece::Gold, Side::Sente, 1.0).out_edges(center).size() == 6,
            "a sente gold must have six steps from the center");
    require(build_piece_graph(empty, AttackPiece::King, Side::Sente, 1.0).out_edges(center).size() == 8,
            "a king must have eight steps from the center");
    require(build_piece_graph(empty, AttackPiece::Horse, Side::Sente, 1.0).out_edges(center).size() == 20,
            "a horse must have four diagonal slides of four and four orthogonal steps");
    require(build_piece_graph(empty, AttackPiece::Dragon, Side::Sente, 1.0).out_edges(center).size() == 20,
            "a dragon must have four orthogonal slides of four and four diagonal steps");

    const AttackGraph gote_silver = build_piece_graph(empty, AttackPiece::Silver, Side::Gote, 1.0);
    bool gote_reaches_back_rank = false;
    for (const EdgeId id : gote_silver.out_edges(center)) {
        if (gote_silver.edge(id).to == square_index(4, 5))
            gote_reaches_back_rank = true;
    }
    require(gote_reaches_back_rank, "a gote silver must step toward larger ranks");

    const AttackGraph corner_gold = build_piece_graph(empty, AttackPiece::Gold, Side::Sente, 1.0);
    require(corner_gold.out_edges(square_index(0, 0)).size() == 2,
            "a sente gold in the corner must only have the sideways and backward steps on the board");
}

/* {"責務": {"test_square_and_board_mapping": "Core の升と攻撃路の節点の対応、占有・危険・除去費用の変換を確かめる"}, "処理": ["1: 全81升で節点と升が往復することを確かめる", "2: 平手の先手の玉が自駒、後手の玉が相手駒になることを確かめる", "3: 相手の利きがある升だけに危険費用が付くことを確かめる", "4: 相手駒の升の除去費用が obstacle の候補の最小になることを確かめる"], "引数": {"なし": ""}, "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_square_and_board_mapping() {
    for (NodeId node = 0; node < kSquareCount; ++node)
        require(node_of_square(square_of_node(node)) == node, "square and node must round trip");
    require(node_of_square(square(5, 9)) == 76, "5九 must be node 76 (rank 9, file 5)");

    const shogi::Position start = shogi::Position::startpos();
    const CorridorBoard board = corridor_board_from_position(start, shogi::Color::Black, BridgeOptions{});
    require(board[node_of_square(square(5, 9))].occupant == Occupant::Own, "the black king must be an own piece");
    require(board[node_of_square(square(5, 1))].occupant == Occupant::Enemy, "the white king must be an enemy piece");
    // 白の歩（5三）は5四を攻撃するので、黒から見て5四は危険。黒の歩が攻撃する5六は危険ではない。
    require(near(board[node_of_square(square(5, 4))].danger_cost, 1.0), "5four must be dangerous for black");
    require(near(board[node_of_square(square(5, 6))].danger_cost, 0.0), "5six must not be dangerous for black");

    BridgeOptions costly;
    costly.obstacle = ObstacleOptions{3.0, 3.0, 3.0, 3.0};
    const CorridorBoard priced = corridor_board_from_position(start, shogi::Color::Black, costly);
    require(near(priced[node_of_square(square(5, 1))].obstacle_removal, 3.0),
            "an enemy piece must carry the obstacle removal cost");
    require(near(board[node_of_square(square(5, 1))].obstacle_removal, 0.0),
            "the default obstacle removal cost must stay 0");

    BridgeOptions negative;
    negative.move_cost = -1.0;
    bool rejected = false;
    try {
        static_cast<void>(plan_position_route(start, shogi::Color::Black, negative));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a negative move cost must be rejected");
}

/* {"責務": {"test_core_route_and_first_step": "Core の局面から最小費用の路を求め、最初の辺が合法手に一致することを確かめる"}, "処理": ["1: 攻撃駒の無い局面では路が無いことを確かめる", "2: 黒の飛が1手で玉へ届く局面で、工事費が1の路を求める", "3: 路の最初の辺が合法の飛の移動に一致することを確かめる"], "引数": {"なし": ""}, "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_core_route_and_first_step() {
    const shogi::Position no_attacker = shogi::Position::from_sfen("8k/9/9/9/9/9/9/9/9 b - 1");
    require(!plan_position_route(no_attacker, shogi::Color::Black, BridgeOptions{}).has_value(),
            "without an attacking piece there must be no route");

    // 黒の飛は5五、黒の歩は5二で5一への道を塞ぐ。白の玉は1一なので、飛は1五へ動いて1筋を上がれば玉へ届く。
    const shogi::Position position = shogi::Position::from_sfen("8k/4P4/9/9/4R4/9/9/9/4K4 b - 1");
    const auto route = plan_position_route(position, shogi::Color::Black, BridgeOptions{});
    require(route.has_value(), "the rook must find a route to the king");
    require(route->piece == AttackPiece::Rook && !route->drop_piece.has_value(), "the route must use the rook");
    require(near(route->route.total_cost, 2.0), "the rook needs two moves to reach the king");
    require(route->route.goal == node_of_square(square(1, 1)) && route->route.goal_kind == GoalKind::King,
            "the route must end at the king square");

    const auto step = first_legal_step(position, *route);
    require(step.has_value(), "the first step of the route must be a legal move");
    require(step->from == square(5, 5) && step->to == square(1, 5), "the first step must move the rook to 1五");
}

/* {"責務": {"test_drop_route": "持駒の打ち込みを供給元とする路が、打ち込みの合法手に一致することを確かめる"}, "処理": ["1: 持駒の金だけで玉へ届く局面で、打ち込みを含む路を求める", "2: 打ち込みと攻撃駒が対応しない組は例外になることを確かめる", "3: 路の最初の辺が金の打ち込みの合法手に一致することを確かめる"], "引数": {"なし": ""}, "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_drop_route() {
    const shogi::Position position = shogi::Position::from_sfen("8k/9/9/9/9/9/9/9/4K4 b G 1");
    const auto route = plan_position_route(position, shogi::Color::Black, BridgeOptions{});
    require(route.has_value(), "a gold in hand must reach the king by a drop");
    require(route->piece == AttackPiece::Gold && route->drop_piece == shogi::PieceType::Gold,
            "the route must be a gold drop");
    // 打ち込みの升は玉の利きの中なので、打ち込み費用1と手数1に加えて危険費用1がかかる。
    require(near(route->route.total_cost, 3.0),
            "a gold drop needs one drop, one move, and the danger of the entered square");

    bool rejected = false;
    try {
        static_cast<void>(plan_piece_route(position, shogi::Color::Black, AttackPiece::Rook, shogi::PieceType::Gold,
                                           BridgeOptions{}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a drop piece that does not match the attack piece must be rejected");

    const auto step = first_legal_step(position, *route);
    require(step.has_value() && step->is_drop() && step->drop_piece == shogi::PieceType::Gold,
            "the first step must be a legal gold drop");
}

/* {"責務": {"test_board_route_without_drop": "持駒があっても盤上の駒からの路が最安なら、drop_piece が nullopt になることを確かめる"}, "処理": ["1: 5五の先手の角と、持駒の角がある局面で角の路を求める", "2: 路の供給元が盤上（81未満）であることを確かめる", "3: drop_piece が nullopt であることを確かめる"], "引数": {"なし": ""}, "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_board_route_without_drop() {
    const shogi::Position position = shogi::Position::from_sfen("8k/9/9/9/4B4/9/9/9/4K4 b B 1");
    const auto route =
        plan_piece_route(position, shogi::Color::Black, AttackPiece::Bishop, shogi::PieceType::Bishop, BridgeOptions{});
    require(route.has_value(), "the bishop on the board must reach the king");
    require(route->route.source < kSquareCount, "the cheapest route must start on the board");
    require(!route->drop_piece.has_value(), "a route from a board piece must not record a drop piece");
}

/* {"責務": {"test_king_goal_set":"玉の GoalSet（玉と周囲の空いている升）を作り、玉が無い時は空にすることを確かめる"}, "処理": ["1: 玉が1一にある局面で玉の目標（1）と盤内の逃げ道の目標（3）を数える", "2: 玉が無い局面では目標が空になることを確かめる"], "引数": {"なし": ""}, "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_king_goal_set() {
    const shogi::Position position = shogi::Position::from_sfen("8k/9/9/9/9/9/9/9/4K4 b - 1");
    const auto goals = king_goal_set(position, shogi::Color::Black, BridgeOptions{});
    require(goals.size() == 4, "the corner king has one king goal and three escape goals");
    require(goals[0].kind == GoalKind::King && goals[0].node == node_of_square(square(1, 1)),
            "the first goal must be the king square");
    const auto none =
        king_goal_set(shogi::Position::from_sfen("9/9/9/9/9/9/9/9/4K4 b - 1"), shogi::Color::Black, BridgeOptions{});
    require(none.empty(), "without the enemy king there must be no goal");
}

/* {"責務": {"test_check_goal_set": "王手の目標（補正費用つき）が玉へ1手で届く升だけに作られ、費用の指定が無い時は作られないことを確かめる"}, "処理": ["1: 玉が1一にある局面で、1二（飛・歩の王手）と2三（桂の王手）が Check の目標になることを確かめる", "2: 6二（王手にならない升）が Check の目標にならないことを確かめる", "3: 補正費用を指定しない時は Check の目標が無いことを確かめる", "4: 負の補正費用は invalid_argument になることを確かめる"], "引数": {"なし": ""}, "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_check_goal_set() {
    const shogi::Position position = shogi::Position::from_sfen("8k/9/9/9/9/9/9/9/4K4 b - 1");
    BridgeOptions options{};
    options.check_goal_cost = 2.0;
    const auto goals = king_goal_set(position, shogi::Color::Black, options);
    const auto is_check = [&goals](const NodeId node) {
        for (const GoalTarget& goal : goals) {
            if (goal.kind == GoalKind::Check && goal.node == node)
                return true;
        }
        return false;
    };
    require(is_check(node_of_square(square(1, 2))), "a piece on 1-2 must check the king on 1-1");
    require(is_check(node_of_square(square(2, 3))), "a knight on 2-3 must check the king on 1-1");
    require(!is_check(node_of_square(square(6, 2))), "6-2 must not check the king on 1-1");
    for (const GoalTarget& goal : goals) {
        if (goal.kind == GoalKind::Check)
            require(goal.goal_cost == 2.0, "the check goal must carry the given correction cost");
    }
    const auto without = king_goal_set(position, shogi::Color::Black, BridgeOptions{});
    for (const GoalTarget& goal : without) {
        require(goal.kind != GoalKind::Check, "without check_goal_cost there must be no check goal");
    }
    options.check_goal_cost = -1.0;
    try {
        static_cast<void>(king_goal_set(position, shogi::Color::Black, options));
        require(false, "a negative check goal cost must be rejected");
    } catch (const std::invalid_argument&) {
    }
}

/* {"責務": {"test_legal_move_gain": "候補手の RouteGain を合法手から求め、工事費を最も減らす手を選ぶことを確かめる"}, "処理": ["1: 指す前の工事費が2であることを確かめる", "2: 飛を1筋へ動かす手が工事費1になり、利得1で最良になることを確かめる", "3: 候補の数が合法手の数と一致することを確かめる"], "引数": {"なし": ""}, "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_legal_move_gain() {
    const shogi::Position position = shogi::Position::from_sfen("8k/4P4/9/9/4R4/9/9/9/4K4 b - 1");
    const LegalMoveGainReport report = evaluate_legal_move_gains(position, BridgeOptions{});
    require(near(report.route_cost_before, 2.0), "the cost before the move must be two");
    require(report.candidates.size() == shogi::generate_legal_moves(position).size(),
            "every legal move must be a candidate");
    require(report.best.has_value(), "a best candidate must exist");
    const LegalMoveGain& best = report.candidates[*report.best];
    require(best.move.to == square(1, 5) && near(best.route_cost_after, 1.0) && near(best.route_gain, 1.0),
            "the rook move to 1五 must give the largest gain");
}

/* {"責務": {"test_blood_tax_recorder": "対局の各手を観測し、手数と駒損が BloodTaxLedger に記録されることを確かめる"}, "処理": ["1: 黒の玉の手で手数費用1を払う", "2: 白の飛が黒の飛を取ると駒損10を払う", "3: 計画12との差が-1になることを確かめる"], "引数": {"なし": ""}, "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_blood_tax_recorder() {
    const shogi::Position start = shogi::Position::from_sfen("9/9/9/9/r3R4/9/9/9/4K4 b - 1");
    BloodTaxRecorder recorder(shogi::Color::Black, 1.0);
    recorder.plan(12.0);
    // 黒の玉が動く（手数1）。
    const shogi::Move king_move = move_of(square(5, 9), square(6, 9));
    recorder.on_ply(start, king_move);
    const shogi::Position after_king = start.after_move(king_move);
    // 白の飛が黒の飛を取る（駒損10）。
    const shogi::Move capture = move_of(square(9, 5), square(5, 5));
    recorder.on_ply(after_king, capture);

    const BloodTaxLedger& ledger = recorder.ledger();
    require(near(ledger.planned_total(), 12.0), "the planned cost must be 12");
    require(near(ledger.paid(CostKind::Move), 1.0), "one black move must pay the move cost");
    require(near(ledger.paid(CostKind::Sacrifice), 10.0), "losing the rook must pay the sacrifice");
    require(near(ledger.paid_total(), 11.0) && near(ledger.gap(), -1.0), "paid and gap must match");
}

/* {"責務": {"test_pure_registry": "Pure / Reference 技法の登録が6件で、識別子が一意で、既知の技法を引けることを確かめる"}, "処理": ["1: 登録の件数と全件の実装済みを確かめる", "2: 識別子の重複がないことを確かめる", "3: 既知の識別子を引けて未知は nullptr になることを確かめる"], "引数": {"なし": ""}, "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_pure_registry() {
    require(kPureTechniques.size() == 6, "six pure techniques must be registered");
    for (std::size_t i = 0; i < kPureTechniques.size(); ++i) {
        require(kPureTechniques[i].implemented, "every registered pure technique must be implemented");
        for (std::size_t j = i + 1; j < kPureTechniques.size(); ++j)
            require(kPureTechniques[i].id != kPureTechniques[j].id, "pure technique ids must be unique");
    }
    const PureTechnique* found = find_pure_technique("pure_dijkstra_attack_route_v1");
    require(found != nullptr && found->entry == "plan_route", "the dijkstra technique must be found");
    require(find_pure_technique("pure_unknown_v1") == nullptr, "an unknown id must not be found");
}

/* {"責務": {"test_benchmark_summary": "ON と OFF の対局から Rating の差・planned vs paid・到達率を集計することを確かめる"}, "処理": ["1: ON の平均結果 2/3 から Rating の差 400 log10(2) を求める", "2: OFF の平均結果と差を求める", "3: 計画と支払い、到達率、工事現場の変更回数を求める", "4: 結果や費用が不正な時は例外になることを確かめる"], "引数": {"なし": ""}, "戻り値": "", "副作用": "なし", "エラー": "不一致ならruntime_error"} */
void test_benchmark_summary() {
    const std::vector<BenchmarkGame> games{
        {true, 1.0, 4.0, 6.0, 1, true},   {true, 1.0, 2.0, 2.0, 0, false},  {true, 0.0, 3.0, 3.0, 2, true},
        {false, 1.0, 0.0, 0.0, 0, false}, {false, 0.0, 0.0, 0.0, 0, false},
    };
    const BenchmarkReport report = summarize_benchmark(games);
    require(report.on_games == 3 && report.off_games == 2, "the game counts must match");
    require(near(report.on_score_rate, 2.0 / 3.0), "the ON score rate must be two thirds");
    require(near(report.off_score_rate, 0.5), "the OFF score rate must be one half");
    require(near(report.score_difference, 2.0 / 3.0 - 0.5), "the ON minus OFF difference must match");
    require(near(report.rating_difference, 400.0 * std::log10(2.0)), "the rating difference must use the Elo formula");
    require(near(report.planned_total, 9.0) && near(report.paid_total, 11.0), "planned and paid totals must match");
    require(near(report.planned_paid_gap, 2.0) && near(report.paid_over_planned, 11.0 / 9.0),
            "the gap and the ratio must match");
    require(near(report.king_zone_reach_rate, 2.0 / 3.0) && near(report.route_switches_per_game, 1.0),
            "the reach rate and switches per game must match");
    require(near(score_to_rating_difference(0.5), 0.0), "an even score must give no rating difference");
    require(std::isfinite(score_to_rating_difference(1.0)), "a perfect score must stay finite");
    require(summarize_benchmark({}).rating_difference == 0.0, "no games must give no rating difference");

    bool rejected = false;
    try {
        static_cast<void>(summarize_benchmark(std::vector<BenchmarkGame>{{true, 1.5, 0.0, 0.0, 0, false}}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a score outside 0 to 1 must be rejected");
}

} // namespace

/* {"責務": {"main": "追加のテストを実行し、失敗があれば終了コードを非0にする"}, "処理": ["1: 各テストを順に実行する", "2: 失敗の理由を標準エラーへ出す", "3: 成功件数を表示する"], "戻り値": {"0": "全件成功", "1": "失敗あり"}, "副作用": "標準出力・標準エラーへ結果を書く", "エラー": "なし"} */
int main() {
    const std::vector<std::pair<std::string, void (*)()>> tests{
        {"piece_topology_extension", test_piece_topology_extension},
        {"square_and_board_mapping", test_square_and_board_mapping},
        {"core_route_and_first_step", test_core_route_and_first_step},
        {"drop_route", test_drop_route},
        {"board_route_without_drop", test_board_route_without_drop},
        {"king_goal_set", test_king_goal_set},
        {"check_goal_set", test_check_goal_set},
        {"legal_move_gain", test_legal_move_gain},
        {"blood_tax_recorder", test_blood_tax_recorder},
        {"pure_registry", test_pure_registry},
        {"benchmark_summary", test_benchmark_summary},
    };
    std::size_t passed = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            ++passed;
        } catch (const std::exception& error) {
            std::cerr << "FAIL " << name << ": " << error.what() << '\n';
        }
    }
    std::cout << "attack_route_core_test: " << passed << "/" << tests.size() << " passed\n";
    return passed == tests.size() ? 0 : 1;
}
