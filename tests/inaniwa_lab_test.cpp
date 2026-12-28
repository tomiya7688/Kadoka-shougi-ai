#include "kadoka/best/participant_registry.hpp"
#include "kadoka/inaniwa/inaniwa_core.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::inaniwa;
using kadoka::shogi::Color;
using kadoka::shogi::Position;

namespace {

int failures = 0;

/*
{ "責務": { "check": "条件が偽なら失敗を記録する" }, "引数": { "ok": "条件", "what": "説明" } }
*/
void check(bool ok, const char* what) {
    if (!ok) {
        std::cerr << "FAILED: " << what << '\n';
        ++failures;
    }
}

/*
{ "責務": { "expect_invalid": "invalid_argument が投げられることを確認する" }, "引数": { "f": "処理", "what": "説明" } }
*/
template <class F> void expect_invalid(F f, const char* what) {
    try {
        f();
        check(false, what);
    } catch (const std::invalid_argument&) {
    }
}

/*
{ "責務": { "test_lab": "状態判定・集計・比較・最適化・個体群・修復・データ・出力を検査する" } }
*/
void test_lab() {
    const InaniwaPreference pref;
    CropSignals s;
    s.affinity = 0.9;
    s.waiting_reserve = 2;
    check(classify_crop_state(s, pref) == CropState::Waiting, "待機");
    s.breach = true;
    check(classify_crop_state(s, pref) == CropState::CrackAppears, "侵入口");
    s.exited = true;
    s.affinity = 0.1;
    check(classify_crop_state(s, pref) == CropState::Outside, "離脱後");
    check(waiting_cycle_value({0.5, 0.0, 0.0, 0.0, 1.0}) == 0.5, "循環の価値");
    expect_invalid([] { static_cast<void>(waiting_cycle_value({2.0, 0, 0, 0, 0})); }, "循環の範囲外");

    std::vector<MatchRecord> games;
    for (std::uint64_t seed = 0; seed < 6; ++seed) {
        for (const bool black : {true, false}) {
            MatchRecord m;
            m.opponent = "x";
            m.seed = seed;
            m.inaniwa_is_black = black;
            m.outcome = GameOutcome::Win;
            m.won_by_clock = black;
            PlyRecord p;
            p.by_inaniwa = false;
            p.irreversible = true;
            m.plies.push_back(p);
            games.push_back(m);
        }
    }
    const auto metrics = aggregate_metrics(games, pref);
    check(metrics.games == 12 && metrics.clock_wins == 6 && metrics.clockless_wins == 6, "時計勝ちの分離");
    check(metrics.inaniwa_broke_first == 0.0 && !metrics.mean_affinity, "最初の打開と空の指標");
    const auto bench = run_benchmark(BenchmarkKind::Constrained, games);
    check(bench.pairs == 6 && bench.score == 1.0 && !bench.elo_difference && bench.superior, "比較の優位");
    games.pop_back();
    expect_invalid([&] { static_cast<void>(run_benchmark(BenchmarkKind::General, games)); }, "先後の欠け");

    OptimizeRequest request;
    request.seed = 7;
    request.budget = 40;
    request.evaluate = [](const Genome& g) { return g.break_weight; };
    const auto a = optimize_genome(Genome{}, request);
    const auto b = optimize_genome(Genome{}, request);
    check(a.score > 0.5 && a.score == b.score && keeps_identity(a.best), "最適化の改善と再現性");
    request.is_cancelled = [] { return true; };
    check(optimize_genome(Genome{}, request).cancelled, "最適化の取消");
    request.is_cancelled = {};
    request.evaluate = [](const Genome&) { return 0.0; };
    check(optimize_genome(Genome{}, request).best.break_weight == Genome{}.break_weight, "同点は維持");

    const auto population = seed_exploiters();
    std::vector<double> rates(population.size(), 0.0);
    rates.back() = 1.0;
    const auto next = evolve_exploiters(population, rates, 1);
    check(next.size() == population.size() && next.front().id == population.back().id, "個体群の選抜");
    const auto report = run_repair_loop(
        Genome{}, population,
        [](const Genome& g, const ExploiterSpec&) {
            FailureSignals f;
            f.unavoidable_break = g.break_weight < 0.6;
            return f;
        },
        5);
    check(report.clean && report.rounds == 2 && report.repaired.size() == 1, "修復ループ");

    const auto lineage = historical_lineage();
    check(parse_dataset(serialize_dataset(lineage)).size() == lineage.size(), "データの往復");
    expect_invalid([] { static_cast<void>(parse_dataset("a\tb\n")); }, "列の不足");
    MatchRecord m;
    m.opponent = "a\"\n";
    check(visualization_json(m, pref).find("a\\\"\\u000a") != std::string::npos, "JSON の退避");
    check(stress_scenarios().size() == 5, "負荷試験の5役割");
    TimeControlMatrix matrix;
    record_game(matrix, TimeControl::Con, GameOutcome::Win, false);
    check(win_rate(matrix, TimeControl::Con) == 1.0, "con の区分");
}

/*
{ "責務": { "test_core": "Core の特徴量・着手決定・先後反転・取消・終局・対局・登録を検査する" } }
*/
void test_core() {
    const Position start = Position::startpos();
    const auto black = analyze_position(start, Color::Black);
    const auto white = analyze_position(start, Color::White);
    check(black.features.pawn_line_preservation == 1.0 && !black.breach, "初期局面の歩の線");
    check(black.features.low_rank_compactness == white.features.low_rank_compactness &&
              black.features.own_camp_hole_freedom == white.features.own_camp_hole_freedom,
          "先後対称");
    check(black.commitment.sacrifices == 0.0, "初期局面の犠牲");

    DecisionRequest request;
    request.version = "v1";
    request.budget = 1000;
    request.seed = 3;
    request.win_value = [](const Position&, Color) { return 0.6; };
    request.tactical_safety = [](const Position&, Color) { return 1.0; };
    const std::vector<Position> history{start};
    const auto a = decide_fixed(history, request);
    const auto b = decide_fixed(history, request);
    check(a.move && b.move && kadoka::shogi::move_to_usi(*a.move) == kadoka::shogi::move_to_usi(*b.move), "再現性");
    check(a.stop_reason == StopReason::Completed && a.trace.size() == kadoka::shogi::generate_legal_moves(start).size(),
          "全候補の trace");
    request.reference = PureReference::LowStructureDefenseV1;
    check(decide_fixed(history, request).move.has_value(), "Pure 参照");
    request.reference.reset();
    request.budget = 2;
    check(decide_fixed(history, request).stop_reason == StopReason::BudgetExhausted, "予算");
    request.is_cancelled = [] { return true; };
    const auto cancelled = decide_fixed(history, request);
    check(!cancelled.move && cancelled.stop_reason == StopReason::Cancelled, "取消");
    request.is_cancelled = {};
    // 頭金の詰み局面
    const std::vector<Position> mated{Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1")};
    check(decide_fixed(mated, request).stop_reason == StopReason::Terminal, "終局");
    expect_invalid([&] { static_cast<void>(decide_fixed({}, request)); }, "空の history");

    const auto first_move = [](std::span<const Position> h) {
        return std::optional(kadoka::shogi::generate_legal_moves(h.back()).front());
    };
    for (const bool is_black : {true, false}) {
        const auto match = play_match(start, request, "first", is_black, first_move, 4);
        check(match.plies.size() == 4 && match.outcome == GameOutcome::Draw &&
                  match.plies.front().by_inaniwa == is_black,
              "先後の固定条件対局");
    }

    kadoka::best::ParticipantRegistry registry;
    register_inaniwa_presets(registry, "v1");
}

} // namespace

/*
{ "責務": { "main": "研究ループと Core 接続の検査を実行する" }, "戻り値": "失敗があれば 1" }
*/
int main() {
    test_lab();
    test_core();
    return failures == 0 ? 0 : 1;
}
