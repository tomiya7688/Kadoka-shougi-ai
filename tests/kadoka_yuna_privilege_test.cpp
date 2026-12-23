#include "kadoka/yuna/privilege.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace kadoka::yuna;

int g_passed = 0;

/* {"責務": "require: 条件が偽ならテストを失敗させる", "処理": ["1: 条件が偽なら runtime_error を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "エラー": "期待条件が偽なら runtime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
    ++g_passed;
}

/* {"責務": "expect_invalid: 関数が invalid_argument を送出することを確認する", "処理": ["1: 関数を実行する", "2: invalid_argument なら成功とする", "3: それ以外は失敗とする"], "引数": {"message": "失敗理由", "body": "検査する処理"}, "戻り値": {}, "エラー": "invalid_argument を送出しなければ runtime_error"} */
void expect_invalid(const std::string& message, const std::function<void()>& body) {
    try {
        body();
    } catch (const std::invalid_argument&) {
        ++g_passed;
        return;
    }
    throw std::runtime_error(message + "（invalid_argument が送出されませんでした）");
}

/* {"責務": "near: 2つの値が許容誤差内で等しいかを返す", "処理": ["1: 差の絶対値を許容誤差と比べる"], "引数": {"a": "値", "b": "値", "tolerance": "許容誤差"}, "戻り値": {"equal": "許容誤差内なら true"}, "副作用": "なし"} */
bool near(const double a, const double b, const double tolerance = 1e-9) {
    return std::abs(a - b) <= tolerance;
}

/* {"責務": "deploy_schema: 本番入力のテスト用スキーマを作る", "処理": ["1: board（長さ3）と hand（長さ2）の2要素を並べる"], "引数": {}, "戻り値": {"schema": "テスト用スキーマ"}, "副作用": "なし"} */
DeploySchema deploy_schema() {
    DeploySchema schema;
    schema.fields = {FieldSpec{"board", 3}, FieldSpec{"hand", 2}};
    return schema;
}

/* {"責務": "deploy_fields: 本番入力の要素一覧を作る", "処理": ["1: board と hand を deploy_visible で作る"], "引数": {}, "戻り値": {"fields": "要素一覧"}, "副作用": "なし"} */
std::vector<TaggedField> deploy_fields() {
    return {TaggedField{"board", Visibility::deploy_visible, {0.1, 0.2, 0.3}},
            TaggedField{"hand", Visibility::deploy_visible, {1.0, 0.0}}};
}

/* {"責務": "privileged_field: 指定の可視性を持つ非本番要素を作る", "処理": ["1: 名前と可視性と値を設定する"], "引数": {"visibility": "可視性", "value": "値"}, "戻り値": {"field": "要素"}, "副作用": "なし"} */
TaggedField privileged_field(const Visibility visibility, const double value) {
    return TaggedField{"secret_" + visibility_name(visibility), visibility, {value, value}};
}

/* {"責務": "make_target: 検査用の target を作る", "処理": ["1: 指定の policy と value と不一致で target を作る"], "引数": {"policy": "候補手の分布", "value": "評価値", "disagreement": "不一致"}, "戻り値": {"target": "target"}, "副作用": "なし"} */
TeacherTarget make_target(const std::vector<double>& policy, const double value, const double disagreement = 0.0) {
    TeacherTarget target;
    target.soft_policy = policy;
    target.value = value;
    target.confidence = 1.0;
    target.disagreement = disagreement;
    return target;
}

/* {"責務": "StudentFixture: 本番専用の署名を持つ検査用 Student（入力は DeployInput だけ。教師を呼ばない）", "処理": ["1: schema を返す", "2: 入力の連結値から一様な policy と value を作る"], "引数": {}, "戻り値": {}, "副作用": "なし", "補足": "#316 の推論時に教師サービスなしで動く形の検査用実装"} */
class StudentFixture final : public StudentModel {
  public:
    /* {"責務": "schema: 受け取る入力の形を返す", "処理": ["1: 検査用スキーマを返す"], "引数": {}, "戻り値": {"schema": "入力の形"}, "副作用": "なし"} */
    DeploySchema schema() const override {
        return deploy_schema();
    }

    /* {"責務": "infer: 本番入力だけから検査用の出力を作る", "処理": ["1: 入力の連結値の有無で value を決める", "2: 一様な policy と信頼度を入れる"], "引数": {"input": "本番入力"}, "戻り値": {"output": "推論結果"}, "副作用": "なし"} */
    StudentOutput infer(const DeployInput& input) const override {
        StudentOutput output;
        output.policy = {0.5, 0.5};
        output.value = input.flatten().empty() ? 0.0 : 0.25;
        output.confidence = 0.5;
        output.uncertainty = student_uncertainty(output.policy, 0.0);
        output.teacher_provenance = "deploy_only_fixture";
        return output;
    }
};

/* {"責務": "MerrySlimeFixture: 賢者メリースライム Expert I/F の検査用実装", "処理": ["1: 本番入力を受け取り固定の助言を返す"], "引数": {}, "戻り値": {}, "副作用": "なし"} */
class MerrySlimeFixture final : public ExpertPort {
  public:
    /* {"責務": "advise: 本番入力から検査用の助言を返す", "処理": ["1: 入力の有無で value を決める"], "引数": {"input": "本番入力"}, "戻り値": {"advice": "Expert の助言"}, "副作用": "なし"} */
    ExpertAdvice advise(const DeployInput& input) const override {
        return ExpertAdvice{"merry_slime", {1.0, 0.0}, input.flatten().empty() ? 0.0 : 0.9, 0.8};
    }
};

/* {"責務": "test_firewall: DeployInput が非本番要素を拒否することを検査する", "処理": ["1: 4種の非本番可視性で bind を試す", "2: 拒否されることを確認する"], "引数": {}, "戻り値": {}, "エラー": "拒否されなければ runtime_error"} */
void test_firewall() {
    for (const Visibility visibility : {Visibility::train_privileged, Visibility::post_game_only,
                                        Visibility::teacher_internal, Visibility::target_only}) {
        auto fields = deploy_fields();
        fields.push_back(privileged_field(visibility, 1.0));
        DeploySchema schema = deploy_schema();
        schema.fields.push_back(FieldSpec{"secret", 2});
        expect_invalid("非本番要素が本番入力に入ってはいけません", [&] { bind_deploy_input(schema, fields); });
    }
    const DeployInput input = bind_deploy_input(deploy_schema(), deploy_fields());
    require(input.fields().size() == 2, "本番要素だけなら受け取れる必要があります");
    require(input.flatten().size() == 5, "flatten は全要素の長さの合計を返す必要があります");
}

/* {"責務": "test_schema_mismatch: スキーマの順序・名前・長さ・有限性の不一致を拒否することを検査する", "処理": ["1: 要素数・名前・長さ・非有限値の各不一致で bind を試す"], "引数": {}, "戻り値": {}, "エラー": "拒否されなければ runtime_error"} */
void test_schema_mismatch() {
    auto fields = deploy_fields();
    std::swap(fields[0], fields[1]);
    expect_invalid("順序の違いを拒否する必要があります", [&] { bind_deploy_input(deploy_schema(), fields); });

    fields = deploy_fields();
    fields[0].values.push_back(0.4);
    expect_invalid("長さの違いを拒否する必要があります", [&] { bind_deploy_input(deploy_schema(), fields); });

    fields = deploy_fields();
    fields[1].name = "other";
    expect_invalid("名前の違いを拒否する必要があります", [&] { bind_deploy_input(deploy_schema(), fields); });

    fields = deploy_fields();
    fields[0].values[0] = std::nan("");
    expect_invalid("非有限値を拒否する必要があります", [&] { bind_deploy_input(deploy_schema(), fields); });

    fields = deploy_fields();
    fields.pop_back();
    expect_invalid("要素数の違いを拒否する必要があります", [&] { bind_deploy_input(deploy_schema(), fields); });
}

/* {"責務": "test_leakage_ci: 漏洩のある推論を検出し、本番専用の推論は通すことを検査する", "処理": ["1: 本番要素だけを使う推論は通ることを確認する", "2: 各非本番クラスを読む推論は検出されることを確認する"], "引数": {}, "戻り値": {}, "エラー": "検出結果が期待と違えば runtime_error"} */
void test_leakage_ci() {
    auto all = deploy_fields();
    for (const Visibility visibility : {Visibility::train_privileged, Visibility::post_game_only,
                                        Visibility::teacher_internal, Visibility::target_only})
        all.push_back(privileged_field(visibility, 0.5));

    /* 本番専用: 非本番要素を除いてから bind し、推論する。 */
    const RawPredictor clean = [](const std::vector<TaggedField>& fields) {
        std::vector<TaggedField> deploy;
        for (const auto& field : fields) {
            if (field.visibility == Visibility::deploy_visible)
                deploy.push_back(field);
        }
        const DeployInput input = bind_deploy_input(deploy_schema(), deploy);
        return StudentFixture{}.infer(input).policy;
    };
    const LeakageReport clean_report = check_privilege_leakage(clean, all, 7, 4);
    require(clean_report.passed, "本番専用の推論はリーク検査に合格する必要があります");
    require(clean_report.leaking_visibilities.empty(), "本番専用の推論に漏洩候補があってはいけません");
    require(clean_report.trials == 4 * 5, "各非本番クラスについて乱数化4回と消去1回の試行が必要です");

    /* 漏洩あり: 指定の可視性の値を出力に混ぜる。 */
    const auto leaky_on = [](const Visibility target) {
        return [target](const std::vector<TaggedField>& fields) {
            std::vector<double> output{0.0};
            for (const auto& field : fields) {
                if (field.visibility == target) {
                    for (const double v : field.values)
                        output[0] += v;
                }
            }
            return output;
        };
    };
    for (const Visibility visibility : {Visibility::train_privileged, Visibility::post_game_only,
                                        Visibility::teacher_internal, Visibility::target_only}) {
        const LeakageReport report = check_privilege_leakage(leaky_on(visibility), all, 11, 3);
        require(!report.passed, "漏洩を検出する必要があります: " + visibility_name(visibility));
        require(report.leaking_visibilities.size() == 1 &&
                    report.leaking_visibilities[0] == visibility_name(visibility),
                "漏洩した可視性クラス名を報告する必要があります");
    }
    expect_invalid("試行回数0を拒否する必要があります", [&] { check_privilege_leakage(clean, all, 7, 0); });
}

/* {"責務": "test_export: 本番専用データセットが非本番要素を含まず、来歴を保つことを検査する", "処理": ["1: 非本番要素を含む局面を書き出す", "2: 除外件数と入力の形と来歴を確認する"], "引数": {}, "戻り値": {}, "エラー": "期待と違えば runtime_error"} */
void test_export() {
    PrivilegedSample sample;
    sample.fields = deploy_fields();
    sample.fields.push_back(privileged_field(Visibility::train_privileged, 1.0));
    sample.fields.push_back(privileged_field(Visibility::post_game_only, 2.0));
    sample.target = make_target({0.25, 0.75}, 0.5);
    sample.metadata.teacher_id = "teacher-a";
    sample.metadata.provenance = {"original:teacher-a"};

    const DeployDataset dataset = export_deploy_only({sample}, deploy_schema());
    require(dataset.records.size() == 1, "局面数が一致する必要があります");
    require(dataset.dropped_fields == 2, "非本番要素の除外件数は2である必要があります");
    require(dataset.records[0].input.fields().size() == 2, "本番入力は本番要素だけである必要があります");
    require(dataset.records[0].provenance.size() == 1 && dataset.records[0].provenance[0] == "original:teacher-a",
            "来歴を保つ必要があります");
    require(near(dataset.records[0].target.value, 0.5), "target の値を移す必要があります");

    PrivilegedSample wrong_order = sample;
    std::swap(wrong_order.fields[0], wrong_order.fields[1]);
    expect_invalid("スキーマと違う順序の本番要素を拒否する必要があります",
                   [&] { export_deploy_only({wrong_order}, deploy_schema()); });
}

/* {"責務": "test_distribution_math: エントロピー・KL・損失・不確かさの基本値を検査する", "処理": ["1: 一様分布と one-hot の正規化エントロピーを確認する", "2: KL の同一・相違・形不一致を確認する", "3: 蒸留損失と対局結果の損失が別々に働くことを確認する", "4: 信頼度の重みと不確かさの範囲を確認する"], "引数": {}, "戻り値": {}, "エラー": "期待と違えば runtime_error"} */
void test_distribution_math() {
    require(near(normalized_entropy({0.5, 0.5}), 1.0), "一様分布のエントロピーは1である必要があります");
    require(near(normalized_entropy({1.0, 0.0}), 0.0), "one-hot のエントロピーは0である必要があります");
    expect_invalid("合計が1でない分布を拒否する必要があります", [] { normalized_entropy({0.2, 0.2}); });

    require(near(policy_kl({0.5, 0.5}, {0.5, 0.5}), 0.0), "同一分布の KL は0である必要があります");
    require(policy_kl({0.9, 0.1}, {0.5, 0.5}) > 0.0, "異なる分布の KL は正である必要があります");
    expect_invalid("長さが違う分布の KL を拒否する必要があります", [] { policy_kl({1.0}, {0.5, 0.5}); });

    const TeacherTarget target = make_target({0.9, 0.1}, 0.5, 0.0);
    StudentOutput student;
    student.policy = {0.9, 0.1};
    student.value = 0.5;
    require(near(distillation_loss(target, student, 1.0, 1.0), 0.0),
            "同一の target と出力の損失は0である必要があります");
    student.value = 0.0;
    require(distillation_loss(target, student, 1.0, 1.0) > 0.0, "value の差は損失に入る必要があります");

    /* 対局結果の損失は教師 target の損失と独立に計算される。 */
    require(near(outcome_loss(0.0, student), 0.0),
            "対局結果と生徒 value が同じなら対局結果の損失は0である必要があります");
    require(near(outcome_loss(1.0, student), 1.0), "対局結果の損失は二乗誤差である必要があります");
    expect_invalid("対局結果の範囲外を拒否する必要があります", [&] { outcome_loss(1.5, student); });
    expect_invalid("対局結果の非有限値を拒否する必要があります", [&] { outcome_loss(std::nan(""), student); });

    TeacherTarget uncertain = target;
    uncertain.disagreement = 1.0;
    student.value = 0.0;
    require(near(confidence_weight(uncertain), 0.5), "不一致は信頼度の重みを割り引く必要があります");
    require(distillation_loss(uncertain, student, 1.0, 1.0) < distillation_loss(target, student, 1.0, 1.0),
            "不一致の大きい target は損失の重みが小さい必要があります");

    require(near(student_uncertainty({0.5, 0.5}, 0.0), 0.5), "一様分布で不一致0の不確かさは0.5である必要があります");
    require(near(student_uncertainty({1.0, 0.0}, 5.0), 0.5), "不一致は1で頭打ちにする必要があります");
    StudentOutput uncertain_output;
    uncertain_output.uncertainty = 0.7;
    require(should_consult_expert(uncertain_output, 0.5), "不確かさが閾値を超えたら委譲を推奨する必要があります");
    require(!should_consult_expert(uncertain_output, 0.8), "閾値以下なら委譲しない必要があります");
    expect_invalid("閾値の範囲外を拒否する必要があります", [&] { should_consult_expert(uncertain_output, 1.5); });
}

/* {"責務": "test_committee: 合議の重み・不一致・空入力を検査する", "処理": ["1: 同一の投票で不一致0になることを確認する", "2: 異なる投票で不一致が正になることを確認する", "3: 較正度0の投票が除外されることと空入力の拒否を確認する"], "引数": {}, "戻り値": {}, "エラー": "期待と違えば runtime_error"} */
void test_committee() {
    TeacherVote a{"t1", make_target({0.8, 0.2}, 0.4), 1.0, 1.0, 1.0, 100.0};
    TeacherVote b{"t2", make_target({0.8, 0.2}, 0.4), 1.0, 1.0, 1.0, 10.0};
    const TeacherTarget same = committee_target({a, b});
    require(near(same.disagreement, 0.0), "同一の投票の不一致は0である必要があります");
    require(near(same.soft_policy[0], 0.8), "同一の投票の policy は変わらない必要があります");

    TeacherVote c{"t3", make_target({0.2, 0.8}, -0.4), 1.0, 1.0, 1.0, 10.0};
    const TeacherTarget split = committee_target({a, c});
    require(split.disagreement > 0.0, "異なる投票は不一致として残す必要があります");
    require(near(split.soft_policy[0], 0.5), "同じ重みの投票は policy を平均する必要があります");

    TeacherVote zero_calibration{"t4", make_target({0.0, 1.0}, -1.0), 0.0, 1.0, 1.0, 10.0};
    const TeacherTarget excluded = committee_target({a, zero_calibration});
    require(near(excluded.soft_policy[0], 0.8), "較正度0の投票は重みを持たない必要があります");

    expect_invalid("空の合議を拒否する必要があります", [] { committee_target({}); });
    TeacherVote zero_all{"t5", make_target({0.5, 0.5}, 0.0), 0.0, 1.0, 1.0, 1.0};
    expect_invalid("重みの総和0を拒否する必要があります", [&] { committee_target({zero_all}); });
}

/* {"責務": "test_reanalysis_curriculum_belief: 対局終了後の再解析と来歴、curriculum、belief target を検査する", "処理": ["1: final_result のないサンプルの再解析を拒否する", "2: 再解析の来歴と元データの不変を確認する", "3: curriculum の難しさと上限の補間を確認する", "4: 整合しない標本の混入を拒否する"], "引数": {}, "戻り値": {}, "エラー": "期待と違えば runtime_error"} */
void test_reanalysis_curriculum_belief() {
    PrivilegedSample sample;
    sample.fields = deploy_fields();
    sample.target = make_target({0.5, 0.5}, 0.0);
    sample.metadata.teacher_id = "teacher-a";
    expect_invalid("final_result のない再解析を拒否する必要があります",
                   [&] { reanalyze_sample(sample, make_target({1.0, 0.0}, 1.0), "teacher-b", "v2"); });

    sample.fields.push_back(TaggedField{"final_result", Visibility::post_game_only, {1.0}});
    const PrivilegedSample relabeled = reanalyze_sample(sample, make_target({1.0, 0.0}, 1.0), "teacher-b", "v2");
    require(relabeled.metadata.provenance.size() == 2, "再解析の来歴は元と relabel の2件である必要があります");
    require(relabeled.metadata.provenance[0] == "original:teacher-a", "元の教師を来歴に残す必要があります");
    require(relabeled.metadata.provenance[1] == "relabel:teacher-b@v2", "relabel の教師と版を残す必要があります");
    require(near(sample.target.value, 0.0), "元のサンプルの target は変えてはいけません");

    const std::vector<TeacherTarget> targets = {make_target({1.0, 0.0}, 0.0), make_target({0.5, 0.5}, 0.0),
                                                make_target({0.5, 0.5}, 0.0, 1.0)};
    require(target_difficulty(targets[0]) == 0.0, "one-hot の難しさは0である必要があります");
    require(near(target_difficulty(targets[1]), 1.0), "一様な target の難しさは1である必要があります");
    const auto picked = select_curriculum_indices(targets, CurriculumStage{0, 1.0});
    require(picked.size() == 2 && picked[0] == 0 && picked[1] == 1,
            "上限以下の難しさの target だけを選ぶ必要があります");
    require(near(curriculum_limit(0, 4, 0.5, 2.5), 0.5), "段階0の上限は開始値である必要があります");
    require(near(curriculum_limit(2, 4, 0.5, 2.5), 1.5), "段階の上限は線形に補間する必要があります");
    expect_invalid("総段階数0を拒否する必要があります", [] { curriculum_limit(0, 0, 0.0, 1.0); });

    std::vector<HiddenStateSample> samples = {HiddenStateSample{make_target({1.0, 0.0}, 1.0), 1.0, true},
                                              HiddenStateSample{make_target({0.0, 1.0}, -1.0), 3.0, true}};
    const TeacherTarget belief = belief_target(samples);
    require(near(belief.soft_policy[0], 0.25) && near(belief.value, -0.5),
            "重みつき平均で belief を作る必要があります");
    samples.push_back(HiddenStateSample{make_target({1.0, 0.0}, 1.0), 1.0, false});
    expect_invalid("整合しない標本の混入を拒否する必要があります", [&] { belief_target(samples); });
}

/* {"責務": "test_ablation_gate_manifest_expert: 寄与表・合格判定・manifest・Expert I/F を検査する", "処理": ["1: 寄与と teacher-hour を確認する", "2: 合格判定の各理由を確認する", "3: manifest の分離と JSON を確認する", "4: Expert I/F が本番入力だけを受け取ることを確認する"], "引数": {}, "戻り値": {}, "エラー": "期待と違えば runtime_error"} */
void test_ablation_gate_manifest_expert() {
    const auto rows = privilege_ablation(
        1500.0, {AblationEntry{"deep_search", 1600.0, 2.0}, AblationEntry{"committee", 1550.0, 4.0}});
    require(rows.size() == 2 && near(rows[0].elo_gain, 100.0) && near(rows[0].gain_per_teacher_hour, 50.0),
            "寄与は Elo 増分と teacher-hour あたりの増分で表す必要があります");
    expect_invalid("計算時間0を拒否する必要があります",
                   [] { privilege_ablation(1500.0, {AblationEntry{"x", 1600.0, 0.0}}); });

    GateInput gate;
    gate.student_elo = 1520.0;
    gate.baseline_elo = 1500.0;
    gate.student_latency_ms = 10.0;
    gate.baseline_latency_ms = 10.0;
    gate.deploy_latency_budget_ms = 20.0;
    gate.min_elo_gain = 10.0;
    gate.leakage_passed = true;
    require(evaluate_strength_gate(gate).passed, "全条件を満たせば合格する必要があります");
    GateInput leaky = gate;
    leaky.leakage_passed = false;
    require(!evaluate_strength_gate(leaky).passed, "リーク検査が不合格なら不合格にする必要があります");
    GateInput slow = gate;
    slow.student_latency_ms = 30.0;
    require(!evaluate_strength_gate(slow).passed, "推論時間の超過は不合格にする必要があります");
    GateInput weak = gate;
    weak.student_elo = 1505.0;
    require(!evaluate_strength_gate(weak).passed, "Elo 増分の不足は不合格にする必要があります");

    const OfficialAiManifest manifest = yuna_manifest();
    require(manifest.official_id == "yuna" && manifest.issue == 316,
            "ユナの manifest は ID と Issue を持つ必要があります");
    const std::string json = manifest_to_json(manifest);
    require(json.find("\"official_id\":\"yuna\"") != std::string::npos, "JSON に公式 ID を含める必要があります");
    require(json.find("\"issue\":316") != std::string::npos, "JSON に Issue 番号を含める必要があります");
    OfficialAiManifest confused = manifest;
    confused.technique_ids.push_back("yuna");
    expect_invalid("公式 ID と Technique ID の混同を拒否する必要があります", [&] { validate_manifest(confused); });

    const StudentFixture student;
    const DeployInput input = bind_deploy_input(deploy_schema(), deploy_fields());
    const MerrySlimeFixture expert;
    const ExpertAdvice advice = expert.advise(input);
    require(advice.expert_id == "merry_slime" && advice.confidence > 0.0, "Expert I/F は助言を返す必要があります");
    require(student.infer(input).value > 0.0, "Student の推論は本番入力から値を返す必要があります");
}

} /* 無名 namespace の終わり */

/* {"責務": "main: 全検査を実行し、失敗があれば終了コード1を返す", "処理": ["1: 各検査を順に実行する", "2: 例外なら失敗を表示して1を返す", "3: 成功なら検査数を表示して0を返す"], "引数": {}, "戻り値": {"exit_code": "成功なら0"}} */
int main() {
    try {
        test_firewall();
        test_schema_mismatch();
        test_leakage_ci();
        test_export();
        test_distribution_math();
        test_committee();
        test_reanalysis_curriculum_belief();
        test_ablation_gate_manifest_expert();
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_yuna_privilege_test passed " << g_passed << " checks\n";
    return 0;
}
