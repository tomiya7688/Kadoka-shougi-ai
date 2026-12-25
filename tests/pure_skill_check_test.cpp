#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/skill_check/skill_check.hpp"
#include "kadoka/skill_check/skill_check_engine.hpp"

#include <cassert>
#include <chrono>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::skill_check;

namespace {

// {
//   責務: [same_move: Move に等値比較が無いため、全フィールドを比べる],
//   引数: [lhs: 比較する一方の手] [rhs: 比較するもう一方の手],
//   戻り値: [同じ手ならtrue]
// }
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

// {
//   責務: [is_legal: 手が Core の合法手の列に含まれるかを判定する],
//   引数: [position: 局面] [move: 判定する手],
//   戻り値: [合法ならtrue]
// }
bool is_legal(const Position& position, const Move& move) {
    for (const Move& candidate : generate_legal_moves(position)) {
        if (same_move(candidate, move)) {
            return true;
        }
    }
    return false;
}

// {
//   責務: [test_sheet: 判定テスト用に、既定の技能表の全技能を同じ値にした表を作る],
//   引数: [value: 技能値],
//   戻り値: [技能表]
// }
SkillSheet uniform_sheet(int value) {
    SkillSheet sheet;
    for (const std::string& id : generic_skill_ids()) {
        sheet.set(id, value);
    }
    return sheet;
}

// {
//   責務: [test_dice_roller_is_replayable: 同じ seed の DiceRoller が同じ出目列と履歴を返すことを検証する],
//   引数: なし,
//   戻り値: なし（失敗時は assert で止まる）
// }
void test_dice_roller_is_replayable() {
    DiceRoller first(42);
    DiceRoller second(42);
    std::vector<unsigned> first_values;
    std::vector<unsigned> second_values;
    for (int index = 0; index < 200; ++index) {
        first_values.push_back(first.roll(100));
        second_values.push_back(second.roll(100));
    }
    assert(first_values == second_values);
    assert(first.log().size() == 200);
    assert(first.log().size() == second.log().size());
    for (std::size_t index = 0; index < first.log().size(); ++index) {
        assert(first.log()[index].index == index);
        assert(first.log()[index].sides == 100);
        assert(first.log()[index].value == first_values[index]);
        assert(first.log()[index].value >= 1 && first.log()[index].value <= 100);
    }
    DiceRoller other(43);
    bool differs = false;
    for (int index = 0; index < 50; ++index) {
        differs = differs || other.roll(100) != first_values[static_cast<std::size_t>(index)];
    }
    assert(differs);

    bool thrown = false;
    try {
        first.roll(0);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);
}

// {
//   責務: [test_dice_expression: NdM+K 形式の解析と、式の合計が範囲内に収まることを検証する],
//   引数: なし,
//   戻り値: なし
// }
void test_dice_expression() {
    const DiceExpression expression = parse_dice_expression("2d6+1");
    assert(expression.count == 2 && expression.sides == 6 && expression.modifier == 1);
    const DiceExpression negative = parse_dice_expression("1d20-3");
    assert(negative.count == 1 && negative.sides == 20 && negative.modifier == -3);
    const DiceExpression pure = parse_dice_expression("d100");
    assert(pure.count == 1 && pure.sides == 100 && pure.modifier == 0);

    for (const char* text : {"0d6", "2d0", "abc", "2x6", "", "3d"}) {
        bool thrown = false;
        try {
            (void)parse_dice_expression(text);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        assert(thrown);
    }

    DiceRoller roller(7);
    for (int index = 0; index < 100; ++index) {
        const int total = roller.roll_expression(parse_dice_expression("2d6+1"));
        assert(total >= 3 && total <= 13);
    }
}

// {
//   責務: [test_skill_sheet: 技能値の設定・取得・範囲外の拒否・既定表を検証する],
//   引数: なし,
//   戻り値: なし
// }
void test_skill_sheet() {
    SkillSheet sheet = SkillSheet::make_default();
    assert(sheet.has("deep_read"));
    assert(sheet.get("deep_read") == 50);
    sheet.set("deep_read", 73);
    assert(sheet.get("deep_read") == 73);
    assert(!sheet.has("unknown_skill"));

    bool thrown = false;
    try {
        sheet.set("deep_read", 101);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);

    thrown = false;
    try {
        (void)sheet.get("unknown_skill");
    } catch (const std::out_of_range&) {
        thrown = true;
    }
    assert(thrown);
    assert(effective_target(95, 20) == 100);
    assert(effective_target(10, -40) == 0);
    assert(effective_target(50, 0) == 50);
}

// {
//   責務: [test_resolve_check_outcomes: 技能値と規則から、成功・致命・失敗・ファンブルの区分が決まることを検証する],
//   引数: なし,
//   戻り値: なし
// }
void test_resolve_check_outcomes() {
    // 目標値 0 は必ず失敗（出目は 1 以上）
    DiceRoller roller(1);
    CheckRules rules{};
    rules.fumble_enabled = false;
    for (int index = 0; index < 50; ++index) {
        const CheckResult check = resolve_check(roller, uniform_sheet(0), "deep_read", Difficulty::Extreme, rules);
        assert(check.target == 0);
        assert(check.outcome == CheckOutcome::Failure);
        assert(!check.succeeded());
    }

    // 目標値 100 かつ致命の閾値を 100 にすると、すべて致命になる
    rules.critical_max_roll = 100;
    for (int index = 0; index < 50; ++index) {
        const CheckResult check = resolve_check(roller, uniform_sheet(100), "deep_read", Difficulty::Easy, rules);
        assert(check.target == 100);
        assert(check.outcome == CheckOutcome::Critical);
        assert(check.succeeded());
    }

    // 致命を無効にすると、同じ条件で Success になる
    rules.critical_enabled = false;
    const CheckResult success = resolve_check(roller, uniform_sheet(100), "deep_read", Difficulty::Easy, rules);
    assert(success.outcome == CheckOutcome::Success);

    // ファンブルの閾値を 1 にすると、どの出目でも Fumble になり、成功扱いにならない
    CheckRules fumble_rules{};
    fumble_rules.fumble_min_roll = 1;
    for (int index = 0; index < 20; ++index) {
        const CheckResult check =
            resolve_check(roller, uniform_sheet(100), "deep_read", Difficulty::Easy, fumble_rules);
        assert(check.outcome == CheckOutcome::Fumble);
        assert(!check.succeeded());
    }

    // 判定の区分は、記録した出目と目標値から規則どおりに決まる（多数回の整合性）
    DiceRoller sampler(99);
    CheckRules normal_rules{};
    for (int index = 0; index < 500; ++index) {
        const CheckResult check = resolve_check(sampler, uniform_sheet(60), "attack", Difficulty::Normal, normal_rules);
        if (check.roll >= normal_rules.fumble_min_roll) {
            assert(check.outcome == CheckOutcome::Fumble);
        } else if (static_cast<int>(check.roll) <= check.target) {
            assert(check.outcome ==
                   (check.roll <= normal_rules.critical_max_roll ? CheckOutcome::Critical : CheckOutcome::Success));
        } else {
            assert(check.outcome == CheckOutcome::Failure);
        }
    }
    assert(sampler.log().size() == 500);
}

// {
//   責務: [test_compute_ledger: 計算量の付与・拒否・致命の追加分を検証する],
//   引数: なし,
//   戻り値: なし
// }
void test_compute_ledger() {
    ComputeLedger ledger{};
    ledger.remaining = 100;
    assert(ledger.request(60) == 60);
    assert(ledger.request(60) == 40);
    assert(ledger.remaining == 0);
    assert(ledger.requested == 120);
    assert(ledger.granted == 100);
    assert(ledger.denied == 20);
    ledger.deny(5);
    assert(ledger.denied == 25);
    ledger.add_bonus(32);
    assert(ledger.remaining == 32);
    assert(ledger.critical_bonus == 32);
    assert(ledger.granted + ledger.denied == ledger.requested);
}

// {
//   責務: [test_knowledge_and_thought_path: 知識状態の確信度・利用可否と、思考経路の文字列を検証する],
//   引数: なし,
//   戻り値: なし
// }
void test_knowledge_and_thought_path() {
    KnowledgeState knowledge;
    CheckResult success{"search", Difficulty::Normal, 50, 10, CheckOutcome::Success};
    CheckResult failure{"deep_read", Difficulty::Hard, 30, 80, CheckOutcome::Failure};
    knowledge.record_check(success);
    knowledge.record_check(failure);
    assert(knowledge.checks.size() == 2);
    assert(knowledge.confidence == 50);

    ToolGrant granted{"static_evaluation", success, true, false, 0};
    ToolGrant denied{"deep_read", failure, false, false, 0};
    knowledge.record_grant(granted);
    knowledge.record_grant(denied);
    assert(knowledge.acquired_evidence.count("static_evaluation") == 1);
    assert(knowledge.unavailable_tools.count("deep_read") == 1);

    const std::vector<ThoughtStep> steps = {
        {"危険察知", CheckOutcome::Success, ""},
        {"深読み", CheckOutcome::Failure, ""},
        {"記憶参照", CheckOutcome::Critical, "候補2"},
        {"実行", CheckOutcome::Fumble, ""},
    };
    assert(format_thought_path(steps) ==
           "危険察知 SUCCESS -> 深読み FAILURE -> 記憶参照 CRITICAL(候補2) -> 実行 FUMBLE");
    assert(outcome_name(CheckOutcome::Failure) == "FAILURE");
}

// {
//   責務: [test_growth_and_credit: 寄与が正の成功使用だけ技能が上がり、有害な使用は下がることを検証する],
//   引数: なし,
//   戻り値: なし
// }
void test_growth_and_credit() {
    SkillSheet sheet = uniform_sheet(50);
    sheet.set("evaluation", 99);
    const std::vector<SkillCredit> credits = {
        {"deep_read", 1.5, true, false},   {"attack", 0.0, true, false},     {"tactics", 2.0, false, false},
        {"danger_sense", 3.0, true, true}, {"evaluation", 9.0, true, false},
    };
    const GrowthRule rule{};
    const std::map<std::string, int> deltas = apply_growth(sheet, credits, rule);

    assert(sheet.get("deep_read") == 52);
    assert(sheet.get("attack") == 50);
    assert(sheet.get("tactics") == 50);
    assert(sheet.get("danger_sense") == 49);
    assert(sheet.get("evaluation") == 100);
    assert(deltas.count("attack") == 0);
    assert(deltas.at("deep_read") == 2);
    assert(deltas.at("danger_sense") == -1);
    assert(deltas.at("evaluation") == 1);

    assert(leave_one_tool_out(12.0, 5.0) == 7.0);

    bool thrown = false;
    try {
        (void)apply_growth(sheet, {{"missing_skill", 1.0, true, false}}, rule);
    } catch (const std::out_of_range&) {
        thrown = true;
    }
    assert(thrown);
}

// {
//   責務: [test_skill_adapters: ゲーム固有の技能名を汎用技能へ写す対応を検証する],
//   引数: なし,
//   戻り値: なし
// }
void test_skill_adapters() {
    assert(shogi_adapter().to_generic("王手") == "check");
    assert(shogi_adapter().to_generic("王の安全") == "danger_sense");
    assert(shogi_adapter().to_generic("存在しない").empty());
    assert(chess_adapter().to_generic("castling") == "defense");
    assert(othello_adapter().to_generic("corner") == "evaluation");
    assert(shogi_adapter().game == "shogi");
    for (const std::string& id : generic_skill_ids()) {
        assert(!id.empty());
    }
}

// {
//   責務: [test_reference_names_and_presets: 参照個体の名前と、既定の設定の違いを検証する],
//   引数: なし,
//   戻り値: なし
// }
void test_reference_names_and_presets() {
    assert(kReferenceSkillCheckReasonerV1 == "pure_skill_check_reasoner_v1");
    assert(kReferenceDiceGatedSearchV1 == "pure_dice_gated_search_v1");
    assert(kReferenceStochasticCognitiveAccessV1 == "pure_stochastic_cognitive_access_v1");

    const SkillCheckReasonerConfig full = make_reasoner_config(kReferenceSkillCheckReasonerV1, 5);
    assert(full.seed == 5 && full.gate_tools && full.gate_execution && full.rules.critical_enabled);
    const SkillCheckReasonerConfig gated = make_reasoner_config(kReferenceDiceGatedSearchV1, 5);
    assert(gated.gate_tools && !gated.gate_execution);
    const SkillCheckReasonerConfig stochastic = make_reasoner_config(kReferenceStochasticCognitiveAccessV1, 5);
    assert(stochastic.gate_tools && !stochastic.rules.critical_enabled);

    bool thrown = false;
    try {
        (void)make_reasoner_config("unknown_reference", 1);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);
}

// {
//   責務: [test_reasoner_replay_and_legality: 同じ局面・seed で同じ手と思考経路が再現し、手は必ず合法手であることを検証する],
//   引数: なし,
//   戻り値: なし
// }
void test_reasoner_replay_and_legality() {
    const Position position = Position::startpos();
    for (std::uint64_t seed = 1; seed <= 12; ++seed) {
        SkillCheckReasoner first(make_reasoner_config(kReferenceSkillCheckReasonerV1, seed));
        SkillCheckReasoner second(make_reasoner_config(kReferenceSkillCheckReasonerV1, seed));
        const SearchResult a = first.search(position, SearchLimits{});
        const SearchResult b = second.search(position, SearchLimits{});
        assert(same_move(a.best_move, b.best_move));
        assert(a.info == b.info);
        assert(first.last_report().dice_log.size() == second.last_report().dice_log.size());
        assert(is_legal(position, a.best_move));
        assert(first.name() == "pure_skill_check_reasoner_v1");
        assert(!first.last_report().thought_path.empty());
        assert(first.last_report().thought_path.front().label == "局面評価");
    }
}

// {
//   責務: [test_reasoner_gating_and_budget: 予算不足で認知ツールが利用不可になり、全判定無効では全ツールが使えることを検証する],
//   引数: なし,
//   戻り値: なし
// }
void test_reasoner_gating_and_budget() {
    const Position position = Position::startpos();

    // 予算 1 では、評価ツール（30 手の評価）は予算不足で利用不可
    SkillCheckReasonerConfig tight = make_reasoner_config(kReferenceSkillCheckReasonerV1, 3);
    tight.rules.critical_enabled = false;
    tight.rules.fumble_enabled = false;
    tight.skills = uniform_sheet(100);
    tight.node_budget = 1;
    SkillCheckReasoner starved(tight);
    const SearchResult starved_result = starved.search(position, SearchLimits{});
    assert(is_legal(position, starved_result.best_move));
    assert(!starved.last_report().grants.empty());
    assert(!starved.last_report().grants.front().granted);
    assert(starved.last_report().knowledge.unavailable_tools.count("static_evaluation") == 1);
    assert(starved.last_report().compute.denied > 0);

    // 全判定を無効（gate_tools=false）にすると、ツールは全部使え、ダイスは振られない
    SkillCheckReasonerConfig no_dice = make_reasoner_config(kReferenceSkillCheckReasonerV1, 3);
    no_dice.gate_tools = false;
    no_dice.gate_execution = false;
    SkillCheckReasoner deterministic(no_dice);
    const SearchResult deterministic_result = deterministic.search(position, SearchLimits{});
    assert(is_legal(position, deterministic_result.best_move));
    assert(deterministic.last_report().dice_log.empty());
    assert(deterministic_result.depth == 2);
    for (const ToolGrant& grant : deterministic.last_report().grants) {
        assert(grant.granted);
    }

    // 時間制限があると時間管理の判定が思考経路に入る
    SkillCheckReasoner timed(make_reasoner_config(kReferenceSkillCheckReasonerV1, 8));
    SearchLimits limits{};
    limits.time_limit = std::chrono::milliseconds(5000);
    (void)timed.search(position, limits);
    assert(timed.last_report().thought_path.front().label == "時間管理");
}

// {
//   責務: [test_reasoner_fumble_and_critical: ファンブルは合法手の中の誤った手になり、致命は追加計算量を生むことを検証する],
//   引数: なし,
//   戻り値: なし
// }
void test_reasoner_fumble_and_critical() {
    const Position position = Position::startpos();

    // 全判定がファンブルになる設定では、実行はファンブルの手（最低評価の合法手）を指す
    SkillCheckReasonerConfig fumbling = make_reasoner_config(kReferenceSkillCheckReasonerV1, 11);
    fumbling.rules.fumble_min_roll = 1;
    SkillCheckReasoner reasoner(fumbling);
    const SearchResult result = reasoner.search(position, SearchLimits{});
    assert(is_legal(position, result.best_move));
    assert(reasoner.last_report().stop_reason == "fumble");

    // 全判定が致命になる設定では、致命の数だけ追加計算量が付く
    SkillCheckReasonerConfig critical = make_reasoner_config(kReferenceSkillCheckReasonerV1, 12);
    critical.skills = uniform_sheet(100);
    critical.rules.critical_max_roll = 100;
    critical.rules.fumble_enabled = false;
    SkillCheckReasoner critical_reasoner(critical);
    (void)critical_reasoner.search(position, SearchLimits{});
    assert(critical_reasoner.last_report().compute.critical_bonus > 0);
    assert(critical_reasoner.last_report().compute.critical_bonus % critical.critical_bonus_nodes == 0);

    // 寄与の記録が、使った技能ごとに残る
    bool has_evaluation_credit = false;
    for (const SkillCredit& credit : critical_reasoner.last_report().credits) {
        has_evaluation_credit = has_evaluation_credit || credit.skill == "evaluation";
    }
    assert(has_evaluation_credit);
}

// {
//   責務: [test_character_builds: 探索者の型の名前、型ごとの技能値（高める・下げる・既定）、未知の型の拒否を検証する],
//   引数: なし,
//   戻り値: なし
// }
void test_character_builds() {
    const std::vector<std::string>& names = character_build_names();
    assert(names.size() == 5);
    for (const std::string& name : names) {
        const SkillSheet sheet = make_character_build(name);
        // 型は汎用技能をすべて持つ（欠けた技能は無い）
        for (const std::string& id : generic_skill_ids()) {
            assert(sheet.has(id));
            assert(sheet.get(id) >= 0 && sheet.get(id) <= 100);
        }
    }

    // all_round は既定の技能表と同じ
    const SkillSheet round = make_character_build("all_round");
    assert(round.values() == SkillSheet::make_default().values());

    // 高探索・低戦術
    const SkillSheet search_type = make_character_build("high_search_low_tactics");
    assert(search_type.get("search") > search_type.get("tactics"));
    assert(search_type.get("deep_read") == 50);

    // 高危険察知・低長期計画
    const SkillSheet danger_type = make_character_build("high_danger_low_planning");
    assert(danger_type.get("danger_sense") > danger_type.get("long_term_planning"));

    // 高記憶・低洞察
    const SkillSheet memory_type = make_character_build("high_memory_low_insight");
    assert(memory_type.get("memory_recall") > memory_type.get("opponent_insight"));

    // 極端な探索特化: 探索だけが高く、他の汎用技能はすべて低い
    const SkillSheet specialist = make_character_build("specialist_search");
    assert(specialist.get("search") == 90);
    for (const std::string& id : generic_skill_ids()) {
        if (id != "search") {
            assert(specialist.get(id) == 10);
        }
    }

    bool thrown = false;
    try {
        (void)make_character_build("unknown_build");
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);
}

} // namespace

int main() {
    test_dice_roller_is_replayable();
    test_dice_expression();
    test_skill_sheet();
    test_character_builds();
    test_resolve_check_outcomes();
    test_compute_ledger();
    test_knowledge_and_thought_path();
    test_growth_and_credit();
    test_skill_adapters();
    test_reference_names_and_presets();
    test_reasoner_replay_and_legality();
    test_reasoner_gating_and_budget();
    test_reasoner_fumble_and_critical();
    return 0;
}
