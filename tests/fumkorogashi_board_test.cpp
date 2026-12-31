#include "kadoka/fumkorogashi/kyumu_league.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <atomic>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace fk = kadoka::fumkorogashi;
using kadoka::shogi::Color;
using kadoka::shogi::Position;

/* { "責務": "条件が偽なら例外を送出する（Release でも評価する）", "引数": { "condition": "条件", "message": "理由" }, "戻り値": "なし" } */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* { "責務": "局面の評価（領域・状態・回廊・護衛・王手・詰み）を固定局面で確かめる", "引数": {}, "戻り値": "なし" } */
void test_board_features() {
    const Position start = Position::startpos();
    const auto territory = fk::king_forward_territory(start, Color::Black);
    require(territory.forward_distance == 0 && territory.affinity >= 0.0 && territory.affinity <= 1.0, "初期の領域");
    require(fk::classify_dung_state(start, Color::Black, {}) == fk::DungBeetleState::Nest, "初期は NEST");
    require(fk::classify_kyumu_state(start, Color::Black, {}) == fk::KyumuState::DreamSeed, "初期は DREAM_SEED");
    // 後手番でも対称になる
    require(fk::king_forward_territory(start, Color::White).forward_distance == 0, "後手の段数も0");

    const Position open = Position::from_sfen("4k4/9/9/9/4K4/9/9/9/9 b - 1");
    const auto corridor = fk::find_forward_corridor(open, Color::Black);
    require(corridor.reaches_camp && corridor.path.size() == 2, "空の盤では2手で敵陣");
    require(fk::evaluate_escort(open, Color::Black).escorts == 0, "護衛なし");
    require(fk::evaluate_escort(start, Color::Black).escorts > 0, "初期は護衛あり");

    // 後手の飛車が王手できる局面（後手番）
    const Position checks = Position::from_sfen("k3r4/9/9/9/9/9/9/9/K8 w - 1");
    const auto economy = fk::analyze_checks(checks, Color::Black);
    require(economy.checks > 0 && economy.useful_checks <= economy.checks, "王手を列挙する");
    require(fk::check_tax(economy.tax) > 0.0, "王手の税は正");

    const Position mate = Position::from_sfen("4k4/9/4P4/9/9/9/9/9/4K4 b G 1");
    require(fk::solve_mate(mate, {1, 1000}) == fk::MateVerdict::Mate, "頭金の1手詰");
    require(fk::solve_mate(mate, {1, 0}) == fk::MateVerdict::Unknown, "予算0は不明");
    require(fk::solve_mate(start, {1, 1000}) == fk::MateVerdict::NoMate, "初期は不詰");
    require(fk::mate_budget_for(4, {1, 10}).plies == 3 && fk::mate_budget_for(0, {1, 10}).node_budget == 10,
            "棒玉の領域だけ予算を増やす");
    require(fk::decide_king_plan(0.1, 0.5, {}, {}) == fk::KingPlan::Retreat, "危険なら退却");
    fk::EscortReport escort;
    escort.escorts = 1;
    fk::KingHistory retreated;
    retreated.retreated = true;
    require(fk::decide_king_plan(0.9, 0.5, escort, retreated) == fk::KingPlan::SecondAdvance, "安全なら再前進");
    require(fk::adjust_lambda(1.0, 0.6, 0.2) > 1.0 && fk::adjust_lambda(1.0, 0.2, 0.9) < 1.0, "λの調整");
}

/* { "責務": "着手選択の停止理由・決定性・合法性・取消を確かめる", "引数": {}, "戻り値": "なし" } */
void test_choose_move() {
    const Position start = Position::startpos();
    const auto first = fk::choose_kyumu_move(start);
    const auto again = fk::choose_kyumu_move(start);
    require(first.move && again.move &&
                kadoka::shogi::move_to_usi(*first.move) == kadoka::shogi::move_to_usi(*again.move),
            "同じ seed は同じ手");
    require(!first.trace.empty(), "trace");

    const std::atomic<bool> cancelled{true};
    fk::KyumuConfig config;
    config.cancel = &cancelled;
    require(fk::choose_kyumu_move(start, {}, config).reason == fk::StopReason::Cancelled, "取消");

    const auto mate = fk::choose_kyumu_move(Position::from_sfen("4k4/9/4P4/9/9/9/9/9/4K4 b G 1"));
    require(mate.reason == fk::StopReason::ImmediateMate && mate.move, "即詰みを指す");
    const auto none = fk::choose_kyumu_move(Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1"));
    require(none.reason == fk::StopReason::NoLegalMove && !none.move, "合法手なし");
    const auto declare = fk::choose_kyumu_move(Position::from_sfen("+R+R+B+BK4/PPPPPPPPP/9/9/9/9/9/9/8k b 2G2S 1"));
    require(declare.reason == fk::StopReason::DeclareWin, "宣言勝ちの条件なら宣言する");

    for (const auto reference : {fk::PureReference::BougyokuPolicy, fk::PureReference::ActiveKing,
                                 fk::PureReference::ForwardKingCorridor, fk::PureReference::ConstrainedSearch}) {
        require(fk::choose_pure_move(reference, start, {}, 1).has_value(), "参照AIは手を返す");
        require(!fk::pure_reference_id(reference).empty(), "参照AIの識別子");
    }
}

/* { "責務": "対抗集団・対局・benchmark・指標・可視化・stress 局面を短い対局で確かめる", "引数": {}, "戻り値": "なし" } */
void test_league() {
    const Position start = Position::startpos();
    const fk::Policy subject = [](const Position& position, const std::vector<Position>& history, std::uint32_t seed) {
        return fk::choose_pure_move(fk::PureReference::BougyokuPolicy, position, history, seed);
    };
    for (const auto kind : fk::kAntiPopulation) {
        require(fk::make_anti_policy(kind)(start, {start}, 3).has_value(), std::string(fk::anti_id(kind)));
    }
    const auto record = fk::play_match(subject, fk::make_anti_policy(fk::AntiKind::MatingNet), start, 20, 1);
    require(record.history.size() > 1 && record.end != fk::MatchEnd::IllegalMove, "合法な対局");
    const auto metrics = fk::measure_match(record, Color::Black);
    require(metrics.max_forward > 0 && metrics.rare_coverage > 0.0, "玉が前進した指標");

    const std::vector<fk::Policy> constrained{subject};
    const auto report = fk::run_constrained_supremacy(
        subject, constrained, fk::make_anti_policy(fk::AntiKind::EscortRemoval), start, 1, 8, 1);
    require(report.constrained.size() == 1 && report.general.wins + report.general.losses + report.general.draws == 2,
            "先後1組");
    require(std::isfinite(report.general_gap), "General Gap は有限");

    const std::string json = fk::visualization_json(record, Color::Black, report);
    require(json.front() == '{' && json.back() == '}' && json.find("general_gap") != std::string::npos, "JSON");

    fk::MatchRecord lost;
    lost.history = {Position::from_sfen("4k4/9/9/4K4/9/9/9/9/9 b - 1")};
    lost.winner = Color::White;
    require(fk::hard_positions(lost, Color::Black, "anti").size() == 1, "負けは hard dataset");
    require(fk::hard_positions(lost, Color::White, "anti").empty(), "勝ちは入れない");
    const std::vector<fk::MatchRecord> records{lost, lost};
    require(fk::stress_positions(records, Color::Black).size() == 1, "stress 局面は重複なし");

    const std::vector<double> predictions{1.0, 0.0};
    const std::vector<int> outcomes{1, 1};
    require(fk::calibration_error(predictions, outcomes) == 0.5, "Brier score");
}

} // namespace

/* { "責務": "全試験を実行する", "引数": {}, "戻り値": "成功は0、失敗は1" } */
int main() {
    try {
        test_board_features();
        test_choose_move();
        test_league();
    } catch (const std::exception& error) {
        std::cerr << "fumkorogashi_board_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "fumkorogashi_board_test passed\n";
    return 0;
}
