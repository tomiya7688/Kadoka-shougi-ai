#include "kadoka/formula_search/formula_lab.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::formula_search;
using kadoka::shogi::Position;
using kadoka::tree_strategy::PuctStrategy;

/* {"責務": {"require": "条件を検査する"}, "処理": ["偽なら例外"], "引数": {"condition": "条件", "message": "理由"},
    "戻り値": [], "エラー": {"std::runtime_error": "偽"}} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": {"throws": "指定の例外が出るか"}, "処理": ["実行して捕捉する"], "引数": {"action": "処理"},
    "戻り値": {"thrown": "出ればtrue"}} */
template <typename Error, typename Action> bool throws(Action action) {
    try {
        action();
    } catch (const Error&) {
        return true;
    }
    return false;
}

/* {"責務": {"test_search": "共通MCTSの合法性・決定性・詰み・時間上限・Engineを検証する"}, "処理": ["開始局面と1手詰め局面を探索する"],
    "引数": {}, "戻り値": []} */
void test_search() {
    const MaterialPolicyEvaluator evaluator(2.0);
    const PuctStrategy puct(1.5);
    const Position start = Position::startpos();
    const std::span<const Position> history(&start, 1);
    Budget budget;
    budget.simulations = 80;
    const auto first = search(history, puct, evaluator, budget);
    const auto formula = search(history, FormulaStrategy(make_puct_formula(1.5), 1.5, false), evaluator, budget);
    require(first.move && kadoka::shogi::move_from_usi(start, kadoka::shogi::move_to_usi(*first.move)).has_value(),
            "move must be legal");
    require(kadoka::shogi::move_to_usi(*first.move) == kadoka::shogi::move_to_usi(*formula.move) &&
                first.value == formula.value && first.nodes == formula.nodes && formula.fallbacks == 0,
            "PUCT formula search must equal PUCT search");

    const Position mate = Position::from_sfen("4k4/9/4P4/9/9/9/9/9/4K4 b G 1");
    const std::span<const Position> mate_history(&mate, 1);
    budget.simulations = 1;
    const auto mated = search(mate_history, puct, evaluator, budget);
    require(kadoka::shogi::move_to_usi(*mated.move) == "G*5b", "mate in one must be played");

    budget.simulations = kMaxSimulations;
    budget.time_limit = std::chrono::milliseconds(50);
    const auto timed = search(history, puct, evaluator, budget);
    require(timed.simulations >= 1 && timed.elapsed_us < 2000000, "time limit must stop the search");

    FormulaEngine engine(std::make_shared<PuctStrategy>(1.5), std::make_shared<MaterialPolicyEvaluator>(0.0), {});
    kadoka::shogi::SearchLimits limits;
    limits.node_limit = 20;
    require(engine.search(start, limits).nodes == 21, "node limit must bound playouts");
    const Position lost = mate.after_move(*mated.move);
    require(engine.search(lost, limits).action == kadoka::shogi::EngineAction::Resign, "no move must resign");
}

/* {"責務": {"test_evolution": "生成・重複排除・系譜・定数最適化・checkpointを検証する"}, "処理": ["同じseedの再現と往復を確かめる"],
    "引数": {}, "戻り値": []} */
void test_evolution() {
    FormulaGenerator a(5);
    FormulaGenerator b(5);
    const auto population = a.initial_population(20);
    const auto again = b.initial_population(20);
    require(population.size() == 20 && again.size() == 20, "population size");
    FormulaArchive archive(30);
    for (std::size_t i = 0; i < population.size(); ++i) {
        require(population[i].spec.canonical_text() == again[i].spec.canonical_text(), "same seed, same formulas");
        require(parse_formula(population[i].spec.canonical_text()).canonical_hash() ==
                    population[i].spec.canonical_hash(),
                "canonical text must round trip");
        require(archive.add(population[i], 5), "unique candidate must be stored");
        require(!archive.add(population[i], 5), "duplicate must be rejected");
    }
    for (int i = 0; i < 200; ++i) {
        const auto child = i % 2 == 0 ? a.mutate(population[i % 20].spec)
                                      : a.crossover(population[i % 20].spec, population[(i + 7) % 20].spec);
        require(child.spec.node_count() <= kMaxNodes && !child.parents.empty() == (child.mutation != "random"),
                "children stay bounded and keep lineage");
        archive.add(child, 5);
    }
    require(archive.records().size() == 30, "capacity bounds generation");
    const auto restored = FormulaArchive::deserialize(archive.serialize());
    require(restored.serialize() == archive.serialize(), "checkpoint round trip");
    require(fold_constants(parse_formula("(+ Q (* c2 c3))")).canonical_text() ==
                parse_formula("(+ Q c6)").canonical_text(),
            "constants are folded");
    require(probe_signature(parse_formula("Q")) == probe_signature(parse_formula("(+ Q c1)")), "same ranking");
    require(probe_signature(parse_formula("Q")) != probe_signature(parse_formula("P")), "different ranking");
    require(throws<std::invalid_argument>([] { static_cast<void>(parse_formula("(+ Q")); }), "truncated text");
    std::size_t calls = 0;
    const auto tuned = optimize_constants(
        make_puct_formula(1.0),
        [&](const FormulaSpec& spec) {
            ++calls;
            return spec.evaluate({0.0, 1.0, 4.0, 0.0}).value_or(0.0);
        },
        6);
    require(calls <= 6 && tuned.spec.evaluate({0.0, 1.0, 4.0, 0.0}) > 2.0, "constant budget is respected");
}

/* {"責務": {"test_league": "分割・screening・先後交換・holdout・昇格・rollbackを検証する"},
    "処理": ["小さい予算で実行し、昇格条件は合成結果で確かめる"], "引数": {}, "戻り値": []} */
void test_league() {
    auto positions = sample_openings(12, 8, 1);
    require(positions.size() == 12, "openings");
    const auto split = split_positions(positions);
    positions.insert(positions.end(), positions.begin(), positions.end());
    const auto doubled = split_positions(positions);
    require(split.generation.size() + split.selection.size() + split.holdout.size() == 12 &&
                holdout_id(doubled.holdout) == holdout_id(split.holdout),
            "split deduplicates and is stable");

    const MaterialPolicyEvaluator evaluator(2.0);
    Budget budget;
    budget.simulations = 8;
    FormulaArchive archive(10);
    std::vector<std::uint64_t> hashes;
    for (const auto& candidate : FormulaGenerator(2).initial_population(5)) {
        archive.add(candidate, 2);
        hashes.push_back(candidate.spec.canonical_hash());
    }
    const std::span<const Position> few(positions.data(), 2);
    const auto survivors = successive_halving(archive, hashes, few, evaluator, budget, 2);
    require(survivors.size() == 2 && !archive.elites().empty(), "halving keeps survivors and niches");

    const PuctStrategy puct(1.5);
    const auto match = paired_match(puct, puct, few, evaluator, budget, 12);
    require(match.wins + match.draws + match.losses == 4 && match.mean_diff == 0.0,
            "identical players must be symmetric over swapped colors");

    HoldoutLedger ledger(2);
    require(ledger.claim("h", 1) > 2.2, "z is corrected for comparisons");
    require(throws<std::logic_error>([&] { ledger.claim("h", 1); }), "holdout reuse is rejected");
    ledger = HoldoutLedger::deserialize(ledger.serialize());
    ledger.claim("h", 2);
    require(throws<std::logic_error>([&] { ledger.claim("h", 3); }), "holdout is exhausted");

    ChampionStore store;
    const auto candidate = make_uct_formula(1.0);
    PairedResult result;
    result.wins = 30;
    result.losses = 10;
    result.pair_diffs.assign(20, 0.25);
    summarize_pairs(result, 1.96);
    result.candidate_nps = result.baseline_nps = 100.0;
    PairedResult weak = result;
    weak.ci_low = -0.1;
    require(!store.promote(candidate, weak, {}, "e1"), "uncertain result must not promote");
    PairedResult unsafe = result;
    unsafe.fallback_rate = 0.5;
    require(!store.promote(candidate, unsafe, {}, "e1"), "fallbacks must block promotion");
    require(store.promote(candidate, result, {}, "e1"), "clear improvement promotes");
    store = ChampionStore::deserialize(store.serialize());
    require(store.current().canonical_hash() == candidate.canonical_hash() && store.size() == 2, "champion persists");
    require(store.rollback() && !store.rollback(), "rollback returns to the baseline");
    require(store.current().canonical_hash() == make_puct_formula(1.5).canonical_hash(), "baseline restored");
}

/* {"責務": {"test_report_and_export": "ablation報告の再現性とexportの往復・改変検出を検証する"},
    "処理": ["timing以外が一致することを確かめる"], "引数": {}, "戻り値": []} */
void test_report_and_export() {
    AblationConfig config;
    Budget budget;
    budget.simulations = 4;
    config.budgets = {budget};
    config.capture_weights = {0.0};
    config.openings = sample_openings(1, 6, 3);
    config.positions = config.openings;
    config.max_plies = 6;
    const auto first = run_ablation(make_uct_formula(1.0), config);
    const auto second = run_ablation(make_uct_formula(1.0), config);
    require(first.substr(0, first.find("\"timing\"")) == second.substr(0, second.find("\"timing\"")),
            "report must be reproducible except timing");
    for (const auto* arm : {"uct", "puct", "puct_tuned", "random", "candidate"})
        require(first.find("\"arm\":\"" + std::string(arm) + "\"") != std::string::npos, "every arm is reported");

    FormulaArchive archive(1);
    archive.add({make_uct_formula(1.0), {7}, "uct"}, 9);
    const auto& record = archive.records().begin()->second;
    auto bundle = export_formula(record, "MIT", "kadoka issue 433");
    require(import_formula(bundle).spec.canonical_hash() == record.hash, "export round trip");
    bundle.files[0].second = "Q";
    require(throws<std::invalid_argument>([&] { static_cast<void>(import_formula(bundle)); }), "tamper detected");
    require(throws<std::invalid_argument>([&] { static_cast<void>(export_formula(record, "", "x")); }),
            "license is required");
}

} // namespace

/* {"責務": {"main": "全試験を実行する"}, "処理": ["失敗は終了コード1"], "引数": {}, "戻り値": {"code": "成功0"}} */
int main() {
    try {
        test_search();
        test_evolution();
        test_league();
        test_report_and_export();
    } catch (const std::exception& error) {
        std::cerr << "formula_lab_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "formula_lab_test passed\n";
    return 0;
}
