#include "kadoka/game_discovery/active_discovery.hpp"
#include "kadoka/game_discovery/discovery_dataset.hpp"
#include "kadoka/game_discovery/discovery_telemetry.hpp"
#include "kadoka/game_discovery/rule_hypothesis.hpp"
#include "kadoka/game_discovery/rule_knowledge.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>

namespace gd = kadoka::game_discovery;

/* {
  "責務": {"check": "条件がfalseならテストを失敗させる"},
  "処理": ["1: 失敗理由を例外で通知する"],
  "引数": {"condition": "検証条件", "message": "失敗理由"},
  "戻り値": []
} */
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {"near": "2つの実数が許容誤差内で等しいかを判定する"},
  "処理": ["1: 差の絶対値を求める", "2: 1e-9以下かを返す"],
  "引数": {"a": "比較する値", "b": "比較する値"},
  "戻り値": {"equal": "許容誤差内ならtrue"}
} */
bool near(const double a, const double b) {
    return std::abs(a - b) <= 1e-9;
}

/* {
  "責務": {"expect_throw": "関数がstd::exceptionを送出することを検証する"},
  "処理": ["1: 関数を呼ぶ", "2: 例外が出なければ失敗させる"],
  "引数": {"action": "検証する処理", "message": "失敗理由"},
  "戻り値": []
} */
template <typename Action> void expect_throw(Action action, const char* message) {
    try {
        action();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": {"test_rule_knowledge": "知識段階の累積と識別名の往復を検証する"},
  "処理": ["1: R0からR5の隠す項目数が累積することを確認する", "2: 識別名の往復と不正値の拒否を確認する"],
  "引数": [],
  "戻り値": []
} */
void test_rule_knowledge() {
    using gd::RuleKnowledgeLevel;
    const auto count = [](const gd::HiddenRuleItems& items) {
        return static_cast<int>(items.legality) + static_cast<int>(items.transition) +
               static_cast<int>(items.terminal_reward) + static_cast<int>(items.object_roles) +
               static_cast<int>(items.game_structure);
    };
    check(count(gd::hidden_rule_items(RuleKnowledgeLevel::R0)) == 0, "R0は何も隠さない");
    check(gd::hidden_rule_items(RuleKnowledgeLevel::R1).legality, "R1は合法性を隠す");
    check(!gd::hidden_rule_items(RuleKnowledgeLevel::R1).transition, "R1は遷移を隠さない");
    check(count(gd::hidden_rule_items(RuleKnowledgeLevel::R3)) == 3, "R3は3項目を隠す（累積）");
    check(count(gd::hidden_rule_items(RuleKnowledgeLevel::R5)) == 5, "R5は全項目を隠す");

    const RuleKnowledgeLevel levels[] = {RuleKnowledgeLevel::R0, RuleKnowledgeLevel::R1, RuleKnowledgeLevel::R2,
                                         RuleKnowledgeLevel::R3, RuleKnowledgeLevel::R4, RuleKnowledgeLevel::R5};
    for (const RuleKnowledgeLevel level : levels) {
        const std::string name(gd::to_string(level));
        check(gd::parse_rule_knowledge_level(name) == level, "識別名の往復が一致しない");
    }
    expect_throw([] { (void)gd::parse_rule_knowledge_level("r3"); }, "小文字は拒否する");
    expect_throw([] { (void)gd::parse_rule_knowledge_level("R6"); }, "R6は拒否する");
    check(!gd::allows_belief_update(gd::EvaluationPhase::Frozen), "Frozenは更新を禁止する");
    check(gd::allows_belief_update(gd::EvaluationPhase::OnlineDiscovery), "Onlineは更新を許可する");
}

/* {
  "責務": {"test_rule_belief": "Beta事後分布の状態遷移・食い違い記録・Frozen拒否を検証する"},
  "処理": ["1: 観測0件は未知とする", "2: 件数に応じて不確実から確定へ移ることを確認する", "3: 食い違いの計数と保存を確認する", "4: Frozenと不正設定を拒否する"],
  "引数": [],
  "戻り値": []
} */
void test_rule_belief() {
    using gd::EvaluationPhase;
    using gd::RuleStatus;
    gd::RuleBelief unknown;
    check(unknown.status() == RuleStatus::Unknown, "観測0件は未知");
    check(near(unknown.probability_legal(), 0.5), "一様事前分布の平均は0.5");

    // 合法を17回観測すると事後平均は18/19で、確定の幅0.05の外に届かない。
    gd::RuleBelief belief;
    for (int i = 0; i < 17; ++i)
        (void)belief.observe(true, true, EvaluationPhase::OnlineDiscovery);
    check(belief.status() == RuleStatus::Uncertain, "17件では不確実のまま");
    // 20回で事後平均21/22になり、確定の幅の内側に入る。
    for (int i = 0; i < 3; ++i)
        (void)belief.observe(true, true, EvaluationPhase::OnlineDiscovery);
    check(belief.status() == RuleStatus::Confirmed, "20件で確定");
    check(belief.contradiction_count() == 0, "一致だけなら食い違いは0");

    // 予測と違う観測は食い違いとして数える。
    gd::RuleBelief contested;
    check(contested.observe(false, true, EvaluationPhase::BetweenGameConsolidation), "予測と実際が違えば食い違い");
    check(!contested.observe(false, false, EvaluationPhase::OnlineDiscovery), "予測と実際が一致すれば食い違いではない");
    check(contested.contradiction_count() == 1 && contested.evidence_count() == 2,
          "食い違いと観測件数の計数が一致しない");

    expect_throw(
        [] {
            gd::RuleBelief frozen;
            (void)frozen.observe(true, true, EvaluationPhase::Frozen);
        },
        "Frozenでは更新を拒否する");
    expect_throw([] { gd::RuleBelief bad(gd::RuleBeliefConfig{0.0, 1.0, 10, 0.05}); }, "事前分布0は拒否する");
    expect_throw([] { gd::RuleBelief bad(gd::RuleBeliefConfig{1.0, 1.0, 10, 0.5}); }, "確定の幅0.5は拒否する");

    // 反例は捨てずに保存し、食い違いだけを抜き出せる。
    gd::CounterexampleStore store;
    store.add(gd::RuleObservation{"move", "s1", true, true, 1, 1});
    store.add(gd::RuleObservation{"move", "s2", true, false, 1, 2});
    check(store.records().size() == 2, "全観測を保存する");
    check(store.counterexamples().size() == 1, "食い違いだけを抜き出す");
    check(store.counterexamples().front().state_key == "s2", "反例の内容が保たれない");
}

/* {
  "責務": {"test_active_discovery": "行動スコア・規則の価値・回復指標の式と境界を検証する"},
  "処理": ["1: 学習と対局のβによるスコアを確認する", "2: 不正な危険度や情報利得を拒否する", "3: 規則の価値と費用0の拒否を確認する", "4: 回復までの相互作用数を確認する"],
  "引数": [],
  "戻り値": []
} */
void test_active_discovery() {
    using gd::DiscoveryMode;
    const gd::ActionValueInputs inputs{0.2, 1.0, 0.1, 0.05};
    check(near(gd::score_action(inputs, DiscoveryMode::Training), 0.55), "学習時のスコアの式が一致しない");
    check(near(gd::score_action(inputs, DiscoveryMode::Tournament), 0.05), "対局時は情報利得を見ない");
    expect_throw([] { (void)gd::score_action({0.0, 1.0, 1.5, 0.0}, DiscoveryMode::Training); },
                 "危険度が1を超えれば拒否する");
    expect_throw([] { (void)gd::score_action({0.0, -1.0, 0.0, 0.0}, DiscoveryMode::Training); },
                 "情報利得が負なら拒否する");
    expect_throw([] { (void)gd::score_action({std::nan(""), 0.0, 0.0, 0.0}, DiscoveryMode::Training); },
                 "NaNは拒否する");

    check(near(gd::rule_query_value({4.0, 1.0, 1.0}), 2.0), "規則の価値は戦略価値を費用で割る");
    expect_throw([] { (void)gd::rule_query_value({1.0, 0.0, 0.0}); }, "費用の和0は拒否する");

    const std::vector<gd::RuleQueryInputs> candidates = {{1.0, 1.0, 1.0}, {4.0, 1.0, 1.0}, {3.0, 0.0, 0.5}};
    const auto selected = gd::select_rule_to_query(candidates);
    check(selected.has_value() && *selected == 2, "規則の価値が最大の候補を選ぶ");
    const auto tied = gd::select_rule_to_query({{4.0, 1.0, 1.0}, {8.0, 2.0, 2.0}});
    check(tied.has_value() && *tied == 0, "同点なら先頭の候補を選ぶ");
    check(!gd::select_rule_to_query({}).has_value(), "候補が空なら空");
    expect_throw([] { (void)gd::select_rule_to_query({{1.0, 1.0, 1.0}, {1.0, 0.0, 0.0}}); },
                 "一つでも費用の和0の候補があれば拒否する");

    const std::vector<double> curve = {0.5, 0.8, 0.95, 0.99};
    const auto recovered = gd::interactions_to_recover(curve, 0.9);
    check(recovered.has_value() && *recovered == 3, "3回目の相互作用で回復する");
    check(!gd::interactions_to_recover({0.1, 0.2}).has_value(), "回復しなければ空");
    check(!gd::interactions_to_recover({}).has_value(), "空の系列は空");
    expect_throw([] { (void)gd::interactions_to_recover({1.2}); }, "正解率が1を超えれば拒否する");
    expect_throw([] { (void)gd::interactions_to_recover({0.5}, 0.0); }, "閾値0は拒否する");
}

/* {
  "責務": {"test_discovery_telemetry": "費用の計上・節目の初到達・失敗分類の一覧を検証する"},
  "処理": ["1: 相互作用と計算種別の合計と割合を確認する", "2: 節目は初到達だけを記録することを確認する", "3: 失敗分類が14件で識別名が重複しないことを確認する"],
  "引数": [],
  "戻り値": []
} */
void test_discovery_telemetry() {
    gd::DiscoveryCostLedger ledger;
    ledger.add_interaction(5);
    ledger.add_compute(gd::ComputeCategory::RuleDiscovery, 2.0);
    ledger.add_compute(gd::ComputeCategory::Search, 6.0);
    check(ledger.interactions() == 5, "相互作用数が一致しない");
    check(near(ledger.total_compute(), 8.0), "Total Computeが一致しない");
    check(near(ledger.rule_discovery_share(), 0.25), "Rule Discoveryの割合が一致しない");
    check(ledger.mark_milestone("first_legal_competence"), "初到達は記録される");
    check(!ledger.mark_milestone("first_legal_competence"), "2回目は記録しない");
    check(ledger.milestones().size() == 1 && ledger.milestones().front().interactions == 5,
          "節目の相互作用数が一致しない");
    expect_throw([&] { ledger.add_compute(gd::ComputeCategory::Search, -1.0); }, "負の計算量は拒否する");
    check(gd::DiscoveryCostLedger{}.rule_discovery_share() == 0.0, "合計0の割合は0");

    const auto& failures = gd::all_discovery_failures();
    check(failures.size() == 14, "失敗分類は14件");
    std::set<std::string> names;
    for (const gd::DiscoveryFailure failure : failures)
        names.insert(std::string(gd::to_string(failure)));
    check(names.size() == 14, "識別名が重複している");
    check(std::string(gd::to_string(failures.front())) == "RULE_HALLUCINATION", "先頭の識別名が一致しない");
    check(std::string(gd::to_string(failures.back())) == "VARIANT_ADAPTATION_FAILURE", "末尾の識別名が一致しない");
}

/* {
  "責務": {"main": "Game Discovery の純粋部分の検証を順に実行し、結果を返す"},
  "処理": ["1: 知識段階を検査する", "2: ルール信念を検査する", "3: 行動スコアと回復指標を検査する", "4: 費用と失敗分類を検査する"],
  "引数": {"argc": "引数の数（未使用）", "argv": "引数（未使用）"},
  "戻り値": {"exit_code": "全検査が通れば0"}
} */
/* {
  "責務": {"test_discovery_dataset": "DiscoveryRecord の検査と食い違い判定が仕様どおりかを検証する"},
  "処理": [
    "1: 正しいレコードが通ることを確認する",
    "2: 空の行動・空のモデル版・範囲外の確信度・負の情報利得・非有限の値を拒否することを確認する",
    "3: 食い違いは予測と feedback が両方あり値が異なる時だけ真になることを確認する"
  ],
  "引数": [],
  "戻り値": []
} */
void test_discovery_dataset() {
    gd::DiscoveryRecord record;
    record.observation = "obs-1";
    record.proposed_action = "move_a";
    record.predicted_legal = true;
    record.rule_hypothesis = "h1";
    record.confidence = 0.8;
    record.actual_legal = false;
    record.contradiction = gd::is_contradiction(record.predicted_legal, record.actual_legal);
    record.information_gain = 0.3;
    record.strategic_value = -0.1;
    record.model_version = "v1";
    gd::validate_record(record);
    check(record.contradiction, "予測と feedback が違えば食い違いになること");

    // 境界値の確認（確信度 0 と 1 は許す）。
    gd::DiscoveryRecord edge = record;
    edge.confidence = 0.0;
    gd::validate_record(edge);
    edge.confidence = 1.0;
    gd::validate_record(edge);

    gd::DiscoveryRecord bad = record;
    bad.proposed_action.clear();
    bool rejected = false;
    try {
        gd::validate_record(bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "空の提案行動を拒否すること");

    bad = record;
    bad.model_version.clear();
    rejected = false;
    try {
        gd::validate_record(bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "空のモデル版を拒否すること");

    const double invalid_confidences[] = {-0.01, 1.01, std::nan("")};
    for (const double value : invalid_confidences) {
        bad = record;
        bad.confidence = value;
        rejected = false;
        try {
            gd::validate_record(bad);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "範囲外の確信度を拒否すること");
    }

    bad = record;
    bad.information_gain = -1.0;
    rejected = false;
    try {
        gd::validate_record(bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "負の情報利得を拒否すること");

    bad = record;
    bad.strategic_value = std::numeric_limits<double>::infinity();
    rejected = false;
    try {
        gd::validate_record(bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "非有限の戦略価値を拒否すること");

    check(!gd::is_contradiction(std::nullopt, true), "予測が無ければ食い違いにならないこと");
    check(!gd::is_contradiction(true, std::nullopt), "feedback が無ければ食い違いにならないこと");
    check(!gd::is_contradiction(true, true), "同じ合法性なら食い違いにならないこと");
    check(gd::is_contradiction(false, true), "反対の合法性なら食い違いになること");
}

/* {
  "責務": {"test_rule_hypothesis_set": "競合する規則規則候補の登録、同時観測、最有力の選択、Frozenと不正入力の拒否を検証する"},
  "処理": ["1: 名前の検査と登録を確かめる", "2: 食い違いに応じた更新と最有力の選択を確かめる", "3: 不正な入力で状態が変わらないことを確かめる"],
  "引数": {},
  "戻り値": []
} */
void test_rule_hypothesis_set() {
    gd::RuleHypothesisSet set;
    check(!set.leading().has_value(), "規則候補が無ければ最有力は無いこと");
    check(set.add("legal_always") == 0, "最初の規則候補の添字は0であること");
    check(set.add("illegal_always") == 1, "次の規則候補の添字は1であること");
    check(set.size() == 2, "登録件数が一致すること");
    check(std::string(set.name(1)) == "illegal_always", "名前が登録順に読めること");
    expect_throw([&set] { set.add(""); }, "空の名前を拒否すること");
    expect_throw([&set] { set.add("legal_always"); }, "重複した名前を拒否すること");
    expect_throw([&set] { (void)set.belief(2); }, "範囲外の添字の信念を拒否すること");
    expect_throw([&set] { (void)set.name(2); }, "範囲外の添字の名前を拒否すること");

    // 観測が合法で、片方だけ予測が当たる場合。食い違いは違法と予測した規則候補に出る。
    const std::vector<bool> flags = set.observe(true, {true, false}, gd::EvaluationPhase::OnlineDiscovery);
    check(flags.size() == 2 && !flags[0] && flags[1], "予測が外れた規則候補だけ食い違いになること");
    check(set.belief(0).evidence_count() == 1 && set.belief(1).evidence_count() == 1, "両方に観測が加わること");
    check(set.belief(1).contradiction_count() == 1, "食い違いの件数が加わること");
    check(set.leading().value() == 0, "食い違いが少ない規則候補が最有力になること");

    // 件数の不一致と Frozen は、何も変えずに拒否する。
    expect_throw([&set] { set.observe(true, {true}, gd::EvaluationPhase::OnlineDiscovery); },
                 "予測の件数の不一致を拒否すること");
    expect_throw([&set] { set.observe(true, {true, true}, gd::EvaluationPhase::Frozen); },
                 "Frozen での更新を拒否すること");
    check(set.belief(0).evidence_count() == 1 && set.belief(1).evidence_count() == 1,
          "拒否された観測で件数が変わらないこと");

    // 同点は観測件数の多い規則候補、さらに同点は登録順で選ぶ。
    gd::RuleHypothesisSet tie;
    tie.add("first");
    tie.add("second");
    check(tie.leading().value() == 0, "同点なら登録順が先の規則候補を選ぶこと");
    tie.observe(false, {false, false}, gd::EvaluationPhase::BetweenGameConsolidation);
    tie.observe(true, {true, false}, gd::EvaluationPhase::BetweenGameConsolidation);
    check(tie.belief(0).contradiction_count() == 0 && tie.belief(1).contradiction_count() == 1,
          "食い違いの件数を規則候補ごとに数えること");
    check(tie.leading().value() == 0, "食い違いが少ない規則候補を選ぶこと");
}

int main(int, char**) {
    try {
        test_rule_knowledge();
        test_rule_belief();
        test_active_discovery();
        test_discovery_telemetry();
        test_discovery_dataset();
        test_rule_hypothesis_set();
    } catch (const std::exception& error) {
        std::cerr << "game_discovery_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "game_discovery_test passed\n";
    return 0;
}
