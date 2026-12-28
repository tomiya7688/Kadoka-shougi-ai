#include "kadoka/game_discovery/discovery_benchmark.hpp"

#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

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
  "責務": {"ToyEnvironment": "指定した1つの行動だけが合法な試験用の小さな環境。指定回数の合法手で勝って終局する"},
  "フィールド": {"level": "知識段階", "actions": "行動語彙", "legal": "唯一の合法手", "remaining": "終局までの合法手の数"}
} */
class ToyEnvironment final : public gd::IDiscoveryEnvironment {
  public:
    /* {"責務": {"ToyEnvironment": "条件を受け取る"}, "処理": ["保存する"], "引数": {"level": "段階", "actions": "語彙", "legal": "合法手", "length": "合法手の数"}, "戻り値": {}} */
    ToyEnvironment(gd::RuleKnowledgeLevel level, std::vector<std::string> actions, std::string legal, int length)
        : level_(level), actions_(std::move(actions)), legal_(std::move(legal)), remaining_(length) {}

    /* {"責務": {"knowledge_level": "段階を返す"}, "処理": ["返す"], "引数": {}, "戻り値": {"level": "段階"}} */
    gd::RuleKnowledgeLevel knowledge_level() const override {
        return level_;
    }

    /* {"責務": {"observe": "観測を返す"}, "処理": ["R0の時だけ合法手を付ける"], "引数": {}, "戻り値": {"observation": "観測"}} */
    gd::DiscoveryObservation observe() const override {
        gd::DiscoveryObservation observation{"s", actions_, std::nullopt};
        if (level_ == gd::RuleKnowledgeLevel::R0)
            observation.legal_actions = std::vector<std::string>{legal_};
        return observation;
    }

    /* {"責務": {"step": "行動を適用する"}, "処理": ["合法手だけ残り回数を減らし、0で勝ちにする"], "引数": {"action": "行動"}, "戻り値": {"feedback": "応答"}} */
    gd::ActionFeedback step(const std::string& action) override {
        if (action != legal_)
            return {false, 0.0, false};
        const bool finished = --remaining_ == 0;
        return {true, finished ? 1.0 : 0.0, finished};
    }

  private:
    gd::RuleKnowledgeLevel level_;
    std::vector<std::string> actions_;
    std::string legal_;
    int remaining_;
};

/* {
  "責務": {"FlatStrategy": "全行動を同じ価値とし、学習の呼び出し回数を数える試験用の戦略"},
  "フィールド": {"learned": "学習の回数"}
} */
class FlatStrategy final : public gd::IStrategy {
  public:
    int learned = 0;

    /* {"責務": {"win_value": "常に0を返す"}, "処理": ["0を返す"], "引数": {}, "戻り値": {"value": "0"}} */
    double win_value(const std::string&, const std::string&) const override {
        return 0.0;
    }

    /* {"責務": {"learn": "回数を数える"}, "処理": ["1増やす"], "引数": {}, "戻り値": {}} */
    void learn(const std::string&, const std::string&, double, bool) override {
        ++learned;
    }
};

/* {
  "責務": {"test_cross_game_loop": "語彙の違う2つの環境を同じ枠で実行し、規則と戦略の分離と対照の検査を確かめる"},
  "処理": ["1: R0対照とR1を実行する", "2: 違法数・学習回数・節目・適合率を確かめる", "3: 対照の欠落を検出する"],
  "引数": [],
  "戻り値": []
} */
void test_cross_game_loop() {
    std::vector<gd::BenchmarkRow> rows;
    const std::vector<std::pair<std::string, std::vector<std::string>>> games = {{"toy_a", {"x", "y", "z"}},
                                                                                 {"toy_b", {"left", "right"}}};
    for (const auto& [game, actions] : games) {
        for (const auto level : {gd::RuleKnowledgeLevel::R0, gd::RuleKnowledgeLevel::R1}) {
            ToyEnvironment environment(level, actions, actions.back(), 3);
            gd::TabularRuleModel rules;
            FlatStrategy strategy;
            gd::DiscoveryCostLedger ledger;
            const auto result =
                gd::run_episode(environment, rules, strategy,
                                {gd::DiscoveryMode::Training, gd::EvaluationPhase::OnlineDiscovery, 20, "v1"}, ledger);
            check(result.terminal && !result.stuck && result.total_reward == 1.0, "終局して勝つこと");
            check(strategy.learned == 3, "戦略は合法な行動からだけ学ぶこと");
            const bool hidden = level == gd::RuleKnowledgeLevel::R1;
            check(result.illegal_attempts == (hidden ? actions.size() - 1 : 0), "違法な提案は隠した時だけ起きること");
            check(result.records.size() == result.interactions, "失敗も含めて全件を記録すること");
            rows.push_back(gd::make_benchmark_row("table", game, level, gd::LearnerOrigin::Scratch, result, ledger));
            check(rows.back().first_win_interactions == result.interactions, "初勝利の節目を写すこと");
            check(rows.back().legality.precision.has_value() == hidden, "R0では適合率を持たないこと");
        }
    }
    check(gd::missing_full_rules_controls(rows).empty(), "対照が揃っていること");
    rows.erase(rows.begin());
    check(gd::missing_full_rules_controls(rows) == std::vector<std::string>{"table/toy_a"}, "対照の欠落を検出すること");
}

/* {
  "責務": {"test_variant_change": "合法手が変わる変種で、凍結した知識と更新する知識の違いを確かめる"},
  "処理": ["1: 旧ルールを学ぶ", "2: Frozenでは固執して候補が尽きるまで違法を出し、学習しないことを確かめる", "3: 更新ありでは再発見することを確かめる"],
  "引数": [],
  "戻り値": []
} */
void test_variant_change() {
    gd::TabularRuleModel rules;
    FlatStrategy strategy;
    gd::DiscoveryCostLedger ledger;
    const gd::EpisodeOptions training{gd::DiscoveryMode::Tournament, gd::EvaluationPhase::OnlineDiscovery, 30, "v1"};
    ToyEnvironment before(gd::RuleKnowledgeLevel::R1, {"a", "b"}, "a", 10);
    check(gd::run_episode(before, rules, strategy, training, ledger).terminal, "旧ルールで終局すること");

    const double probability = rules.predict("s", "a").legal_probability;
    gd::EpisodeOptions frozen = training;
    frozen.phase = gd::EvaluationPhase::Frozen;
    ToyEnvironment changed(gd::RuleKnowledgeLevel::R1, {"a", "b"}, "b", 1);
    const int learned = strategy.learned;
    const auto held = gd::run_episode(changed, rules, strategy, frozen, ledger);
    check(held.illegal_attempts == 1 && held.records.front().contradiction, "古い知識の予測が外れること");
    check(rules.predict("s", "a").legal_probability == probability && strategy.learned == learned,
          "Frozenでは何も更新しないこと");

    ToyEnvironment relearn(gd::RuleKnowledgeLevel::R1, {"a", "b"}, "b", 30);
    const auto result = gd::run_episode(relearn, rules, strategy, training, ledger);
    std::vector<double> accuracy;
    for (const auto& record : result.records)
        accuracy.push_back(record.contradiction ? 0.0 : 1.0);
    check(gd::interactions_to_recover(accuracy).has_value(), "回復までの相互作用数が求まること");
    check(rules.predict("s", "a").legal_probability < probability, "古いルールの確率が下がること");
}

/* {
  "責務": {"test_invalid_contract": "契約違反の入力を拒否することを確かめる"},
  "処理": ["1: 上限0と版の欠落を拒否する"],
  "引数": [],
  "戻り値": []
} */
void test_invalid_contract() {
    for (const auto& options : {gd::EpisodeOptions{gd::DiscoveryMode::Training, gd::EvaluationPhase::Frozen, 0, "v1"},
                                gd::EpisodeOptions{gd::DiscoveryMode::Training, gd::EvaluationPhase::Frozen, 1, ""}}) {
        ToyEnvironment environment(gd::RuleKnowledgeLevel::R1, {"a"}, "a", 1);
        gd::TabularRuleModel rules;
        FlatStrategy strategy;
        gd::DiscoveryCostLedger ledger;
        bool rejected = false;
        try {
            (void)gd::run_episode(environment, rules, strategy, options, ledger);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "不正な実行条件を拒否すること");
    }
}

/* {
  "責務": {"main": "エピソードと比較枠の試験を実行する"},
  "処理": ["1: 各試験を呼ぶ", "2: 失敗なら終了コード1"],
  "引数": [],
  "戻り値": {"code": "成功は0"}
} */
int main() {
    try {
        test_cross_game_loop();
        test_variant_change();
        test_invalid_contract();
    } catch (const std::exception& error) {
        std::cerr << "game_discovery_episode_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "game_discovery_episode_test passed\n";
    return 0;
}
