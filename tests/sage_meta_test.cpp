#include "kadoka/movegen.hpp"
#include "kadoka/sage_meta/lifecycle.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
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

} // namespace

/* {"責務": {"main": "全試験を実行する"}, "引数": {"argv[1]": "registry TSV"}, "戻り値": ["失敗があれば1"]} */
int main(int argc, char** argv) {
    if (argc < 2)
        return 2;
    test_engine();
    test_router();
    test_lifecycle(argv[1]);
    return failures == 0 ? 0 : 1;
}
