#include "kadoka/movegen.hpp"
#include "kadoka/sage_meta/adoption.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace kadoka;
using namespace kadoka::sage_meta;

namespace {

int failures = 0;

/* {"責務": {"check": "失敗を数えて表示する"}, "引数": {"ok": "条件", "what": "内容"}} */
void check(bool ok, const char* what) {
    if (!ok) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

/* {"責務": {"FailingExpert": "常に障害を起こす fixture"}} */
class FailingExpert final : public Expert {
  public:
    /* {"責務": {"manifest": "宣言"}, "戻り値": ["ExpertManifest"]} */
    [[nodiscard]] const ExpertManifest& manifest() const override {
        return manifest_;
    }
    /* {"責務": {"analyze": "例外を投げる"}, "引数": {"request": "未使用"}, "戻り値": ["なし"]} */
    [[nodiscard]] std::vector<RootEvidence> analyze(const shogi::SearchRequest&, const Budget&,
                                                    const CancelToken&) override {
        throw std::runtime_error("boom");
    }

  private:
    ExpertManifest manifest_{"broken", "1",   "broken", "search", ScoreType::centipawn, false, true, 1,
                             1,        "cpu", "test",   "test"};
};

/* {"責務": {"make_engine": "AB・solver・MCTS の構成を作る"}, "引数": {"evaluator": "評価", "config": "設定"}, "戻り値": ["engine"]} */
std::unique_ptr<MerrySlimeEngine> make_engine(const alpha_beta::Evaluator& evaluator, Config config) {
    auto engine = std::make_unique<MerrySlimeEngine>(std::make_unique<AlphaBetaExpert>(evaluator),
                                                     std::make_unique<FixedRuleRouter>(1.0), config);
    engine->add_expert(std::make_unique<MateSolverExpert>(3));
    engine->add_expert(std::make_unique<MctsExpert>(7, 2));
    return engine;
}

/* {"責務": {"test_engine": "決定性・取消・障害・詰み・空候補・先後・履歴を検証する"}} */
void test_engine() {
    const alpha_beta::MaterialEvaluator evaluator;
    Config config;
    config.primary = {5000, 2, {}};
    config.extra = {400, 3, {}};
    config.strict_deterministic = true;
    auto engine = make_engine(evaluator, config);
    const auto start = shogi::Position::startpos();
    const std::vector<shogi::Position> history{start};
    const auto first = engine->analyze({start, {}, {history}});
    const auto second = engine->analyze({start, {}, {history}});
    check(first.move && second.move && same_move(*first.move, *second.move), "same bundle reproduces");

    engine->add_expert(std::make_unique<FailingExpert>());
    const shogi::SearchLimits expired{std::chrono::milliseconds(0), {}, {}};
    Config timed = config;
    timed.strict_deterministic = false;
    auto hurried = make_engine(evaluator, timed);
    const auto late = hurried->analyze({start, expired, {history}});
    check(late.move && late.candidates.empty(), "expired deadline keeps legal fallback");

    // 1手詰み（頭金）。先後を反転した局面でも同じく証明する
    for (const char* sfen : {"4k4/9/4P4/9/9/9/9/9/4K4 b G 1", "4k4/9/9/9/9/9/4p4/9/4K4 w g 1"}) {
        const auto position = shogi::Position::from_sfen(sfen);
        const std::vector<shogi::Position> mate_history{position};
        const auto report = engine->analyze({position, {}, {mate_history}});
        check(report.stop_reason == "proof" && report.move, "mate is proven");
        check(report.move && shogi::generate_legal_moves(position.after_move(*report.move)).empty(), "mate move");
        check(std::any_of(report.evidence.begin(), report.evidence.end(),
                          [&](const auto& e) {
                              return e.kind == EvidenceKind::proof &&
                                     check_mate_proof(position, e.proof_certificate, 3);
                          }),
              "certificate verifies");
    }
    check(!check_mate_proof(start, {"7g7f"}, 3), "false proof rejected");

    // 矛盾する証明と異尺度: 偽の証明は優先せず、同じ系統は1票にする
    const auto moves = shogi::generate_legal_moves(start);
    RootEvidence fake;
    fake.move = moves[0];
    fake.kind = EvidenceKind::proof;
    fake.proof_certificate = {shogi::move_to_usi(moves[0])};
    RootEvidence cp;
    cp.move = moves[1];
    cp.score = 300;
    cp.perspective = shogi::Color::Black;
    cp.family = "a";
    cp.uncertainty = 0.2;
    RootEvidence bound = cp;
    bound.move = moves[2];
    bound.kind = EvidenceKind::lower_bound;
    const auto fused = fuse_evidence(start, {fake, cp, cp, bound}, WdlCalibration{});
    check(fused.size() == 1 && fused[0].families == 1 && !fused[0].proven, "proof/bound/family handling");

    const auto mated = shogi::Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    check(engine->search(mated, {}).action == shogi::EngineAction::Resign, "no legal move resigns");
}

/* {"責務": {"IllegalEngine": "違法手を返し時間を超える fixture"}, "フィールド": {"now": "試験用の時刻"}} */
class IllegalEngine final : public shogi::Engine {
  public:
    /* {"責務": {"IllegalEngine": "時刻の参照を受け取る"}, "引数": {"time": "時刻"}} */
    explicit IllegalEngine(std::chrono::steady_clock::time_point& time) : now(time) {}
    /* {"責務": {"name": "名前"}, "戻り値": ["illegal"]} */
    [[nodiscard]] std::string name() const override {
        return "illegal";
    }
    /* {"責務": {"search": "時刻を30ms進め、動けない手を返す"}, "戻り値": ["違法手"]} */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position&, const shogi::SearchLimits&) override {
        now += std::chrono::milliseconds(30);
        shogi::SearchResult result;
        result.best_move = shogi::Move{};
        return result;
    }

  private:
    std::chrono::steady_clock::time_point& now;
};

/* {"責務": {"test_contracts": "#55・#56・#74 の接続、外部中断、全 expert 失敗、区分別校正、データ recipe、比較の計測を検証する"}} */
void test_contracts() {
    const alpha_beta::MaterialEvaluator evaluator;
    Config config;
    config.primary = {500, 1, {}};
    config.extra = {10, 1, {}};
    config.strict_deterministic = true;
    const auto start = shogi::Position::startpos();
    const std::vector<shogi::Position> history{start};
    const shogi::SearchRequest request{start, {}, {history}};
    const auto moves = shogi::generate_legal_moves(start);

    auto plain = make_engine(evaluator, config);
    const auto base = plain->analyze(request);
    auto opening = std::make_shared<opening::InMemoryOpeningProvider>();
    const auto known = base.candidates.back().move;
    opening->add(start.to_sfen(), {{known, 1.0, 1.0}});
    Config prior = config;
    prior.opening_weight = 10.0;
    auto booked = make_engine(evaluator, prior);
    booked->set_opening(opening);
    const auto with_book = booked->analyze(request);
    check(with_book.move && same_move(*with_book.move, known), "opening prior");

    Config random = config;
    random.randomizer_rate = 1.0;
    random.randomizer_threshold = 1.0;
    bool differs = false;
    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
        random.seed = seed;
        const auto picked = make_engine(evaluator, random)->analyze(request);
        differs = differs || (picked.move && !same_move(*picked.move, *base.move));
    }
    check(differs, "randomizer chooses among near moves");

    Config limited = config;
    limited.stop.emplace();
    limited.stop->inference = shogi::ai_package::InferenceCountStopConfig{1};
    const auto stopped = make_engine(evaluator, limited)->analyze(request);
    check(std::count_if(stopped.trace.begin(), stopped.trace.end(),
                        [](const auto& e) { return e.stage == "expert"; }) == 0 &&
              stopped.move,
          "stop policy limits inferences");

    const std::atomic<bool> stop{true};
    const auto cancelled = plain->analyze(request, &stop);
    check(cancelled.stop_reason == "fallback" && cancelled.move && cancelled.evidence.empty(), "external cancel");

    MerrySlimeEngine broken(std::make_unique<FailingExpert>(), std::make_unique<FixedRuleRouter>(), config);
    const auto failed = broken.analyze(request);
    check(failed.stop_reason == "fallback" && failed.move && same_move(*failed.move, moves.front()),
          "all experts fail");

    WdlCalibration calibration;
    const auto group = calibration_group(start, 100);
    check(group != calibration_group(start, 100000), "budget groups differ");
    const double common = calibration.probability(300, ScoreType::centipawn, shogi::Color::Black, group);
    calibration.fit({{300, 1.0}, {-300, 0.0}}, ScoreType::centipawn, shogi::Color::Black, group);
    check(calibration.probability(300, ScoreType::centipawn, shogi::Color::Black, group) > common, "group fit");
    check(calibration.probability(300, ScoreType::centipawn, shogi::Color::Black, "other") == common,
          "other group unchanged");

    std::vector<DataRecord> records(6);
    for (std::size_t i = 0; i < records.size(); ++i) {
        records[i].source = "s";
        records[i].label = LabelKind::teacher_search;
        records[i].game_id = std::to_string(i);
        records[i].family = i < 3 ? "a" : i == 3 ? "b" : "c";
        records[i].own = i == 5;
    }
    records[4].legal = false;
    DataRecipe recipe;
    recipe.own_share = 0.25;
    recipe.max_family_share = 0.5;
    const auto weights = recipe_weights(records, recipe, 0);
    check(weights[4] == 0.0 && std::abs(weights[5] - 0.25) < 1e-9, "own share and sidecar");
    check(std::abs(weights[0] + weights[1] + weights[2] - 0.375) < 1e-9 && std::abs(weights[3] - 0.375) < 1e-9,
          "teacher family cap");
    std::vector<DataRecord> cells(records.begin(), records.begin() + 3);
    cells[2].strategy = "rare";
    cells[2].rare = true;
    recipe.max_family_share = 1.0;
    const auto rare = recipe_weights(cells, recipe, 0);
    check(std::abs(rare[2] - 2.0 / 3.0) < 1e-9 && std::abs(rare[0] - 1.0 / 6.0) < 1e-9, "cell balance and rarity");
    check(recipe_weights(records, recipe, 100) == std::vector<double>(6, 0.0), "holdout excluded");

    std::chrono::steady_clock::time_point time{};
    IllegalEngine illegal(time);
    ComparisonStats stats;
    const shogi::SearchLimits limits{std::chrono::milliseconds(10), {}, {}};
    const auto outcomes = play_comparison(illegal, illegal, 2, 4, limits, {}, &stats, [&] { return time; });
    const auto metrics = side_metrics(stats.candidate);
    check(outcomes.size() == 2 && metrics.at("illegal_moves") == 1.0 && metrics.at("time_overrun_rate") == 1.0 &&
              metrics.at("p95_latency_ms") == 30.0,
          "comparison metrics");
    check(side_metrics({}).at("p95_latency_ms") == 0.0, "empty metrics");
}

/* {"責務": {"test_router": "反実仮想の学習（#443）・費用制約・regret・ablation・校正を検証する"}} */
void test_router() {
    const std::vector<Counterfactual> samples{{"p1", "quiet.calm.close", "mcts", 0.2, 80},
                                              {"p1", "quiet.calm.close", "mate_solver", 0.1, 10},
                                              {"p2", "quiet.calm.close", "mcts", 0.9, 80}};
    PositionDiagnosis diagnosis;
    diagnosis.candidate_gap = 0.0;
    const std::vector<ExpertCost> available{{"mcts", 80}, {"mate_solver", 10}};
    const ContextualRouter free(samples, 0);
    const ContextualRouter limited(samples, 20);
    check(free.route(diagnosis, available) == std::vector<std::string>{"mcts", "mate_solver"}, "contextual order");
    check(limited.route(diagnosis, available) == std::vector<std::string>{"mate_solver"}, "cost limit");
    const std::map<std::string, PositionDiagnosis> diagnoses{{"p1", diagnosis}};
    check(router_regret(free, samples, diagnoses) == 0.0, "regret zero");
    check(router_regret(limited, samples, diagnoses) > 0.0, "regret positive");
    const auto ablation = ablate({"good", "bad"}, [](const auto& parts) {
        return (parts.count("good") ? 1.0 : 0.0) - (parts.count("bad") ? 0.5 : 0.0);
    });
    check(ablation.size() == 2 && !ablation[0].keep && ablation[1].keep, "ablation");
    WdlCalibration calibration;
    const double before = calibration.probability(300, ScoreType::centipawn, shogi::Color::Black);
    calibration.fit({{300, 1.0}, {-300, 0.0}}, ScoreType::centipawn, shogi::Color::Black);
    check(calibration.probability(300, ScoreType::centipawn, shogi::Color::Black) > before, "calibration fit");
}

/* {"責務": {"test_lifecycle": "registry・データ規則・蒸留・bundle 昇格・比較対局・リーグ登録を検証する"}, "引数": {"registry_path": "TSV"}} */
void test_lifecycle(const char* registry_path) {
    std::ifstream in(registry_path);
    std::stringstream text;
    text << in.rdbuf();
    auto entries = parse_adoption_registry(text.str());
    check(entries.size() > 250, "registry covers catalog");
    const auto size = entries.size();
    add_preset_candidates(entries, shogi::preset_catalog::PresetCatalog{});
    check(entries.size() == size, "empty preset catalog adds nothing");

    DataRecord record{"maru", LabelKind::observed_move, false, false, true, "g1", "maru", 1};
    check(data_use(record) == DataUse::sidecar, "illegal to sidecar");
    record.legal = true;
    check(data_use(record) == DataUse::relabel, "non winning objective relabels");
    check(is_holdout(record, 100) && !is_holdout(record, 0), "holdout bounds");

    const alpha_beta::MaterialEvaluator evaluator;
    Config config;
    config.primary = {500, 1, {}};
    config.extra = {10, 1, {}};
    config.strict_deterministic = true;
    auto candidate = make_engine(evaluator, config);
    auto baseline = make_engine(evaluator, config);
    const auto start = shogi::Position::startpos();
    const std::vector<shogi::Position> history{start};
    const auto report = candidate->analyze({start, {}, {history}});
    const auto sample = distill_sample(start, report, "bundle", "1");
    check(!sample.candidates.empty() && !sample.chosen_move.empty(), "distillation sample");

    const auto outcomes = play_comparison(*candidate, *baseline, 2, 4, {});
    check(outcomes.size() == 2 && outcomes[0].model_played_black && !outcomes[1].model_played_black, "sides swapped");

    Bundle bundle;
    for (const char* part : {"policy", "value", "nnue", "handcrafted", "calibration", "router", "search", "opening"})
        bundle.versions[part] = "1";
    const auto id = bundle_id(bundle);
    const std::filesystem::path directory = "sage_meta_test_bundle";
    std::filesystem::remove_all(directory);
    BundleStore store(directory);
    best::GateDecision decision;
    decision.candidate.model = {"merry_slime", id};
    check(!store.promote(bundle, decision), "keep champion is not promoted");
    decision.decision = best::GateDecisionKind::promote;
    check(store.promote(bundle, decision) && store.champion() == id, "promote");
    auto next = bundle;
    next.versions["router"] = "2";
    decision.candidate.model.version = bundle_id(next);
    check(store.promote(next, decision) && store.rollback() && store.champion() == id, "rollback");
    std::filesystem::remove_all(directory);
    best::ParticipantRegistry league;
    league.register_participant(league_participant(bundle));
    check(league.participants().size() == 1, "league registration");
}

/* {"責務": {"PreferExpert": "指定した手だけを高く評価する fixture"}, "フィールド": {"move_": "推す手", "manifest_": "宣言"}} */
class PreferExpert final : public Expert {
  public:
    /* {"責務": {"PreferExpert": "推す手を保持する"}, "引数": {"move": "推す手"}} */
    explicit PreferExpert(const shogi::Move& move) : move_(move) {}
    /* {"責務": {"manifest": "宣言"}, "戻り値": ["ExpertManifest"]} */
    [[nodiscard]] const ExpertManifest& manifest() const override {
        return manifest_;
    }
    /* {"責務": {"analyze": "指定した手の高評価を返す"}, "引数": {"request": "根局面"}, "戻り値": ["証拠1件"]} */
    [[nodiscard]] std::vector<RootEvidence> analyze(const shogi::SearchRequest& request, const Budget&,
                                                    const CancelToken&) override {
        RootEvidence evidence;
        evidence.move = move_;
        evidence.score = 1e6;
        evidence.perspective = request.position.side_to_move();
        evidence.uncertainty = 0.0;
        evidence.family = "prefer";
        return {evidence};
    }

  private:
    shogi::Move move_;
    ExpertManifest manifest_{"prefer", "1",   "prefer", "search", ScoreType::centipawn, false, true, 1,
                             1,        "cpu", "test",   "test"};
};

/* {"責務": {"test_counterfactuals": "反実仮想の収集から router の学習と regret までを検証する（#443）"}} */
void test_counterfactuals() {
    const alpha_beta::MaterialEvaluator evaluator;
    AlphaBetaExpert primary(evaluator);
    const auto start = shogi::Position::startpos();
    const std::vector<shogi::Position> history{start};
    const WdlCalibration calibration;
    const Budget small{200, 1, {}};
    const auto base = fuse_evidence(start, primary.analyze({start, {}, {history}}, small, CancelToken{}), calibration);
    const auto moves = shogi::generate_legal_moves(start);
    const auto other = *std::find_if(moves.begin(), moves.end(),
                                     [&](const auto& move) { return !same_move(move, base.front().move); });
    PreferExpert prefer(other);
    FailingExpert broken;
    const std::vector<Expert*> experts{&broken, &prefer};
    const std::vector<TeacherPosition> positions{{"p1", history, {}}};
    std::chrono::steady_clock::time_point time{};
    const MoveTeacher teacher = [&](const shogi::Position&, const shogi::Move& move) {
        return same_move(move, other) ? 0.75 : 0.25;
    };
    const auto set = collect_counterfactuals(positions, primary, experts, small, small, teacher, calibration,
                                             [&] { return time += std::chrono::milliseconds(5); });
    check(set.samples.size() == 2 && set.diagnoses.count("p1") == 1, "counterfactual covers every expert");
    check(set.samples[0].expert_id == "broken" && set.samples[0].gain == 0.0 && set.samples[0].cost_ms >= 1.0 &&
              set.samples[1].expert_id == "prefer" && set.samples[1].gain == 0.5,
          "counterfactual gain");
    check(set.samples[0].context == context_key(set.diagnoses.at("p1")), "counterfactual context");
    const ContextualRouter router(set.samples, 0);
    check(router.route(set.diagnoses.at("p1"), {{"broken", 1}, {"prefer", 1}}) == std::vector<std::string>{"prefer"} &&
              router_regret(router, set.samples, set.diagnoses) == 0.0,
          "collected samples train router");

    const auto rejects = [&](const std::vector<TeacherPosition>& input, const MoveTeacher& judge) {
        try {
            static_cast<void>(collect_counterfactuals(input, primary, experts, small, small, judge, calibration));
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    const MoveTeacher even = [](const shogi::Position&, const shogi::Move&) { return 0.5; };
    check(rejects({positions[0], positions[0]}, even), "duplicate position id");
    check(rejects({{"empty", {}, {}}}, even), "empty history");
    check(rejects(positions, [](const shogi::Position&, const shogi::Move&) { return 2.0; }), "teacher range");
}

/* {"責務": {"test_adoption": "段階受入・依存・再評価の無効化・shadow・誤証明・条件別比較を検証する（#443）"}} */
void test_adoption() {
    const auto manifest = [](const std::string& id, std::vector<std::string> needs) {
        return TechniqueManifest{id, "1", "#443", "root evidence", "all", "negative", std::move(needs), 1.0};
    };
    TechniqueLedger ledger;
    ledger.add(manifest("base", {}));
    ledger.add(manifest("child", {"base"}));
    ledger.add(manifest("bad", {}));
    const auto evaluate = [&](const std::string& id) {
        for (const auto stage :
             {AdoptionStage::shadow, AdoptionStage::single, AdoptionStage::interaction, AdoptionStage::independent})
            ledger.pass(id, {stage, id + std::to_string(static_cast<int>(stage)), "m1", 10, 0.1});
    };
    bool skipped = false;
    try {
        ledger.pass("base", {AdoptionStage::independent, "x", "m1", 10, 0.1});
    } catch (const std::invalid_argument&) {
        skipped = true;
    }
    check(skipped, "stage cannot be skipped");
    ledger.pass("bad", {AdoptionStage::shadow, "s", "m1", 1, 0.0});
    check(!ledger.pass("bad", {AdoptionStage::single, "t", "m1", 1, -0.1}) &&
              ledger.find("bad").stage == AdoptionStage::disabled,
          "negative contribution disables");
    evaluate("base");
    evaluate("child");

    Bundle bundle;
    for (const char* part : {"policy", "value", "nnue", "handcrafted", "calibration", "router", "search", "opening"})
        bundle.versions[part] = "1";
    const std::filesystem::path directory = "sage_meta_test_ledger";
    std::filesystem::remove_all(directory);
    BundleStore store(directory);
    best::GateDecision decision;
    decision.candidate.model = {"merry_slime", bundle_id(bundle)};
    check(!ledger.promote({"base", "child"}, bundle, store, decision) &&
              ledger.find("base").stage == AdoptionStage::ready,
          "gate rejection changes nothing");
    decision.decision = best::GateDecisionKind::promote;
    check(!ledger.promote({"child"}, bundle, store, decision), "dependency must be promoted");
    check(ledger.promote({"base", "child"}, bundle, store, decision) && store.champion() == bundle_id(bundle),
          "atomic promotion");
    std::filesystem::remove_all(directory);
    check(ledger.reevaluate("m2", {{"base", -0.1, false}}) == std::vector<std::string>{"base", "child"},
          "reevaluation disables dependents");

    const alpha_beta::MaterialEvaluator evaluator;
    Config config;
    config.primary = {500, 1, {}};
    config.extra = {10, 1, {}};
    config.strict_deterministic = true;
    const auto start = shogi::Position::startpos();
    const std::vector<shogi::Position> history{start};
    const shogi::SearchRequest request{start, {}, {history}};
    auto plain = make_engine(evaluator, config);
    auto shadowed = make_engine(evaluator, config);
    const auto moves = shogi::generate_legal_moves(start);
    shadowed->add_shadow_expert(std::make_unique<PreferExpert>(moves.back()));
    const auto base = plain->analyze(request);
    const auto recorded = shadowed->analyze(request);
    check(recorded.shadow_evidence.size() == 1 && recorded.evidence.size() == base.evidence.size() &&
              same_move(*recorded.move, *base.move),
          "shadow does not change the move");

    const std::vector<EvaluationProfile> profiles{{"short", false, {}, 2, 2}, {"max", true, {}, 2, 2}};
    const auto results = compare_profiles(*shadowed, {{"single", plain.get()}}, profiles);
    check(results.size() == 2 && results[0].score_rate == 0.5 && worst_matchup(results) == &results[0] &&
              side_metrics(results[0].stats.candidate).at("false_proofs") == 0.0,
          "profile comparison");
}

} // namespace

/* {"責務": {"main": "全試験を実行する"}, "引数": {"argv[1]": "registry TSV"}, "戻り値": ["失敗があれば1"]} */
int main(int argc, char** argv) {
    if (argc < 2)
        return 2;
    test_engine();
    test_router();
    test_contracts();
    test_counterfactuals();
    test_adoption();
    test_lifecycle(argv[1]);
    return failures == 0 ? 0 : 1;
}
