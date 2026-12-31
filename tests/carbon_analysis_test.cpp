#include "kadoka/carbon/carbon_engine.hpp"
#include "kadoka/carbon/carbon_population.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {

using namespace kadoka::carbon;
using namespace kadoka::shogi;

// 先手のダイヤモンド美濃（玉5九）
const char* const kDiamond = "4k4/9/9/9/9/9/5S3/4G1S2/4KG3 b - 1";
// 後手のダイヤモンド美濃
const char* const kWhiteDiamond = "3gk4/2s1g4/3s5/9/9/9/9/9/4K4 w - 1";

// {
//   責務: [expect: 条件が偽なら失敗理由つきの例外を送出する]
// }
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [test_shapes: 型の一致・発展距離・辺・再結晶化・bucket を先後で検証する]
// }
void test_shapes() {
    const Position diamond = Position::from_sfen(kDiamond);
    const auto shapes = territory_templates(diamond, Color::Black);
    expect(shapes[0].distance == 0 && shapes[0].matched == 4 && shapes[1].matched == 3, "diamond templates");
    const auto white = territory_templates(Position::from_sfen(kWhiteDiamond), Color::White);
    expect(white[0].distance == 0 && white[0].matched == 4, "white diamond must mirror");
    expect(territory_templates(Position::startpos(), Color::Black)[0].distance > 0, "startpos needs moves");
    expect(territory_templates(Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1"), Color::Black)[0].distance == -1,
           "no guards means unreachable");

    const auto bonds = tactical_bonds(diamond, Color::Black, build_bond_graph(diamond, Color::Black));
    expect(std::any_of(bonds.begin(), bonds.end(), [](const auto& b) { return b.kind == BondKind::Escape; }) &&
               std::any_of(bonds.begin(), bonds.end(), [](const auto& b) { return b.kind == BondKind::Recapture; }),
           "diamond has escape and recapture bonds");

    const auto plans = plan_recrystallization(diamond, Color::Black);
    expect(plans.size() == 4 && plans[0].feasible && plans[0].survival_value > 0, "rebuild plans");
    expect(plan_recrystallization(Position::from_sfen("4k4/9/9/9/9/9/9/9/9 b - 1"), Color::Black).empty(),
           "no king no plan");

    const auto buckets = classify_buckets(diamond, Color::Black);
    expect(std::find(buckets.begin(), buckets.end(), "COMPLETE_DIAMOND") != buckets.end(), "complete bucket");
}

// {
//   責務: [test_fracture_timing: 崩れの走査・時期の判断・転換・履歴追跡・詳細JSONを検証する]
// }
void test_fracture_timing() {
    const Position diamond = Position::from_sfen(kDiamond);
    expect(advise_timing(diamond, Color::Black, 0).decision == TimingDecision::Completed, "completed timing");
    expect(advise_timing(Position::startpos(), Color::Black, kCompletionTempoCap).decision == TimingDecision::Abort,
           "tempo cap aborts");
    // 後手の飛が5筋から玉へ迫る
    const Position attacked = Position::from_sfen("4k4/9/9/9/4r4/9/5S3/4G1S2/4KG3 w - 1");
    expect(scan_fracture(attacked, Color::Black).stage > FractureStage::Intact, "rook attack must damage");
    expect(scan_fracture(diamond, Color::Black).heat.size() == 4, "heat per defender");

    const Position release = Position::from_sfen("9/9/9/9/4k4/9/4G4/4K4/9 b - 1");
    const Move advance{Square{5, 7}, Square{5, 6}, PieceType::None, false};
    expect(is_sublimation_move(release, advance), "quiet defender advancing to enemy king is sublimation");

    CarbonTracker tracker(Color::Black);
    expect(tracker.observe(diamond) == CarbonState::Diamond, "tracker diamond");
    expect(tracker.observe(Position::from_sfen("4k4/9/9/9/9/9/9/4G1S2/4KG3 b - 3")) == CarbonState::Sublimation,
           "quiet release is sublimation");
    CarbonTracker broken(Color::Black);
    broken.observe(diamond);
    expect(broken.observe(Position::from_sfen("4k4/9/9/9/4r4/9/9/4G1S2/4KG3 b - 3")) == CarbonState::Fracture,
           "loss under attack is fracture");
    expect(broken.observe(Position::from_sfen("4k4/9/9/9/9/9/5S3/4G1S2/4KG3 b - 5")) == CarbonState::Recrystallizing,
           "regain is recrystallizing");

    const std::string json = carbon_detail_json(diamond, Color::Black, 0);
    expect(json.find("\"state\":\"diamond\"") != std::string::npos && json.back() == '}', "detail json");
}

// {
//   責務: [test_population: 参照個体・攻撃集団の合法手・登録・先後の対局・中断・加減点を検証する]
// }
void test_population() {
    const Position start = Position::startpos();
    const auto legal = generate_legal_moves(start);
    const auto is_legal = [&legal](const Move& m) {
        return std::any_of(legal.begin(), legal.end(),
                           [&m](const Move& o) { return o.from == m.from && o.to == m.to && o.promote == m.promote; });
    };
    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(make_carbon_breathing_participant());
    for (const auto kind :
         {ReferenceKind::Book, ReferenceKind::BondGraphOnly, ReferenceKind::Territory, ReferenceKind::Allocation}) {
        ReferenceEngine engine(kind);
        expect(is_legal(engine.search(start, {}).best_move), "reference move must be legal");
        const auto participant = make_reference_participant(kind);
        expect(kadoka::best::validate_participant(participant).empty(), "reference participant valid");
        registry.register_participant(participant);
    }
    for (const auto kind : kExploiterKinds) {
        ExploiterEngine engine(kind, 7);
        expect(is_legal(engine.search(start, {}).best_move), "exploiter move must be legal");
    }

    CarbonBreathingEngine subject;
    BenchmarkConfig config;
    config.max_plies = 2;
    config.limits.node_limit = 50;
    const auto results = run_anti_diamond_population(subject, config, 1);
    expect(results.size() == kExploiterKinds.size() * 2, "both colors for every exploiter");
    for (const auto& r : results) {
        expect(r.plies == 2 && r.outcome == GameOutcome::Unfinished, "capped game");
    }

    config.cancelled = [] { return true; };
    ReferenceEngine opponent(ReferenceKind::Book);
    expect(run_benchmark_game(subject, opponent, Color::Black, config).plies == 0, "cancel stops at once");

    config.cancelled = {};
    config.start_sfen = "4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1";
    expect(run_benchmark_game(subject, opponent, Color::Black, config).outcome == GameOutcome::Win, "mated opponent");
}

} // namespace

// {
//   責務: [main: 全検証を実行し、成功なら0、失敗なら1を返す]
// }
int main() {
    try {
        test_shapes();
        test_fracture_timing();
        test_population();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
