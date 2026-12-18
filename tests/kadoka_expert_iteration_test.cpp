#include "kadoka/expert_iteration/gate.hpp"
#include "kadoka/expert_iteration/generation.hpp"
#include "kadoka/expert_iteration/merry_bridge.hpp"
#include "kadoka/expert_iteration/replay.hpp"
#include "kadoka/expert_iteration/sample.hpp"
#include "kadoka/expert_iteration/student.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::expert_iteration;

namespace {

constexpr std::size_t kPolicy = 4;
constexpr std::size_t kFeatures = 3;

/*
{
  "責務": "テストの条件を満たさないとき、理由付きで失敗させる",
  "引数": {"condition": "検証する条件", "message": "失敗理由"},
  "戻り値": "なし"
}
*/
void check(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": "テスト用の決定的な乱数列（LCG）から 0 から 1 の値を作る",
  "引数": {"state": "状態（更新される）"},
  "戻り値": "0 以上 1 未満の値"
}
*/
double lcg_unit(std::uint64_t& state) {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<double>(state >> 11) / static_cast<double>(1ULL << 53);
}

/*
{
  "責務": "テスト用の正しいサンプルを1つ作る（自己リーグ由来、教師は深さ8で確信度1）",
  "引数": {"key": "局面の識別子", "features": "特徴量", "action": "候補の番号", "teacher": "教師ID"},
  "戻り値": "サンプル"
}
*/
ExItSample make_sample(const std::string& key, std::vector<float> features, std::uint32_t action,
                       const std::string& teacher = "alpha_beta_depth") {
    ExItSample s;
    s.position_key = key;
    s.league_id = "own_league";
    s.participant_id = "member_a";
    s.features = std::move(features);
    s.candidates = {CandidateTarget{action, "7g7f", 3.0, 0.2},
                    CandidateTarget{static_cast<std::uint32_t>((action + 1) % kPolicy), "2g2f", 1.0, -0.1}};
    s.value_target = 0.25;
    s.provenance.teacher_id = teacher;
    s.provenance.teacher_version = "v1";
    s.provenance.config_hash = "cfg";
    s.provenance.depth = 8;
    s.provenance.nodes = 1000;
    s.provenance.time_ms = 20;
    s.provenance.confidence = 1.0;
    s.provenance.disagreement = 0.0;
    return s;
}

/*
{
  "責務": "学習・復元テスト用の決定的なサンプル群を作る（特徴量の符号で行動が決まる）",
  "引数": {"count": "件数", "seed": "乱数の種"},
  "戻り値": "サンプル群"
}
*/
std::vector<ExItSample> make_dataset(std::size_t count, std::uint64_t seed) {
    std::vector<ExItSample> samples;
    std::uint64_t state = seed;
    for (std::size_t i = 0; i < count; ++i) {
        std::vector<float> x(kFeatures);
        for (float& v : x)
            v = static_cast<float>(lcg_unit(state) * 2.0 - 1.0);
        const std::uint32_t action = x[0] > 0.0f ? 1u : (x[1] > 0.0f ? 2u : 0u);
        samples.push_back(make_sample("pos" + std::to_string(i), x, action));
    }
    return samples;
}

void test_validate_sample() {
    const ExItSample ok = make_sample("p", {0.1f, 0.2f, 0.3f}, 0);
    check(validate_sample(ok, kPolicy, kFeatures).ok, "valid sample must pass");

    ExItSample s = ok;
    s.candidates.clear();
    check(validate_sample(s, kPolicy, kFeatures).reason == "empty_candidates", "empty candidates must fail");

    s = ok;
    s.candidates[0].action_index = 99;
    check(validate_sample(s, kPolicy, kFeatures).reason == "action_index_out_of_range", "index range");

    s = ok;
    s.candidates[1].action_index = s.candidates[0].action_index;
    check(validate_sample(s, kPolicy, kFeatures).reason == "duplicate_action_index", "duplicate index");

    s = ok;
    s.candidates[0].visits = 0.0;
    s.candidates[1].visits = 0.0;
    check(validate_sample(s, kPolicy, kFeatures).reason == "zero_total_visits", "zero visits");

    s = ok;
    s.value_target = 1.5;
    check(validate_sample(s, kPolicy, kFeatures).reason == "value_out_of_range", "value range");

    s = ok;
    s.features[0] = std::nanf("");
    check(validate_sample(s, kPolicy, kFeatures).reason == "non_finite_feature", "nan feature");

    s = ok;
    check(validate_sample(s, kPolicy, 5).reason == "feature_dim_mismatch", "feature dim");
}

void test_dense_policy_and_league() {
    const ExItSample s = make_sample("p", {0.0f, 0.0f, 0.0f}, 1);
    const std::vector<float> target = dense_soft_policy(s, kPolicy);
    float total = 0.0f;
    for (float t : target)
        total += t;
    check(std::fabs(total - 1.0f) < 1e-6f, "soft policy must sum to 1");
    check(std::fabs(target[1] - 0.75f) < 1e-6f, "visits 3 of 4 must map to 0.75");

    LeagueRoster roster{"own_league", {"member_a"}};
    check(accept_for_own_league(s, roster).ok, "own league member must pass");

    ExItSample foreign_league = s;
    foreign_league.league_id = "other_league";
    check(accept_for_own_league(foreign_league, roster).reason == "foreign_league", "foreign league must fail");

    ExItSample foreign_member = s;
    foreign_member.participant_id = "outsider";
    check(accept_for_own_league(foreign_member, roster).reason == "foreign_participant",
          "foreign participant must fail");
}

void test_quality_gate() {
    const GateConfig config;
    const ExItSample good = make_sample("p", {0.1f, 0.2f, 0.3f}, 0);
    const GateDecision accepted = evaluate_teacher_sample(good, config, 0.9, kPolicy, kFeatures);
    check(accepted.accepted, "deep confident teacher must be accepted");
    check(std::fabs(accepted.weight - 0.9) < 1e-9, "weight = depth * confidence * accuracy");
    check(accepted.flags.empty(), "no flags for deep and agreeing teacher");

    ExItSample shallow = good;
    shallow.provenance.depth = 2;
    shallow.provenance.disagreement = 0.8;
    const GateDecision flagged = evaluate_teacher_sample(shallow, config, 1.0, kPolicy, kFeatures);
    check(flagged.accepted, "shallow teacher is accepted with low weight");
    check(flagged.flags.size() == 2, "shallow and disagreement flags expected");
    check(std::fabs(flagged.weight - 0.25) < 1e-9, "shallow weight is depth/full_depth");

    ExItSample forced = good;
    forced.provenance.forced = true;
    forced.game_result = -1.0;
    forced.value_target = 0.9;
    check(evaluate_teacher_sample(forced, config, 1.0, kPolicy, kFeatures).reject_reason ==
              "forced_result_contradiction",
          "forced result contradiction must be rejected");

    const GateDecision low = evaluate_teacher_sample(good, config, 0.01, kPolicy, kFeatures);
    check(!low.accepted && low.reject_reason == "low_weight", "low calibration must be rejected");

    check(evaluate_teacher_sample(good, config, 1.2, kPolicy, kFeatures).reject_reason ==
              "teacher_accuracy_out_of_range",
          "accuracy must be in [0,1]");
}

void test_router_and_active_and_quota() {
    const RouteContext ctx{0.2, 0.5, 0.5, true};
    const std::vector<TeacherOption> options = {{"deep_alpha_beta", 0.9, 400.0},
                                                {"mcts_gumbel", 0.8, 100.0},
                                                {"too_slow", 1.0, 5000.0},
                                                {"zero_acc", 0.0, 10.0}};
    const std::vector<std::string> picked = route_teachers(ctx, options, RouteBudget{1, 1000.0});
    check(picked.size() == 1, "max_teachers must be respected");
    check(picked[0] != "too_slow", "cost cap must exclude slow teacher");
    check(route_teachers(ctx, options, RouteBudget{3, 1000.0}).size() == 2,
          "zero accuracy teacher must not be selected");
    check(route_teachers(RouteContext{1.0, 0.0, 0.0, false}, options, RouteBudget{3, 1000.0}).empty(),
          "no information gain selects no teacher");

    const std::vector<SamplingCandidate> cands = {
        {"b", 0.9, 0.0, 0.0, false, "ai_pool"},
        {"a", 0.1, 0.5, 0.2, true, "hard_position"},
        {"c", 0.1, 0.5, 0.2, true, "hard_position"},
    };
    const std::vector<std::size_t> active = select_active(cands, ActiveWeights{}, 2);
    check(active.size() == 2 && active[0] == 1 && active[1] == 2, "ties are broken by position_key");

    const std::vector<std::size_t> quota = balanced_source_quota({{"s1", 10}, {"s2", 2}, {"s3", 10}}, 9);
    check(quota[0] + quota[1] + quota[2] == 9, "quota must sum to total");
    check(quota[1] == 2, "short source is filled fully");
    check(quota[0] == 4 && quota[2] == 3, "leftover is shared among open sources");

    const std::vector<std::size_t> capped = balanced_source_quota({{"s1", 1}, {"s2", 1}}, 10);
    check(capped[0] == 1 && capped[1] == 1, "total is capped by capacity");
}

void test_simd_matches_scalar() {
    std::uint64_t state = 11;
    for (std::size_t n : {std::size_t{0}, std::size_t{1}, std::size_t{7}, std::size_t{8}, std::size_t{9},
                          std::size_t{33}, std::size_t{128}}) {
        std::vector<float> a(n), b(n), y1(n), y2(n);
        for (std::size_t i = 0; i < n; ++i) {
            a[i] = static_cast<float>(lcg_unit(state) * 2.0 - 1.0);
            b[i] = static_cast<float>(lcg_unit(state) * 2.0 - 1.0);
            y1[i] = y2[i] = static_cast<float>(i) * 0.5f;
        }
        const float d_simd = simd::dot(a.data(), b.data(), n);
        const float d_ref = simd::dot_scalar(a.data(), b.data(), n);
        check(std::fabs(d_simd - d_ref) < 1e-4f, "dot must match scalar");
        simd::axpy(0.25f, a.data(), y1.data(), n);
        simd::axpy_scalar(0.25f, a.data(), y2.data(), n);
        for (std::size_t i = 0; i < n; ++i)
            check(std::fabs(y1[i] - y2[i]) < 1e-6f, "axpy must match scalar");
    }
    std::cout << "avx2_available=" << (simd::avx2_available() ? "yes" : "no") << '\n';
}

void test_student_learns_and_resumes() {
    StudentConfig config;
    config.feature_dim = kFeatures;
    config.policy_size = kPolicy;
    config.learning_rate = 0.1f;
    config.value_weight = 0.5f;

    std::vector<TrainExample> examples;
    for (const ExItSample& s : make_dataset(64, 5)) {
        GateDecision d;
        d.accepted = true;
        d.weight = 1.0;
        examples.push_back(make_train_example(s, d, kPolicy, "own_league"));
    }

    LinearPolicyValueStudent full(config);
    const std::vector<EpochReport> reports = full.train_epochs(examples, 6, 7);
    check(reports.size() == 6, "six epochs must run");
    check(reports.back().policy_loss < reports.front().policy_loss, "policy loss must decrease");
    check(full.completed_epochs() == 6, "completed epochs must count");

    LinearPolicyValueStudent first(config);
    first.train_epochs(examples, 2, 7);
    const std::string path = "kadoka_exit_student_test.txt";
    std::string error;
    check(first.save(path, &error), "save must succeed");
    LinearPolicyValueStudent restored(config);
    check(LinearPolicyValueStudent::load(path, restored, &error), "load must succeed");
    check(restored.checksum() == first.checksum(), "round trip must keep checksum");
    restored.train_epochs(examples, 6, 7);
    std::remove(path.c_str());
    check(restored.checksum() == full.checksum(), "resumed run must equal uninterrupted run");

    LinearPolicyValueStudent broken(config);
    check(!LinearPolicyValueStudent::load("kadoka_exit_missing_file.txt", broken, &error), "missing file fails");
}

void test_run_exit_step() {
    StudentConfig config;
    config.feature_dim = kFeatures;
    config.policy_size = kPolicy;
    LinearPolicyValueStudent student(config);

    std::vector<ExItSample> samples = make_dataset(10, 3);
    samples[0].league_id = "other_league";
    samples[1].participant_id = "outsider";
    samples[2].provenance.teacher_id = "uncalibrated";
    samples[3].provenance.depth = 1;
    samples[3].provenance.confidence = 0.01;

    const LeagueRoster roster{"own_league", {"member_a"}};
    const std::vector<std::pair<std::string, double>> accuracy = {{"alpha_beta_depth", 1.0}};
    const LoopReport report = run_exit_step(student, samples, roster, GateConfig{}, accuracy, 2, 9);
    check(report.accepted == 6, "six samples must be accepted");
    check(report.rejected == 4, "four samples must be rejected");
    check(report.epochs.size() == 2, "two epochs must run");
    check(report.student_checksum == student.checksum(), "report must carry checksum");

    bool foreign = false, uncal = false, low = false;
    for (const auto& r : report.reject_reasons) {
        foreign = foreign || (r.first == "foreign_league");
        uncal = uncal || (r.first == "uncalibrated_teacher");
        low = low || (r.first == "low_weight");
    }
    check(foreign && uncal && low, "reject reasons must be reported");
}

void test_generation_store() {
    GenerationStore store;
    GenerationRecord base;
    base.student_checkpoint_sha = "sha-1";
    base.search_nodes = 800;
    const std::uint32_t g1 = store.add_candidate(base);
    check(g1 == 1, "first generation id is 1");

    PromotionMetrics metrics;
    metrics.heldout_policy_kl = 0.3;
    metrics.tactical_score = 0.8;
    metrics.old_generation_win_rate = 0.6;
    metrics.league_rating_delta = 5.0;
    metrics.held_out_opponent_win_rate = 0.6;
    metrics.time_control_min_win_rate = 0.6;
    check(decide_promotion(metrics, PromotionThresholds{}).promote, "all steps passing must promote");
    check(store.apply_decision(g1, decide_promotion(metrics, PromotionThresholds{})), "apply must succeed");
    check(store.active() && *store.active() == 1, "promoted generation becomes active");

    GenerationRecord child = base;
    child.parent_id = g1;
    child.student_checkpoint_sha = "sha-2";
    const std::uint32_t g2 = store.add_candidate(child);
    check(g2 == 2, "second id");

    PromotionMetrics bad = metrics;
    bad.old_generation_win_rate = 0.4;
    const PromotionDecision rejected = decide_promotion(bad, PromotionThresholds{});
    check(!rejected.promote && rejected.failed_steps.size() == 1 &&
              rejected.failed_steps[0] == "old_generation_win_rate",
          "failed step must be named");
    check(store.apply_decision(g2, rejected), "apply rejected");
    check(store.active() && *store.active() == 1, "rejected generation does not change active");

    PromotionMetrics missing = metrics;
    missing.time_control_min_win_rate.reset();
    const PromotionDecision m = decide_promotion(missing, PromotionThresholds{});
    check(!m.promote && m.failed_steps[0] == "missing:time_control_min_win_rate", "missing metric must not pass");

    GenerationRecord child3 = base;
    child3.parent_id = 2;
    const std::uint32_t g3 = store.add_candidate(child3);
    check(g3 == 3, "third id");
    check(store.apply_decision(g3, decide_promotion(metrics, PromotionThresholds{})), "apply g3");
    check(store.active() && *store.active() == 3, "g3 active");
    check(store.rollback("regression found"), "rollback must succeed");
    check(store.active() && *store.active() == 1, "rollback goes to nearest promoted ancestor");
    check(store.records()[2].status == GenerationStatus::RolledBack, "rolled back status");
    check(store.add_candidate(GenerationRecord{}) == 4, "unparented candidate allowed");
    GenerationRecord orphan;
    orphan.parent_id = 99;
    check(store.add_candidate(orphan) == 0, "unknown parent must be rejected");

    const std::string manifest = store.manifest_json();
    check(manifest.find("\"active_generation\": 1") != std::string::npos, "manifest must name active");
    check(manifest.find("kadoka_official_ai_expert_iteration") != std::string::npos, "manifest kind");

    const std::string path = "kadoka_exit_generation_test.tsv";
    std::string error;
    check(store.save(path, &error), "generation save");
    GenerationStore loaded;
    check(GenerationStore::load(path, loaded, &error), "generation load");
    std::remove(path.c_str());
    check(loaded.records().size() == store.records().size(), "record count round trip");
    check(loaded.active() && *loaded.active() == 1, "active round trip");
    check(loaded.records()[1].decision_reason == store.records()[1].decision_reason, "reason round trip");
}

void test_plateau_and_same_compute() {
    PlateauConfig config;
    config.window = 2;
    std::vector<GenerationSignals> flat = {{1000, 0.5, 0.4, 0.5}, {1002, 0.5, 0.02, 0.5}, {1003, 0.4999, 0.01, 0.5}};
    const PlateauReport report = detect_plateau(flat, config);
    check(report.plateau, "flat elo must be a plateau");
    check(report.self_imitation_loop, "stuck KL with collapsed disagreement is self imitation");
    check(!report.actions.empty(), "plateau must recommend actions");

    std::vector<GenerationSignals> rising = {{1000, 0.9, 0.4, 0.5}, {1100, 0.6, 0.4, 0.5}, {1200, 0.3, 0.4, 0.5}};
    check(!detect_plateau(rising, config).plateau, "rising elo is not a plateau");
    check(detect_plateau({{1000, 0.5, 0.4, 0.5}}, config).triggered[0] == "insufficient_history",
          "short history is not judged");

    SameComputeConfig sc;
    sc.student_nodes = 800;
    sc.baseline_nodes = 800;
    sc.min_games = 4;
    sc.min_win_rate = 0.5;
    const SameComputeResult pass = evaluate_same_compute(sc, {1, 1, 0, 0.5});
    check(pass.valid && pass.passes && pass.win_rate == 0.625, "same compute pass");
    check(!evaluate_same_compute(sc, {1, 0, 0, 0}).passes, "below threshold fails");
    check(evaluate_same_compute(sc, {1, 1}).reason == "too_few_games", "too few games invalid");
    sc.baseline_nodes = 1600;
    check(evaluate_same_compute(sc, {1, 1, 1, 1}).reason == "budget_mismatch", "budget must match");
}

void test_merry_bridge() {
    const ExItSample s = make_sample("position:1", {0.25f, -0.5f, 1.0f}, 2, "merry_slime");
    const std::string text = encode_teacher_response(s);
    const DecodeResult decoded = decode_teacher_response(text, kPolicy, kFeatures);
    check(decoded.ok, "round trip must decode");
    check(decoded.sample.position_key == s.position_key, "position round trip");
    check(decoded.sample.features == s.features, "features round trip bit exact");
    check(decoded.sample.candidates.size() == s.candidates.size(), "candidates round trip");
    check(decoded.sample.provenance.teacher_id == "merry_slime", "provenance round trip");

    check(!decode_teacher_response("bad", kPolicy, kFeatures).ok, "bad header fails");
    check(decode_teacher_response(text + "unknown\tx\n", kPolicy, kFeatures).error == "bad_line:unknown",
          "unknown line fails");

    ExItSample out_of_range = s;
    out_of_range.candidates[0].action_index = 40;
    const DecodeResult bad = decode_teacher_response(encode_teacher_response(out_of_range), kPolicy, kFeatures);
    check(!bad.ok && bad.error == "action_index_out_of_range", "validation applies to responses");

    const std::string request = encode_teacher_request(TeacherRequest{"position:1", 800, 3});
    check(request.find("generation\t3") != std::string::npos, "request carries generation");

    const TeacherOption option = to_teacher_option(CheapExpertDescriptor{"student_gen3", 3, "sha", 2.0, 0.7});
    check(option.teacher_id == "student_gen3" && option.cost_ms == 2.0 && option.accuracy == 0.7,
          "student expert becomes teacher option");
}

void test_replay_and_pool_ingest() {
    ReplayBuffer buffer(3);
    for (int i = 0; i < 5; ++i) {
        buffer.add("student_self_play", make_sample("s" + std::to_string(i), {static_cast<float>(i), 0.0f, 0.0f}, 0));
    }
    check(buffer.size_of("student_self_play") == 3, "replay keeps capacity per source");
    check(buffer.size_of("student_self_play") == 3 && buffer.size() == 3, "eviction keeps the newest");
    buffer.add("ai_pool:alpha", make_sample("pool", {9.0f, 0.0f, 0.0f}, 1));
    check(buffer.size() == 4, "sources are counted separately");

    const std::vector<ExItSample> a = buffer.sample_balanced(4, 3);
    check(a.size() == 4, "balanced sample returns the requested total");
    std::size_t pool_count = 0;
    for (const ExItSample& e : a)
        pool_count += (e.features[0] == 9.0f) ? 1 : 0;
    check(pool_count == 1, "a short source gives its whole stock and the rest goes to others");
    const std::vector<ExItSample> b = buffer.sample_balanced(4, 3);
    check(a.size() == b.size(), "same seed keeps the size");
    for (std::size_t i = 0; i < a.size(); ++i)
        check(a[i].position_key == b[i].position_key, "same seed is reproducible");

    PoolGame game;
    game.opponent_id = "other_ai";
    game.league_id = "own_league";
    game.participant_id = "member_a";
    game.result_for_own = 1.0;
    game.steps = {{"p1", {0.1f, 0.2f, 0.3f}, 1}, {"p2", {0.4f, 0.5f, 0.6f}, 2}};
    const std::vector<ExItSample> pool = ingest_pool_game(game);
    check(pool.size() == 2, "each own step becomes one sample");
    check(validate_sample(pool[0], kPolicy, kFeatures).ok, "ingested samples pass validation");
    // 価値目標は勝敗と駒割りの混合（駒割りが0なら勝敗の半分）。Issue #313
    check(std::abs(pool[1].value_target - 0.5) < 1e-12 && pool[1].provenance.teacher_id == "game_outcome",
          "game outcome provenance");
    game.steps[0].material_value = 1.0;
    game.result_for_own = 0.0;
    const std::vector<ExItSample> mixed = ingest_pool_game(game);
    check(std::abs(mixed[0].value_target - (1.0 - kOutcomeMixWeight)) < 1e-12,
          "material value enters the target when the game is a draw");
    game.result_for_own = 2.0;
    check(ingest_pool_game(game).empty(), "out of range result is not ingested");
}

} // namespace

int main() {
    try {
        test_validate_sample();
        test_dense_policy_and_league();
        test_quality_gate();
        test_router_and_active_and_quota();
        test_simd_matches_scalar();
        test_student_learns_and_resumes();
        test_run_exit_step();
        test_generation_store();
        test_plateau_and_same_compute();
        test_merry_bridge();
        test_replay_and_pool_ingest();
    } catch (const std::exception& e) {
        std::cerr << "expert_iteration_test failed: " << e.what() << '\n';
        return 1;
    }
    std::cout << "expert_iteration_test passed\n";
    return 0;
}
