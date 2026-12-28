#include "kadoka/attack_route/match.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::attack_route;
namespace shogi = kadoka::shogi;

/* {"責務": {"require": "条件が偽なら失敗理由つきで例外を送出する"}, "引数": {"condition": "期待条件", "message": "失敗理由"}, "副作用": "なし", "エラー": "偽なら runtime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": {"test_construction_cost": "守られた障害物の費用、渋滞、支援と成りの減額を確かめる"}, "処理": ["1: 守りの有無で取る費用が変わる", "2: 自駒は渋滞費用で通れ、どかせない設定では通れない", "3: 敵陣の升へ減額が付く"], "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_construction_cost() {
    const ObstacleWeights w;
    const Obstacle free = evaluate_obstacle(0, shogi::PieceType::Pawn, 0, 10.0, w);
    const Obstacle guarded = evaluate_obstacle(0, shogi::PieceType::Pawn, 2, 10.0, w);
    require(free.capture_cost == 1.0 && guarded.capture_cost == 12.0, "support and material must raise the cost");
    require(guarded.breakthrough_cost == 10.0, "breakthrough costs the attacking piece");

    CorridorBoard board{};
    board[square_index(4, 6)].occupant = Occupant::Own;
    const NodeId from = square_index(4, 8);
    require(build_piece_graph(board, AttackPiece::Lance, Side::Sente, 1.0).out_edges(from).size() == 1,
            "an immovable own piece must block");
    board[square_index(4, 6)].relocation_cost = 2.0;
    const AttackGraph graph = build_piece_graph(board, AttackPiece::Lance, Side::Sente, 1.0);
    require(graph.out_edges(from).size() == 2 && graph.edge(graph.out_edges(from)[1]).cost.congestion == 2.0,
            "a movable own piece must cost congestion");

    const shogi::Position position = shogi::Position::from_sfen("4k4/9/9/9/9/9/4P4/9/4L3K b - 1");
    const CorridorBoard priced =
        piece_corridor_board(position, shogi::Color::Black, AttackPiece::Lance, default_selector_config().options);
    require(priced[node_of_square({5, 7})].relocation_cost.has_value(), "the pawn must be relocatable");
    require(priced[node_of_square({5, 2})].benefit >= 0.5, "the enemy camp must give the promotion benefit");
}

/* {"責務": {"test_net_entry_goals": "網の目標は指定した時だけ、玉から2升の環に作る"}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_net_entry_goals() {
    const shogi::Position position = shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b R 1");
    BridgeOptions options;
    const auto count = [&] {
        const auto goals = king_goal_set(position, shogi::Color::Black, options);
        return std::count_if(goals.begin(), goals.end(),
                             [](const GoalTarget& g) { return g.kind == GoalKind::NetEntry; });
    };
    require(count() == 0, "net goals must be off by default");
    options.net_entry_cost = 2.0;
    // 5一の玉の2升の環は、盤内で 3筋〜7筋の3段目の5升と、3一・7一・3二・7二の4升。
    require(count() == 9, "the ring squares next to open escapes must be net goals");
}

/* {"責務": {"test_planner": "手の選択の決定性・停止理由・再計画・代替路・overlay を確かめる"}, "処理": ["1: 同じ入力は同じ手", "2: 取消と予算の打ち切り", "3: 詰ませる手", "4: 白番でも選べる", "5: overlay に路と血税が入る"], "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_planner() {
    const shogi::Position position = shogi::Position::from_sfen("4k4/9/4p4/9/9/9/9/9/4R3K b - 1");
    AttackRoutePlanner first(default_selector_config());
    AttackRoutePlanner second(default_selector_config());
    const Decision a = first.decide(position);
    require(a.stop == StopReason::Completed && a.move && a.trace.chosen, "a move must be chosen");
    require(shogi::move_to_usi(*a.move) == shogi::move_to_usi(*second.decide(position).move),
            "the same input must give the same move");
    require(!a.trace.routes.empty() && a.trace.routes.size() <= 3 && a.trace.routes.front().bottleneck,
            "routes with a bottleneck must be traced");
    BloodTaxLedger ledger;
    ledger.plan(3.0);
    const std::string json = build_route_overlay_json(a.trace, &ledger);
    require(json.find("\"routes\":[{") != std::string::npos && json.find("\"planned\":3") != std::string::npos &&
                json.find("\"route_gain\":") != std::string::npos,
            "the overlay must contain routes, gains and blood tax");

    std::atomic<bool> cancel{true};
    const Decision cancelled = first.decide(position, &cancel);
    require(cancelled.stop == StopReason::Cancelled && !cancelled.move, "a cancelled call must not move");
    SelectorConfig small = default_selector_config();
    small.max_candidates = 2;
    const Decision limited = AttackRoutePlanner(small).decide(position);
    require(limited.stop == StopReason::BudgetExhausted && limited.trace.candidates.size() == 2 && limited.move,
            "the budget must stop the search with a move");
    const Decision mate = AttackRoutePlanner(default_selector_config())
                              .decide(shogi::Position::from_sfen("4k4/9/4P4/9/9/9/9/9/4K4 b G 1"));
    require(mate.stop == StopReason::ImmediateMate && mate.move && mate.move->is_drop(), "the gold drop must mate");
    const Decision white = AttackRoutePlanner(default_selector_config())
                               .decide(shogi::Position::from_sfen("4k3r/9/9/9/9/9/4P4/9/4K4 w - 1"));
    require(white.move.has_value() && white.trace.attacker == shogi::Color::White, "white must attack too");
}

/* {"責務": {"test_blood_tax_exchange": "取った直後の取り返しは交換として記録する"}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_blood_tax_exchange() {
    const shogi::Position start = shogi::Position::from_sfen("4k4/4r4/9/9/4p4/9/9/9/4R3K b - 1");
    BloodTaxRecorder recorder(shogi::Color::Black, 1.0);
    const shogi::Move take{shogi::Square{5, 9}, shogi::Square{5, 5}};
    recorder.on_ply(start, take);
    recorder.on_ply(start.after_move(take), shogi::Move{shogi::Square{5, 2}, shogi::Square{5, 5}});
    require(recorder.exchanges() == 1 && recorder.tempos() == 1 && recorder.lost_pieces().size() == 1,
            "the recapture must be counted");
    require(recorder.ledger().paid(CostKind::Exchange) == 10.0 && recorder.ledger().paid(CostKind::Sacrifice) == 0.0,
            "the lost rook must be paid as an exchange");
}

/* {"責務": {"test_benchmark_game": "固定条件の対局が指標を集め、ON と OFF を集計できることを確かめる"}, "処理": ["1: 短い手数で ON と OFF を1局ずつ指す", "2: 同じ条件は同じ結果", "3: 1手詰めは詰み手数が付く"], "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_benchmark_game() {
    MatchConfig config;
    config.max_plies = 6;
    const shogi::Position start = shogi::Position::startpos();
    const BenchmarkGame on = play_benchmark_game(start, config, seeded_random_chooser(7));
    const BenchmarkGame again = play_benchmark_game(start, config, seeded_random_chooser(7));
    require(on.attacker_moves == 3 && on.gain_samples == 2 && on.paid_cost == again.paid_cost &&
                on.predicted_gain == again.predicted_gain,
            "a fixed-condition game must be reproducible");
    config.route_enabled = false;
    const BenchmarkGame off = play_benchmark_game(start, config, seeded_random_chooser(7));
    config.route_enabled = true;
    const BenchmarkGame mate = play_benchmark_game(shogi::Position::from_sfen("4k4/9/4P4/9/9/9/9/9/4K4 b G 1"), config,
                                                   seeded_random_chooser(1));
    require(mate.score == 1.0 && mate.completion_ply == 1, "the mate must be recorded");
    const std::vector<BenchmarkGame> games{on, off, mate};
    const BenchmarkReport report = summarize_benchmark(games);
    require(report.on_games == 2 && report.off_games == 1 && report.completion_rate == 0.5 &&
                report.mean_completion_ply == 1.0 && std::isfinite(report.gain_prediction_mae),
            "the report must summarize the new metrics");
}

} // namespace

/* {"責務": {"main": "全テストを実行し、失敗があれば非0を返す"}, "戻り値": {"0": "全件成功", "1": "失敗あり"}, "副作用": "標準出力・標準エラーへ書く", "エラー": "なし"} */
int main() {
    int failures = 0;
    for (const auto& [name, test] : {std::pair<const char*, void (*)()>{"construction_cost", test_construction_cost},
                                     {"net_entry_goals", test_net_entry_goals},
                                     {"planner", test_planner},
                                     {"blood_tax_exchange", test_blood_tax_exchange},
                                     {"benchmark_game", test_benchmark_game}}) {
        try {
            test();
        } catch (const std::exception& error) {
            ++failures;
            std::cerr << "FAIL " << name << ": " << error.what() << '\n';
        }
    }
    std::cout << "attack_route_selector_test failures: " << failures << '\n';
    return failures == 0 ? 0 : 1;
}
