#include "kadoka/yuna/yuna.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

// 型による境界: 学習時の可視性の型は本番入力の型へ変換できない（コンパイル時検査）。
static_assert(!std::is_convertible_v<kadoka::yuna::PrivilegedFeatures, kadoka::yuna::DeployFeatures>,
              "privileged features must not convert to deploy features");
static_assert(!std::is_convertible_v<kadoka::yuna::PostGameFeatures, kadoka::yuna::DeployFeatures>,
              "post-game features must not convert to deploy features");
static_assert(!std::is_constructible_v<kadoka::yuna::StudentInput, kadoka::yuna::PrivilegedFeatures,
                                       std::vector<kadoka::yuna::DeployFeatures>>,
              "StudentInput must not be constructible from privileged position");

// {
//   責務: [check: 条件がfalseならテストを失敗させる],
//   処理: [1: 失敗理由を例外で通知する],
//   引数: [condition: 検証条件] [message: 失敗理由],
//   戻り値: []
// }
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_tie_sample: 全候補が同じ本番・隠し特徴量を持つ同点の局面を作る],
//   処理: [1: 候補数分の同一特徴量を並べる 2: 評価専用の値を同点にする],
//   引数: [count: 候補数],
//   戻り値: [同点の局面]
// }
kadoka::yuna::TeacherSample make_tie_sample(std::size_t count) {
    kadoka::yuna::TeacherSample s;
    s.deploy_position = kadoka::yuna::DeployFeatures{{0.1, -0.2}};
    s.privileged_position = kadoka::yuna::PrivilegedFeatures{{0.3}};
    for (std::size_t i = 0; i < count; ++i) {
        s.deploy_candidates.push_back(kadoka::yuna::DeployFeatures{{0.5, 0.5}});
        s.privileged_candidates.push_back(kadoka::yuna::PrivilegedFeatures{{0.0}});
        s.post_game_candidates.push_back(kadoka::yuna::PostGameFeatures{{0.2}});
        s.evaluation_truth.push_back(0.2);
    }
    s.noise_seed = 7;
    return s;
}

// {
//   責務: [test_visibility_and_firewall: 可視性の名前と本番入力の作り方を検証する],
//   処理: [1: 可視性の名前を確認する 2: 本番入力が本番観測だけをコピーすることを確認する],
//   引数: [],
//   戻り値: []
// }
void test_visibility_and_firewall() {
    using kadoka::yuna::Visibility;
    check(kadoka::yuna::visibility_name(Visibility::DeployVisible) == "DEPLOY_VISIBLE", "deploy visibility name");
    check(kadoka::yuna::visibility_name(Visibility::PostGameOnly) == "POST_GAME_ONLY", "post game visibility name");

    const auto samples = kadoka::yuna::generate_synthetic_samples({}, 11, 3);
    const auto input = kadoka::yuna::make_student_input(samples[0]);
    check(input.position.values == samples[0].deploy_position.values, "student position must be deploy only");
    check(input.candidates.size() == samples[0].deploy_candidates.size(), "student candidate count");
    for (std::size_t i = 0; i < input.candidates.size(); ++i)
        check(input.candidates[i].values == samples[0].deploy_candidates[i].values, "student candidates");
}

// {
//   責務: [test_feature_name_guard: 本番特徴量に特権を示す名前が混ざると拒否されることを検証する],
//   処理: [1: 禁止名だけが検出されることを確認する 2: 禁止名を含む署名が作られないことを確認する],
//   引数: [],
//   戻り値: []
// }
void test_feature_name_guard() {
    using kadoka::yuna::FeatureSpec;
    using kadoka::yuna::Visibility;
    const std::vector<FeatureSpec> specs = {
        {"deploy_0", Visibility::DeployVisible},
        {"future_result", Visibility::DeployVisible},
        {"teacher_q", Visibility::TrainPrivileged},
    };
    const auto bad = kadoka::yuna::visibility_violations(specs);
    check(bad.size() == 1 && bad[0] == "future_result", "only the forbidden deploy name must be reported");

    const auto sig = kadoka::yuna::make_deploy_signature(4);
    check(sig.inputs.size() == 4, "signature must declare each deploy feature");
    check(sig.schema_version == "deploy_visible_v1", "signature schema version");
    for (const auto& spec : sig.inputs)
        check(spec.visibility == Visibility::DeployVisible, "signature inputs must be deploy visible");

    bool threw = false;
    try {
        (void)kadoka::yuna::make_deploy_signature(0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "zero deploy dimension must be rejected");
}

// {
//   責務: [test_generator_and_teacher: 合成局面の再現性と教師の誤差の大きさを検証する],
//   処理: [1: 同じ種は同じ局面、違う種は違う局面 2: 深い探索は本番のみの評価より真の値に近いことを確認する],
//   引数: [],
//   戻り値: []
// }
void test_generator_and_teacher() {
    const kadoka::yuna::SyntheticConfig cfg;
    const auto a = kadoka::yuna::generate_synthetic_samples(cfg, 5, 20);
    const auto b = kadoka::yuna::generate_synthetic_samples(cfg, 5, 20);
    const auto c = kadoka::yuna::generate_synthetic_samples(cfg, 6, 20);
    check(a.size() == 20, "generator must return requested count");
    check(a[3].evaluation_truth == b[3].evaluation_truth, "same seed must reproduce samples");
    check(a[3].evaluation_truth != c[3].evaluation_truth, "different seed must change samples");

    const kadoka::yuna::TeacherConfig tcfg;
    double deep_err = 0.0;
    double shallow_err = 0.0;
    std::size_t n = 0;
    for (const auto& s : a) {
        const auto deep = kadoka::yuna::member_scores(s, "deep_search", tcfg);
        const auto shallow = kadoka::yuna::member_scores(s, "shallow_deploy", tcfg);
        for (std::size_t i = 0; i < deep.size(); ++i) {
            deep_err += std::abs(deep[i] - s.evaluation_truth[i]);
            shallow_err += std::abs(shallow[i] - s.evaluation_truth[i]);
            ++n;
        }
    }
    check(deep_err / n < shallow_err / n, "deep search must be closer to truth than deploy-only evaluation");

    bool threw = false;
    try {
        (void)kadoka::yuna::member_scores(a[0], "unknown_member", tcfg);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "unknown teacher member must be rejected");
}

// {
//   責務: [test_rich_target: 蒸留目標が分布・価値・信頼度の範囲を満たし、同点と空入力を扱うことを検証する],
//   処理: [1: 合議目標の範囲を確認する 2: 同点は一様分布になることを確認する 3: 空の教師と空の候補を拒否する],
//   引数: [],
//   戻り値: []
// }
void test_rich_target() {
    const kadoka::yuna::TeacherConfig tcfg;
    const auto samples = kadoka::yuna::generate_synthetic_samples({}, 9, 5);
    const std::vector<std::string> members = {"deep_search", "expert_committee", "post_game_reanalysis"};
    for (const auto& s : samples) {
        const auto t = kadoka::yuna::build_teacher_target(s, members, tcfg);
        double sum = 0.0;
        for (const double p : t.soft_policy)
            sum += p;
        check(std::abs(sum - 1.0) < 1e-9, "soft policy must sum to one");
        check(t.value >= -1.0 && t.value <= 1.0, "value must be within [-1, 1]");
        check(t.weight > 0.0 && t.weight <= 1.0, "weight must be within (0, 1]");
        check(t.disagreement >= 0.0, "disagreement must be nonnegative");
        check(t.provenance == members, "provenance must list the teachers");
    }

    const auto single = kadoka::yuna::build_teacher_target(samples[0], {"deep_search"}, tcfg);
    check(single.disagreement == 0.0 && single.weight == 1.0, "one teacher has no disagreement");

    const auto tie = kadoka::yuna::build_teacher_target(make_tie_sample(3), {"post_game_reanalysis"}, tcfg);
    for (const double p : tie.soft_policy)
        check(std::abs(p - 1.0 / 3.0) < 1e-12, "tied candidates must get a uniform policy");

    bool threw = false;
    try {
        (void)kadoka::yuna::build_teacher_target(samples[0], {}, tcfg);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "empty teacher list must be rejected");

    threw = false;
    try {
        (void)kadoka::yuna::build_teacher_target(kadoka::yuna::TeacherSample{}, members, tcfg);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "sample without candidates must be rejected");
}

// {
//   責務: [test_student_distillation: 蒸留で教師との差が縮み、不確かさの判定と設定の検査が働くことを検証する],
//   処理: [1: 学習後のKLが未学習より小さいことを確認する 2: 閾値で上位Expertへの判定が変わることを確認する 3: 不正設定を拒否する],
//   引数: [],
//   戻り値: []
// }
void test_student_distillation() {
    const kadoka::yuna::TeacherConfig tcfg;
    const auto samples = kadoka::yuna::generate_synthetic_samples({}, 21, 120);
    const std::vector<std::string> members = {"deep_search", "expert_committee", "post_game_reanalysis"};
    const auto data = kadoka::yuna::build_deploy_dataset(samples, members, tcfg);

    kadoka::yuna::StudentConfig untrained_cfg;
    untrained_cfg.epochs = 0;
    const auto untrained = kadoka::yuna::train_student(data, untrained_cfg, members);
    const auto trained = kadoka::yuna::train_student(data, kadoka::yuna::StudentConfig{}, members);
    check(trained.teacher_gap_estimate < untrained.teacher_gap_estimate, "distillation must reduce the teacher gap");
    check(trained.provenance == members, "student must keep teacher provenance");

    const auto out = untrained.predict(data[0].input);
    check(out.uncertainty > 0.99, "untrained student must be maximally uncertain");
    check(out.needs_stronger_expert, "uncertainty above threshold must request a stronger expert");

    kadoka::yuna::StudentConfig lenient = kadoka::yuna::StudentConfig{};
    lenient.uncertainty_threshold = 1.0;
    const auto relaxed = kadoka::yuna::train_student(data, lenient, members);
    check(!relaxed.predict(data[0].input).needs_stronger_expert, "threshold 1 must not request an expert");

    kadoka::yuna::StudentConfig bad;
    bad.learning_rate = 0.0;
    bool threw = false;
    try {
        (void)kadoka::yuna::train_student(data, bad, members);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "non-positive learning rate must be rejected");

    threw = false;
    try {
        (void)untrained.predict(kadoka::yuna::StudentInput{{{1.0}}, {}});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "input without candidates must be rejected");
}

// {
//   責務: [test_leakage_audit: 隠し情報の漏洩と呼び出し順の汚染を検出できることを検証する],
//   処理: [1: 本番入力だけを使う出力は合格 2: 隠し値を混ぜた出力は不合格 3: 呼び出し順で変わる出力は不合格],
//   引数: [],
//   戻り値: []
// }
void test_leakage_audit() {
    const kadoka::yuna::TeacherConfig tcfg;
    const auto samples = kadoka::yuna::generate_synthetic_samples({}, 33, 30);
    const std::vector<std::string> members = {"deep_search"};
    const auto data = kadoka::yuna::build_deploy_dataset(samples, members, tcfg);
    const auto model = kadoka::yuna::train_student(data, kadoka::yuna::StudentConfig{}, members);

    const auto firewall = [&model](const kadoka::yuna::TeacherSample& s) {
        return model.predict(kadoka::yuna::make_student_input(s));
    };
    const auto clean = kadoka::yuna::audit_leakage(firewall, samples, 1);
    check(clean.passed() && clean.checked == samples.size(), "firewall path must pass the leakage audit");

    const auto leaking = [&model](const kadoka::yuna::TeacherSample& s) {
        auto out = model.predict(kadoka::yuna::make_student_input(s));
        out.value += 0.1 * s.privileged_position.values[0];
        return out;
    };
    const auto leak_report = kadoka::yuna::audit_leakage(leaking, samples, 1);
    check(!leak_report.passed() && leak_report.first_failed_index.has_value(), "privileged leakage must be detected");

    std::size_t calls = 0;
    const auto stateful = [&model, &calls](const kadoka::yuna::TeacherSample& s) {
        ++calls;
        auto out = model.predict(kadoka::yuna::make_student_input(s));
        out.uncertainty += 1e-6 * static_cast<double>(calls);
        return out;
    };
    check(!kadoka::yuna::audit_leakage(stateful, samples, 1).passed(), "call-order contamination must be detected");

    const double kl = kadoka::yuna::evaluate_truth_kl(model, samples, tcfg.temperature);
    check(std::isfinite(kl) && kl >= 0.0, "truth KL must be finite and nonnegative");
}

// {
//   責務: [test_ablation_gate: 寄与の分離を実行し、強度判定が実測と一致することを検証する],
//   処理: [1: 5構成の行が揃うことを確認する 2: 強度判定が総合教師と本番のみのKLの大小関係と一致することを確認する],
//   引数: [],
//   戻り値: []
// }
void test_ablation_gate() {
    const auto train = kadoka::yuna::generate_synthetic_samples({}, 101, 200);
    const auto test = kadoka::yuna::generate_synthetic_samples({}, 202, 100);
    const auto report =
        kadoka::yuna::run_ablation(train, test, kadoka::yuna::TeacherConfig{}, kadoka::yuna::StudentConfig{});
    check(report.rows.size() == 5, "ablation must report five rows");
    for (const auto& row : report.rows) {
        check(std::isfinite(row.heldout_kl) && row.heldout_kl >= 0.0, "ablation KL must be finite");
        check(row.heldout_top1 >= 0.0 && row.heldout_top1 <= 1.0, "top1 rate must be within [0, 1]");
    }
    // 本構成（確定値の合議）は本番のみを上回らない（#316 の未達事項。設計書に実測値を記録）。
    // ここでは判定器が実測の大小関係をそのまま返すことを検証する。
    double combined_kl = 0.0;
    double baseline_kl = 0.0;
    for (const auto& row : report.rows) {
        if (row.name == "combined")
            combined_kl = row.heldout_kl;
        if (row.baseline)
            baseline_kl = row.heldout_kl;
    }
    check(report.strength_gate_passed == (combined_kl < baseline_kl), "strength gate must follow measured KL");
}

int main() {
    try {
        test_visibility_and_firewall();
        test_feature_name_guard();
        test_generator_and_teacher();
        test_rich_target();
        test_student_distillation();
        test_leakage_audit();
        test_ablation_gate();
    } catch (const std::exception& e) {
        std::cerr << "kadoka_yuna_test failed: " << e.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_yuna_test passed\n";
    return 0;
}
