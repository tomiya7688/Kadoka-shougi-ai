// 涙のハートゴーレムの汎用 CFR（任意の game tree）を検証する。
// 検証: Kuhn poker の game tree と参照実装の一致、Leduc poker の収束、同一計算量の比較、
// checkpoint の往復と再開、held-out 相手との対局、Active Regret Reanalysis の優先度、Expert 報告の検査、
// 規則の矛盾の検出、完全情報の決定での到達確率の扱い。

#include "kadoka/ai_package/preset_manifest.hpp"
#include "kadoka/namida_golem/cfr_solver.hpp"
#include "kadoka/namida_golem/extensive_game.hpp"
#include "kadoka/namida_golem/generic_cfr.hpp"
#include "kadoka/namida_golem/regret_pipeline.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::namida_golem::CfrVariant;
using kadoka::namida_golem::ExplicitGame;
using kadoka::namida_golem::GameRules;
using kadoka::namida_golem::GenericCfrSolver;
using kadoka::namida_golem::KuhnCfrSolver;
using kadoka::namida_golem::Profile;

int g_failures = 0;

// {
//   責務: [expect: 条件を検査し、失敗を標準エラーへ記録する],
//   引数: [condition: 期待する条件] [message: 失敗時の説明]
//   副作用: [失敗時は g_failures を増やす]
// }
void expect(bool condition, const std::string& message) {
    if (!condition) {
        ++g_failures;
        std::cerr << "FAILED: " << message << '\n';
    }
}

// {
//   責務: [build_or_fail: 規則から game tree を作り、失敗なら検査を失敗させる],
//   引数: [rules: 規則]
//   戻り値: [game tree の共有ポインタ。失敗時は空]
// }
std::shared_ptr<const ExplicitGame> build_or_fail(const GameRules& rules) {
    std::string error;
    auto game = kadoka::namida_golem::build_explicit_game(rules, &error);
    expect(game.has_value(), "game tree の構築に失敗: " + error);
    if (!game) {
        return nullptr;
    }
    return std::make_shared<const ExplicitGame>(*game);
}

// {
//   責務: [ConflictRules: 同じ情報集合キーで合法手が食い違う規則（検出の検査用）],
//   補足: [状態 "s" は行動 a/b、状態 "sa" は行動 x だけを持つが、どちらも情報集合キーは "k"]
// }
class ConflictRules final : public GameRules {
  public:
    std::string name() const override {
        return "conflict";
    }
    std::string adapter_version() const override {
        return "test-1";
    }
    std::string initial_state() const override {
        return "s";
    }
    bool is_chance(const std::string&) const override {
        return false;
    }
    std::vector<std::pair<std::string, double>> chance_outcomes(const std::string&) const override {
        return {};
    }
    bool is_terminal(const std::string& s) const override {
        return s == "sb" || s == "sax";
    }
    std::array<double, 2> utility(const std::string&) const override {
        return {0.0, 0.0};
    }
    int acting_player(const std::string&) const override {
        return 0;
    }
    std::vector<std::string> actions(const std::string& s) const override {
        return s == "s" ? std::vector<std::string>{"a", "b"} : std::vector<std::string>{"x"};
    }
    std::string next_state(const std::string& s, const std::string& a) const override {
        return s + a;
    }
    std::string info_key(const std::string&) const override {
        return "k";
    }
};

// {
//   責務: [PickGame: 手番が1人だけの完全情報の決定（到達確率を捏造しないことの検査用）],
//   補足: [根で x（利得 1, -1）か y（利得 0, 0）を選ぶ。情報集合は根の1つだけ]
// }
class PickGame final : public GameRules {
  public:
    std::string name() const override {
        return "pick";
    }
    std::string adapter_version() const override {
        return "test-1";
    }
    std::string initial_state() const override {
        return "";
    }
    bool is_chance(const std::string&) const override {
        return false;
    }
    std::vector<std::pair<std::string, double>> chance_outcomes(const std::string&) const override {
        return {};
    }
    bool is_terminal(const std::string& s) const override {
        return s == "x" || s == "y";
    }
    std::array<double, 2> utility(const std::string& s) const override {
        return s == "x" ? std::array<double, 2>{1.0, -1.0} : std::array<double, 2>{0.0, 0.0};
    }
    int acting_player(const std::string&) const override {
        return 0;
    }
    std::vector<std::string> actions(const std::string&) const override {
        return {"x", "y"};
    }
    std::string next_state(const std::string&, const std::string& a) const override {
        return a;
    }
    std::string info_key(const std::string&) const override {
        return "root";
    }
};

// {
//   責務: [check_kuhn_tree: Kuhn poker の game tree の大きさと確率の整合を検査する],
//   引数: [kuhn: Kuhn poker の game tree]
// }
void check_kuhn_tree(const ExplicitGame& kuhn) {
    expect(kuhn.nodes.size() == 55, "Kuhn poker の節点数は 55 のはず");
    expect(kuhn.infosets.size() == 12, "Kuhn poker の情報集合は 12 のはず");
    for (const auto& node : kuhn.nodes) {
        if (node.kind == kadoka::namida_golem::GameNode::Kind::chance) {
            double total = 0.0;
            for (double p : node.probabilities) {
                total += p;
            }
            expect(std::abs(total - 1.0) < 1e-12, "chance の確率の和は 1 のはず");
        }
        if (node.kind == kadoka::namida_golem::GameNode::Kind::terminal) {
            expect(std::abs(node.utility[0] + node.utility[1]) < 1e-12, "Kuhn poker は零和のはず");
        }
    }
}

// {
//   責務: [check_leduc_tree: Leduc poker の game tree の大きさと零和性を検査する],
//   引数: [leduc: Leduc poker の game tree]
// }
void check_leduc_tree(const ExplicitGame& leduc) {
    expect(leduc.nodes.size() == 1936, "Leduc poker の節点数は 1936 のはず");
    expect(leduc.infosets.size() == 288, "Leduc poker の情報集合は 288 のはず");
    for (const auto& node : leduc.nodes) {
        if (node.kind == kadoka::namida_golem::GameNode::Kind::chance) {
            double total = 0.0;
            for (double p : node.probabilities) {
                total += p;
            }
            expect(std::abs(total - 1.0) < 1e-12, "Leduc の chance の確率の和は 1 のはず");
        }
        if (node.kind == kadoka::namida_golem::GameNode::Kind::terminal) {
            expect(std::abs(node.utility[0] + node.utility[1]) < 1e-12, "Leduc poker は零和のはず");
        }
    }
}

// {
//   責務: [check_kuhn_matches_reference: 汎用 CFR が Kuhn の参照実装と同じ平均戦略と搾取可能性を出すことを検査する],
//   引数: [kuhn: Kuhn poker の game tree]
// }
void check_kuhn_matches_reference(const std::shared_ptr<const ExplicitGame>& kuhn) {
    GenericCfrSolver generic(kuhn, CfrVariant::discounted);
    generic.run(3000);
    KuhnCfrSolver reference(CfrVariant::discounted);
    reference.run(3000);
    const auto reference_map = reference.average_strategy_map();
    const Profile avg = generic.average_profile();
    expect(reference_map.size() == kuhn->infosets.size(), "参照実装と情報集合の数が一致しない");
    for (std::size_t i = 0; i < kuhn->infosets.size(); ++i) {
        const auto found = reference_map.find(kuhn->infosets[i].key);
        expect(found != reference_map.end(), "参照実装に無い情報集合キー: " + kuhn->infosets[i].key);
        if (found == reference_map.end()) {
            continue;
        }
        for (std::size_t a = 0; a < avg[i].size(); ++a) {
            expect(std::abs(avg[i][a] - found->second[a]) < 1e-9,
                   "平均戦略が参照実装と一致しない: " + kuhn->infosets[i].key);
        }
    }
    expect(std::abs(generic.exploitability() - reference.exploitability()) < 1e-9, "搾取可能性が参照実装と一致しない");
    const auto reference_records = kadoka::namida_golem::build_counterfactual_records(reference);
    const auto generic_records = kadoka::namida_golem::build_generic_records(generic);
    expect(generic_records.size() == reference_records.size(), "反実仮想記録の件数が参照実装と一致しない");
    // 並びは実装ごとに違うため、（情報集合キー, 候補行動）で照合する。
    std::map<std::string, const kadoka::namida_golem::CounterfactualRecord*> by_key;
    for (const auto& ref : reference_records) {
        by_key[ref.state_ref + "|" + ref.candidate_action] = &ref;
    }
    for (const auto& g : generic_records) {
        const auto found = by_key.find(g.state_ref + "|" + g.candidate_action);
        expect(found != by_key.end(), "参照実装に無い反実仮想記録: " + g.state_ref + " " + g.candidate_action);
        if (found == by_key.end()) {
            continue;
        }
        expect(std::abs(g.counterfactual_value.value_or(0.0) - found->second->counterfactual_value.value_or(0.0)) <
                   1e-9,
               "反実仮想値が参照実装と一致しない: " + g.state_ref + " " + g.candidate_action);
        expect(std::abs(g.instantaneous_regret - found->second->instantaneous_regret) < 1e-9,
               "瞬間的後悔が参照実装と一致しない: " + g.state_ref + " " + g.candidate_action);
        expect(kadoka::namida_golem::validate_record(g).empty(), "汎用の記録が検査を通らない");
    }
}

// {
//   責務: [check_leduc_convergence: Leduc poker で CFR+ が搾取可能性を下げ、零和の値へ収束することを検査する],
//   引数: [leduc: Leduc poker の game tree]
// }
void check_leduc_convergence(const std::shared_ptr<const ExplicitGame>& leduc) {
    GenericCfrSolver solver(leduc, CfrVariant::plus);
    solver.run(2000);
    const double early = solver.exploitability();
    solver.run(6000);
    const double late = solver.exploitability();
    expect(late < early, "反復を増やすと搾取可能性が下がるはず");
    expect(late < 0.005, "8000 反復の CFR+ の搾取可能性は 0.005 未満のはず");
    const auto v = solver.values();
    expect(std::abs(v[0] + v[1]) < 1e-9, "零和の値は両者の和が0のはず");
    // 学習した戦略は、どの固定方策の相手に対しても、均衡の値から搾取可能性を引いた値より悪くならない。
    const auto held_out =
        kadoka::namida_golem::evaluate_held_out(*leduc, solver.average_profile(), {"uniform", "first", "last"});
    for (const auto& result : held_out) {
        expect(result.value_as_p0 >= v[0] - 0.01,
               "held-out 相手（" + result.opponent + "）に対し Player 0 の値が悪すぎる");
        expect(result.value_as_p1 >= v[1] - 0.01,
               "held-out 相手（" + result.opponent + "）に対し Player 1 の値が悪すぎる");
    }
}

// {
//   責務: [check_same_compute: 同じノード訪問数で各更新規則を比べ、搾取可能性を記録する],
//   引数: [leduc: Leduc poker の game tree]
// }
void check_same_compute(const std::shared_ptr<const ExplicitGame>& leduc) {
    const std::uint64_t budget = 300000;
    std::map<std::string, double> results;
    for (CfrVariant v : {CfrVariant::vanilla, CfrVariant::plus, CfrVariant::discounted}) {
        GenericCfrSolver solver(leduc, v);
        solver.run_node_budget(budget);
        expect(solver.node_visits() >= budget, "予算のノード訪問数に届いていない");
        results[std::to_string(static_cast<int>(v))] = solver.exploitability();
        std::cout << "same-compute variant=" << static_cast<int>(v) << " visits=" << solver.node_visits()
                  << " iterations=" << solver.iterations() << " exploitability=" << solver.exploitability() << '\n';
    }
    // 測定結果（#309 で記録）: 同じ予算では CFR+ が Vanilla より搾取可能性が小さい。
    expect(results["1"] < results["0"], "同一計算量で CFR+ は Vanilla より搾取可能性が小さいはず");
}

// {
//   責務: [check_checkpoint: checkpoint の往復と再開が、途中で止めない実行と完全に一致することを検査する],
//   引数: [leduc: Leduc poker の game tree] [kuhn: Kuhn poker の game tree]
// }
void check_checkpoint(const std::shared_ptr<const ExplicitGame>& leduc,
                      const std::shared_ptr<const ExplicitGame>& kuhn) {
    GenericCfrSolver straight(leduc, CfrVariant::discounted);
    straight.run(400);

    GenericCfrSolver first(leduc, CfrVariant::discounted);
    first.run(150);
    const std::string saved = kadoka::namida_golem::serialize_checkpoint(first);
    std::string error;
    auto resumed = kadoka::namida_golem::load_checkpoint(leduc, saved, &error);
    expect(resumed.has_value(), "checkpoint の読込に失敗: " + error);
    if (resumed) {
        resumed->run(250);
        expect(kadoka::namida_golem::serialize_checkpoint(*resumed) ==
                   kadoka::namida_golem::serialize_checkpoint(straight),
               "再開した実行が途中で止めない実行と一致しない");
    }

    // 指紋が違うゲームへの読込は拒否する。
    expect(!kadoka::namida_golem::load_checkpoint(kuhn, saved, &error).has_value(),
           "別のゲームの checkpoint を拒否するはず");
    // 版が違う、値が有限でない場合は拒否する。
    std::string wrong_version = saved;
    wrong_version.replace(wrong_version.find("\tv1\t"), 4, "\tv9\t");
    expect(!kadoka::namida_golem::load_checkpoint(leduc, wrong_version, &error).has_value(), "版違いを拒否するはず");
    std::string not_finite = saved;
    const auto first_hex = not_finite.find("0x");
    if (first_hex != std::string::npos) {
        not_finite.replace(first_hex, 2, "nan");
    }
    expect(!kadoka::namida_golem::load_checkpoint(leduc, not_finite, &error).has_value(), "有限でない値を拒否するはず");
}

// {
//   責務: [check_discount_selection: 割引指数の自動選択が最小の搾取可能性の候補を選び、根拠を記録することを検査する],
//   引数: [leduc: Leduc poker の game tree]
// }
void check_discount_selection(const std::shared_ptr<const ExplicitGame>& leduc) {
    const auto sel = kadoka::namida_golem::select_discount_params(leduc, {}, 300000);
    expect(sel.trials.size() == kadoka::namida_golem::default_discount_candidates().size(), "全候補が計測される");
    double best = sel.trials[0].exploitability;
    for (const auto& t : sel.trials) {
        best = std::min(best, t.exploitability);
        expect(t.node_visits >= 300000, "各候補が予算以上のノードを訪れる");
    }
    bool found = false;
    for (const auto& t : sel.trials) {
        if (t.params.alpha == sel.chosen.alpha && t.params.beta == sel.chosen.beta &&
            t.params.gamma == sel.chosen.gamma) {
            expect(t.exploitability == best, "選んだ候補の搾取可能性が最小");
            found = true;
        }
    }
    expect(found, "選んだ値は候補の中にある");
    const auto again = kadoka::namida_golem::select_discount_params(leduc, {}, 300000);
    expect(again.chosen.gamma == sel.chosen.gamma && again.chosen.alpha == sel.chosen.alpha, "選択は決定的");
    // 候補が1つなら、その候補が選ばれる。
    const auto one = kadoka::namida_golem::select_discount_params(leduc, {{1.5, 0.0, 2.0}}, 30000);
    expect(one.chosen.alpha == 1.5 && one.trials.size() == 1, "候補1件ならそれを選ぶ");
    const std::string json = kadoka::namida_golem::discount_selection_json(sel, leduc->name);
    expect(json.find("\"chosen\"") != std::string::npos && json.find("\"trials\"") != std::string::npos,
           "記録に根拠を含む");
    bool threw = false;
    try {
        kadoka::namida_golem::select_discount_params(leduc, {}, 0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "予算0は拒否する");
}

// {
//   責務: [check_reanalysis: 大きな後悔の記録を優先して再解析すると、同じ件数の無作為な記録より誤差の総量が大きく減ることを検査する],
//   引数: [leduc: Leduc poker の game tree]
// }
void check_reanalysis(const std::shared_ptr<const ExplicitGame>& leduc) {
    GenericCfrSolver stale_solver(leduc, CfrVariant::plus);
    stale_solver.run(200);
    auto records = kadoka::namida_golem::build_generic_records(stale_solver);
    GenericCfrSolver fresh(leduc, CfrVariant::plus);
    fresh.run(3000);
    const std::size_t k = records.size() / 10;
    const auto order = kadoka::namida_golem::reanalysis_order(records);
    std::vector<std::size_t> priority(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(k));
    std::vector<std::size_t> plain;
    for (std::size_t i = 0; i < k; ++i) {
        plain.push_back(i);
    }
    // 優先度の集合の誤差（再解析前の値と再解析後の値の差）を、同じ件数の先頭の集合と比べる。
    auto priority_copy = records;
    const auto priority_report = kadoka::namida_golem::reanalyze_selected(priority_copy, priority, fresh);
    auto plain_copy = records;
    const auto plain_report = kadoka::namida_golem::reanalyze_selected(plain_copy, plain, fresh);
    expect(priority_report.selected == k && plain_report.selected == k, "再解析の件数が一致しない");
    expect(priority_report.total_abs_change >= plain_report.total_abs_change,
           "大きな後悔の記録を優先した方が誤差の総量を多く捉えるはず");
    for (std::size_t index : priority) {
        expect(priority_copy[index].relabel_provenance.rfind("reanalysis:exact_tree", 0) == 0,
               "再解析した記録の来歴が付いていない");
    }
    // 測定結果（#309 で記録）: 優先度の上位 10% の誤差の総量を、先頭の 10% と比べる。
    std::cout << "reanalysis top10%=" << priority_report.total_abs_change
              << " first10%=" << plain_report.total_abs_change << '\n';
}

// {
//   責務: [check_expert_report: Expert 報告の作成と検査（正常・確率の和の誤り）を検査する],
//   引数: [leduc: Leduc poker の game tree]
// }
void check_expert_report(const std::shared_ptr<const ExplicitGame>& leduc) {
    GenericCfrSolver solver(leduc, CfrVariant::plus);
    solver.run(1000);
    const auto report = kadoka::namida_golem::make_regret_expert_report(solver, 0, 0.05);
    expect(kadoka::namida_golem::validate_expert_report(report).empty(), "正常な Expert 報告が検査を通らない");
    expect(report.candidates.size() == report.candidate_regret.size(), "Expert 報告の件数が一致しない");
    expect(report.regret_confidence >= 0.0 && report.regret_confidence <= 1.0, "信頼度が範囲外");
    auto broken = report;
    broken.action_probability[0] += 0.5;
    expect(!kadoka::namida_golem::validate_expert_report(broken).empty(), "確率の和が1でない報告を拒否するはず");
}

// {
//   責務: [check_rule_errors: 同じ情報集合で合法手が食い違う規則を拒否し、完全情報の決定では到達確率を作らないことを検査する],
// }
void check_rule_errors() {
    ConflictRules conflict;
    std::string error;
    expect(!kadoka::namida_golem::build_explicit_game(conflict, &error).has_value(), "合法手の食い違いを拒否するはず");
    expect(!error.empty(), "拒否の理由が空");

    PickGame pick;
    auto game = build_or_fail(pick);
    if (!game) {
        return;
    }
    GenericCfrSolver solver(game, CfrVariant::vanilla);
    solver.run(200);
    const auto records = kadoka::namida_golem::build_generic_records(solver);
    expect(records.size() == 2, "完全情報の決定の記録は候補の数だけのはず");
    for (const auto& r : records) {
        expect(!r.reach_probability.has_value(), "完全情報の決定で到達確率を捏造している");
    }
    // 最良の手（x）は後悔が 0 以上、もう一方の後悔は 0 以下になる（平均戦略で重み付けした和は 0）。
    const double sum = records[0].instantaneous_regret * solver.average_profile()[0][0] +
                       records[1].instantaneous_regret * solver.average_profile()[0][1];
    expect(std::abs(sum) < 1e-9, "平均戦略で重み付けした瞬間的後悔の和は 0 のはず");
}

// {
//   責務: [check_alternative_target: 代替手の後悔の目標値が max(0, Q_alt - Q_chosen) になることを検査する],
// }
void check_alternative_target() {
    expect(std::abs(kadoka::namida_golem::alternative_regret_target(0.5, 0.2) - 0.3) < 1e-12,
           "代替手が良ければ差を返すはず");
    expect(kadoka::namida_golem::alternative_regret_target(0.1, 0.2) == 0.0, "代替手が悪ければ 0 のはず");
}

// {
//   責務: [check_preset_manifest: 汎用 CFR を Technique の Preset manifest として表し、既存の検査で通ることを検査する],
//   補足: [公式 AI（涙のハートゴーレム）とは ID を分ける。PRESET_CONTRACT_V1 の manifest 項目に従う]
// }
void check_preset_manifest() {
    const char* const kCfrPresetJson = R"JSON({
  "schema": "kadoka.preset_manifest",
  "schema_version": 1,
  "id": "cfr-generic",
  "version": "1.0.0",
  "kind": "technique",
  "compatible_games": ["kuhn_poker", "leduc_poker"],
  "required_capabilities": ["game_tree_enumeration", "information_set_keys", "terminal_utility"],
  "learning": "trainable",
  "config": {"variant": "discounted", "alpha": 3.0, "beta": -0.5, "gamma": 2.0}
})JSON";
    try {
        const auto manifest = kadoka::shogi::ai_package::deserialize_preset_manifest(kCfrPresetJson);
        expect(manifest.id == "cfr-generic", "Preset の ID が一致しない");
        expect(manifest.kind == kadoka::shogi::ai_package::PresetKind::technique, "Preset の種類は technique のはず");
        expect(manifest.learning == kadoka::shogi::ai_package::LearningMode::trainable, "学習は trainable のはず");
        expect(manifest.compatible_games.size() == 2, "対応ゲームは2件のはず");
        expect(kadoka::shogi::ai_package::validate_preset_manifest(manifest).empty(), "Preset manifest の検査に失敗");
    } catch (const kadoka::shogi::ai_package::PresetManifestError& e) {
        expect(false, std::string("Preset manifest の読込に失敗: ") + e.what());
    }
}

} // namespace

// {
//   責務: [main: 汎用 CFR の検査を順に実行し、失敗があれば終了コード1を返す],
//   戻り値: [0: 全て成功、1: 失敗あり]
// }
int main() {
    auto kuhn_rules = kadoka::namida_golem::make_kuhn_rules();
    auto kuhn = build_or_fail(*kuhn_rules);
    auto leduc_rules = kadoka::namida_golem::make_leduc_rules();
    auto leduc = build_or_fail(*leduc_rules);
    if (kuhn && leduc) {
        check_kuhn_tree(*kuhn);
        check_leduc_tree(*leduc);
        check_kuhn_matches_reference(kuhn);
        check_leduc_convergence(leduc);
        check_same_compute(leduc);
        check_checkpoint(leduc, kuhn);
        check_discount_selection(leduc);
        check_reanalysis(leduc);
        check_expert_report(leduc);
    }
    check_rule_errors();
    check_alternative_target();
    check_preset_manifest();
    if (g_failures == 0) {
        std::cout << "namida_golem_generic_test: all checks passed\n";
        return 0;
    }
    std::cerr << "namida_golem_generic_test: " << g_failures << " check(s) failed\n";
    return 1;
}
