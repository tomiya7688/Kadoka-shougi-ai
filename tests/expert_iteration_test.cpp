#include "kadoka/expert_iteration/expert_iteration.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::expert_iteration;

/*
{
  "責務": {
    "check": "条件がfalseならテストを失敗させる"
  },
  "処理": [
    "1: 条件を確認する",
    "2: falseなら失敗理由を例外で通知する"
  ],
  "引数": {
    "condition": "検証条件",
    "message": "失敗理由"
  },
  "戻り値": [
    ""
  ]
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "near": "2つの実数が許容差内で等しいかを判定する"
  },
  "処理": [
    "1: 差の絶対値を求める",
    "2: 許容差以下なら真を返す"
  ],
  "引数": {
    "a": "比較する値",
    "b": "比較する値",
    "tolerance": "許容差"
  },
  "戻り値": [
    "許容差内なら真"
  ]
}
*/
bool near(const double a, const double b, const double tolerance = 1e-9) {
    return std::abs(a - b) <= tolerance;
}

/*
{
  "責務": {
    "make_target": "テスト用の改善 target を作る（候補の訪問数から soft policy を作る）"
  },
  "処理": [
    "1: 候補手と訪問数から候補一覧を作る",
    "2: make_soft_policy で soft policy を作る",
    "3: 教師の出自と確信度を設定する"
  ],
  "引数": {
    "moves": "候補手",
    "visits": "訪問数",
    "nodes": "探索節点数",
    "teacher_id": "教師 id"
  },
  "戻り値": [
    "改善 target"
  ]
}
*/
ImprovedTarget make_target(const std::vector<std::string>& moves, const std::vector<double>& visits,
                           std::uint64_t nodes, const std::string& teacher_id) {
    ImprovedTarget target;
    for (std::size_t i = 0; i < moves.size(); ++i)
        target.candidates.push_back(CandidateVisit{moves[i], visits[i], 0.0});
    target.soft_policy = make_soft_policy(visits);
    target.confidence = 1.0;
    target.provenance.teacher_id = teacher_id;
    target.provenance.nodes = nodes;
    return target;
}

/*
{
  "責務": {
    "test_soft_policy": "soft policy が訪問数の比で正規化され、温度で鋭くなり、不正な入力を拒むことを検査する"
  }
}
*/
void test_soft_policy() {
    const auto p = make_soft_policy({3.0, 1.0});
    check(near(p[0], 0.75) && near(p[1], 0.25), "訪問数の比で正規化されていません");
    const auto sharp = make_soft_policy({3.0, 1.0}, 0.5);
    check(sharp[0] > p[0], "温度を下げると上位が鋭くなりません");
    check(make_soft_policy({}).empty(), "空の入力は空を返すべきです");
    bool threw = false;
    try {
        make_soft_policy({0.0, 0.0});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "全訪問数が0の入力を拒むべきです");
}

/*
{
  "責務": {
    "test_quality_gate": "教師の出力が truth として扱われず、浅い結果が低重みになり、forced 結果と矛盾する target が reject されることを検査する"
  }
}
*/
void test_quality_gate() {
    QualityThresholds thresholds;
    const std::set<std::string> no_clusters;

    const auto deep = make_target({"7g7f", "2g2f"}, {8.0, 2.0}, 5000, "alpha");
    const auto deep_result = evaluate_quality(deep, 0.9, thresholds, no_clusters);
    check(deep_result.accepted && near(deep_result.weight, 0.9), "深い結果の重みが校正値と一致しません");

    // 浅い結果は同じ校正値でも重みが下がる（#313 仮の shallow_weight）。
    const auto shallow = make_target({"7g7f", "2g2f"}, {8.0, 2.0}, 100, "alpha");
    const auto shallow_result = evaluate_quality(shallow, 0.9, thresholds, no_clusters);
    check(shallow_result.accepted && shallow_result.weight < deep_result.weight,
          "浅い教師結果が低重みになっていません");

    // forced 結果と最多訪問の手が違う target は reject する。
    auto forced = make_target({"7g7f", "2g2f"}, {8.0, 2.0}, 5000, "alpha");
    forced.forced_move = "2g2f";
    const auto forced_result = evaluate_quality(forced, 0.9, thresholds, no_clusters);
    check(!forced_result.accepted, "forced 結果と矛盾する target を reject していません");

    // 既知の失敗クラスタは別の教師への再照会を要求する。
    auto clustered = make_target({"7g7f", "2g2f"}, {8.0, 2.0}, 5000, "alpha");
    clustered.cluster = "fail-1";
    const auto clustered_result = evaluate_quality(clustered, 0.9, thresholds, std::set<std::string>{"fail-1"});
    check(clustered_result.accepted && clustered_result.requery_other_teacher,
          "既知の失敗クラスタで再照会が立っていません");

    // 不一致は採否に関係なく記録する。
    auto disputed = make_target({"7g7f"}, {1.0}, 5000, "alpha");
    disputed.disagreement = 0.4;
    const auto disputed_result = evaluate_quality(disputed, 0.9, thresholds, no_clusters);
    check(near(disputed_result.recorded_disagreement, 0.4), "教師の不一致が記録されていません");
}

/*
{
  "責務": {
    "test_router_and_sampler": "Teacher Router が費用上限と適用可否を守り、Active サンプリングが優先度の高い順に予算件数だけ選ぶことを検査する"
  }
}
*/
void test_router_and_sampler() {
    std::vector<TeacherProfile> teachers = {
        {"expensive", 0.9, 10.0, 0.0, true},
        {"cheap", 0.6, 1.0, 0.0, true},
        {"inapplicable", 1.0, 0.1, 0.0, false},
    };
    RouteSignals signals;
    signals.student_confidence = 0.2;
    signals.disagreement = 0.5;
    const auto picked = route_teacher(teachers, signals, 100.0);
    check(picked && *picked == 1, "費用あたりの利得が最大の教師を選んでいません");
    check(route_teacher(teachers, signals, 0.5) == std::nullopt, "費用上限を超える教師を選んでいます");

    const std::vector<SampleSignals> samples = {
        {"confident", 0.95, 0.0, 0.0, false, false},
        {"confused", 0.1, 0.9, 0.2, false, false},
        {"unseen", 0.9, 0.0, 0.0, true, false},
    };
    const auto chosen = select_active_positions(samples, 2);
    check(chosen.size() == 2 && chosen[0] == 1, "優先度の高い局面を先頭にしていません");
    check(select_active_positions(samples, 10).size() == 3, "予算が局面数を超えても全件を返すべきです");
}

/*
{
  "責務": {
    "test_student_learns": "線形 Student が soft target への学習で損失を下げ、次元違いを拒むことを検査する"
  }
}
*/
void test_student_learns() {
    LinearPolicyValueStudent student(2, 1);
    const std::vector<std::vector<double>> features = {{1.0, 0.0}, {0.0, 1.0}};
    StudentExample example{features, {1.0}, {0.9, 0.1}, 0.5, 1.0};
    const std::vector<StudentExample> examples = {example};

    const double first = student.train_epoch(examples, 0.5);
    double last = first;
    for (int i = 0; i < 50; ++i)
        last = student.train_epoch(examples, 0.5);
    check(last < first, "学習で損失が下がっていません");
    const auto p = student.policy(features);
    check(p[0] > p[1], "soft target の上位候補へ方策が寄っていません");

    // checkpoint の往復で重みと方策が一致する。
    LinearPolicyValueStudent restored(2, 1);
    restored.load_weights(student.weights_text());
    const auto q = restored.policy(features);
    check(near(p[0], q[0], 1e-12), "重みの往復で方策が変わりました");

    bool threw = false;
    try {
        student.policy({{1.0, 0.0, 0.0}});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "候補特徴量の次元違いを拒むべきです");
}

/*
{
  "責務": {
    "test_promotion_and_rollback": "新世代が旧世代に弱ければ rollback され現行が変わらず、強ければ昇格することを検査する。失敗世代も記録に残る"
  }
}
*/
void test_promotion_and_rollback() {
    QualityThresholds thresholds;
    GenerationStore store;
    GenerationRecord first;
    const auto g1 = store.add_candidate(first);
    const auto d1 = store.apply_decision(g1, EvaluationSummary{0.6, 0.6, 0.0, 1500.0}, thresholds);
    check(d1.promoted && store.current() == g1, "初世代が昇格していません");

    GenerationRecord weak;
    const auto g2 = store.add_candidate(weak);
    const auto d2 = store.apply_decision(g2, EvaluationSummary{0.40, 0.6, 0.0, 1480.0}, thresholds);
    check(!d2.promoted, "旧世代に弱い新世代が昇格しています");
    check(store.current() == g1, "rollback で現行が変わりました");
    check(store.records()[1].status == GenerationStatus::RolledBack, "rollback の状態が記録されていません");

    GenerationRecord strong;
    const auto g3 = store.add_candidate(strong);
    check(store.records()[2].parent == g1, "親が現行世代になっていません");
    const auto d3 = store.apply_decision(g3, EvaluationSummary{0.62, 0.55, 0.01, 1560.0}, thresholds);
    check(d3.promoted && store.current() == g3, "強い新世代が昇格していません");
}

/*
{
  "責務": {
    "test_checkpoint_resume": "世代の一覧と現行 id が serialize と parse で復元され、壊れた入力を拒むことを検査する"
  }
}
*/
void test_checkpoint_resume() {
    QualityThresholds thresholds;
    GenerationStore store;
    GenerationRecord record;
    record.student_checkpoint = "0.5 -0.25|0.125";
    record.teacher_set_version = "teachers-v1";
    record.dataset_snapshot = "snap-1";
    record.training_config = "lr=0.05";
    const auto id = store.add_candidate(record);
    store.apply_decision(id, EvaluationSummary{0.6, 0.6, 0.0, 1520.0}, thresholds);

    const auto restored = GenerationStore::parse(store.serialize());
    check(restored.current() == id, "現行 id が復元されていません");
    check(restored.records().size() == 1, "世代数が復元されていません");
    check(restored.records()[0].student_checkpoint == "0.5 -0.25|0.125", "checkpoint が復元されていません");
    check(restored.records()[0].teacher_set_version == "teachers-v1" &&
              restored.records()[0].dataset_snapshot == "snap-1" && restored.records()[0].training_config == "lr=0.05",
          "教師の版・データの版・設定が記録されていません");

    bool threw = false;
    try {
        GenerationStore::parse("current\t9\n");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "存在しない現行 id を拒むべきです");
}

/*
{
  "責務": {
    "test_plateau_and_benchmark": "停滞の検出、対策の提示、同じ探索量の勝率、1 Elo あたりの計算量を検査する"
  }
}
*/
void test_plateau_and_benchmark() {
    QualityThresholds thresholds;
    const auto flat = detect_plateau({1500, 1502, 1499, 1501, 1500}, {0.5, 0.4, 0.3, 0.2, 0.1},
                                     {1.0, 0.8, 0.6, 0.4, 0.2}, thresholds);
    check(flat.rating_plateau && flat.plateau, "Rating の停滞を検出していません");
    check(!flat.suggested_actions.empty(), "停滞時の対策が提示されていません");

    const auto rising = detect_plateau({1500, 1550, 1600, 1650, 1700}, {0.5, 0.4, 0.3, 0.2, 0.1},
                                       {1.0, 0.8, 0.6, 0.4, 0.2}, thresholds);
    check(!rising.plateau, "上昇中の Rating を停滞とみなしています");

    check(near(same_compute_win_rate(6, 2, 2), 0.7), "同じ探索量の勝率が違います");
    check(!compute_per_elo(1000.0, 0.0).has_value(), "上がり幅0で計算量を返しています");
    check(near(*compute_per_elo(1000.0, 50.0), 20.0), "1 Elo あたりの計算量が違います");
}

/*
{
  "責務": {
    "test_thresholds_and_identity": "閾値テキストによる手動更新、未知キーの拒否、公式AIの識別、双方向 I/F の記述子を検査する"
  }
}
*/
void test_thresholds_and_identity() {
    const auto thresholds = parse_thresholds("promote_win_rate=0.6 ; 手動更新\n\nplateau_window = 3\n");
    check(near(thresholds.promote_win_rate, 0.6), "手動更新した閾値が反映されていません");
    check(thresholds.plateau_window == 3, "手動更新した窓幅が反映されていません");
    check(near(thresholds.min_weight, QualityThresholds{}.min_weight), "書かれていない閾値が既定値から変わりました");

    bool threw = false;
    try {
        parse_thresholds("unknown_key=1\n");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "未知の閾値キーを拒むべきです");

    check(official_identity().name == "だから僕は将棋をやめた", "公式AI の名前が違います");
    const auto ports = merlin_bidirectional_ports(7);
    check(ports.size() == 2 && ports[0].direction == "merlin_to_student" && ports[1].direction == "student_to_merlin" &&
              ports[1].generation_id == 7,
          "賢者メリースライムとの双方向 I/F が揃っていません");
}

/*
{
  "責務": {
    "test_run_generation": "1世代の反復（Active 選択、Teacher Router、Quality Gate、蒸留、評価、昇格判定、記録）が一通り動き、弱い世代では親の重みが残ることを検査する"
  }
}
*/
void test_run_generation() {
    QualityThresholds thresholds;
    thresholds.min_weight = 0.01;

    ExpertIterationInput input;
    input.teachers = {
        {"deep", 0.9, 4.0, 0.0, true},
        {"fast", 0.5, 1.0, 0.0, true},
    };
    for (int i = 0; i < 3; ++i) {
        ExpertIterationPosition position;
        position.position_id = "p" + std::to_string(i);
        position.cluster = "";
        position.candidate_features = {{1.0, 0.0}, {0.0, 1.0}};
        position.state_features = {0.5};
        position.sample_signals.position_id = position.position_id;
        position.sample_signals.student_confidence = 0.3;
        position.sample_signals.disagreement = 0.2;
        input.positions.push_back(position);
    }
    input.teach = [](const ExpertIterationPosition& position, const TeacherProfile& teacher) {
        return make_target({"a", "b"}, {9.0, 1.0}, teacher.teacher_id == "deep" ? 5000 : 200, teacher.teacher_id);
    };
    input.position_budget = 2;
    input.route_budget = 10.0;
    input.epochs = 5;
    input.learning_rate = 0.2;
    input.training_config = "fixture";
    input.dataset_snapshot = "fixture-snap";
    input.teacher_set_version = "fixture-teachers";

    LinearPolicyValueStudent student(2, 1);
    const std::string parent_text = student.weights_text();
    GenerationStore store;

    // 評価が弱ければ昇格せず、親の重みが残る。
    input.evaluate = [](const LinearPolicyValueStudent&) { return EvaluationSummary{0.3, 0.3, 0.0, 1400.0}; };
    const auto rolled = run_generation(input, student, store, thresholds);
    check(store.records()[rolled - 1].status == GenerationStatus::RolledBack, "弱い世代が rollback されていません");
    check(student.weights_text() == parent_text, "rollback で親の重みが残っていません");
    check(!store.current().has_value(), "rollback で現行が変わりました");

    // 評価が強ければ昇格し、Student の重みが更新される。
    input.evaluate = [](const LinearPolicyValueStudent&) { return EvaluationSummary{0.7, 0.6, 0.0, 1600.0}; };
    const auto promoted = run_generation(input, student, store, thresholds);
    check(store.current() == promoted, "強い世代が昇格していません");
    check(student.weights_text() != parent_text, "昇格で Student が更新されていません");
    check(store.records()[promoted - 1].student_checkpoint == student.weights_text(),
          "記録した checkpoint と Student が一致しません");
}

/*
{
  "責務": { "test_replay_buffer": "リプレイバッファの出所ごとの上限、古い件の削除、出所間の均等サンプリング、上限 0 の拒否を検査する" },
  "処理": [
    "1: 出所 self の上限 2 に3件入れ、最も古い件が捨てられることを確認する",
    "2: 出所が偏っても、出所間で均等に件が選ばれることを確認する",
    "3: 件数が足りない時は全件を返すことを確認する",
    "4: 上限 0 が例外で拒否されることを確認する"
  ],
  "引数": {},
  "戻り値": [""]
}
*/
void test_replay_buffer() {
    ReplayBuffer buffer(2);
    buffer.add(ReplayEntry{"self", "a", 1, 1.0});
    buffer.add(ReplayEntry{"self", "b", 1, 1.0});
    buffer.add(ReplayEntry{"self", "c", 2, 1.0});
    check(buffer.size() == 2, "上限を超えた件が捨てられていません");
    check(buffer.entries()[0].position_id == "b" && buffer.entries()[1].position_id == "c",
          "最も古い件が捨てられていません");

    ReplayBuffer mixed(3);
    mixed.add(ReplayEntry{"old_generation", "o1", 1, 1.0});
    for (const char* id : {"s1", "s2", "s3", "s4"})
        mixed.add(ReplayEntry{"self", id, 2, 1.0});
    const auto two = balanced_source_sample(mixed.entries(), 2);
    check(two.size() == 2, "均等サンプリングの件数が違います");
    check(mixed.entries()[two[0]].source == "old_generation" && mixed.entries()[two[1]].source == "self",
          "出所間で均等に選ばれていません");
    check(mixed.entries()[two[1]].position_id == "s4", "同じ出所では新しい件から選ばれていません");
    check(balanced_source_sample(mixed.entries(), 100).size() == mixed.size(),
          "件数が足りない時に全件を返していません");

    bool rejected = false;
    try {
        ReplayBuffer zero(0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "上限 0 が拒否されていません");
}

} // namespace

int main() {
    try {
        test_soft_policy();
        test_quality_gate();
        test_router_and_sampler();
        test_student_learns();
        test_promotion_and_rollback();
        test_checkpoint_resume();
        test_plateau_and_benchmark();
        test_thresholds_and_identity();
        test_run_generation();
        test_replay_buffer();
    } catch (const std::exception& error) {
        std::cerr << "expert_iteration_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "expert_iteration_test passed\n";
    return 0;
}
