#include "kadoka/skill_check/skill_check.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::skill_check {

namespace {

// 技能値の下限と上限（Issue #335 の技能値 0-100）
constexpr int kSkillMin = 0;
constexpr int kSkillMax = 100;

// 既定の技能値（Issue #335 の初期値候補に合わせた設定値）
constexpr int kDefaultSkillValue = 50;

/*
{
  "責務": { "clamp_skill": "値を技能値の範囲 0-100 へ丸める" },
  "引数": { "value": "丸める値" },
  "戻り値": { "clamped": "0 以上 100 以下の値" }
}
*/
int clamp_skill(int value) {
    return std::clamp(value, kSkillMin, kSkillMax);
}

/*
{
  "責務": { "parse_unsigned": "数字だけの文字列を unsigned へ変換する" },
  "処理": ["空または数字以外を含めば例外", "値が unsigned の範囲を超えれば例外"],
  "引数": { "text": "数字の文字列" },
  "戻り値": { "value": "変換した値" },
  "エラー": { "std::invalid_argument": "空、または数字以外を含む場合" }
}
*/
unsigned parse_unsigned(std::string_view text) {
    if (text.empty()) {
        throw std::invalid_argument("dice expression number is empty");
    }
    std::uint64_t value = 0;
    for (const char ch : text) {
        if (std::isdigit(static_cast<unsigned char>(ch)) == 0) {
            throw std::invalid_argument("dice expression number must be digits");
        }
        value = value * 10 + static_cast<std::uint64_t>(ch - '0');
        if (value > 0xFFFFFFFFULL) {
            throw std::invalid_argument("dice expression number is too large");
        }
    }
    return static_cast<unsigned>(value);
}

} // namespace

// ---------------------------------------------------------------- DiceRoller

DiceRoller::DiceRoller(std::uint64_t seed) : seed_(seed), engine_(seed) {}

unsigned DiceRoller::roll(unsigned sides) {
    if (sides == 0) {
        throw std::invalid_argument("dice sides must be at least 1");
    }
    const std::uint64_t range = sides;
    // 2^64 を範囲で割った余りより小さい値は棄却し、剰余の偏りを避ける
    const std::uint64_t threshold = (0ULL - range) % range;
    std::uint64_t raw = 0;
    while (true) {
        raw = engine_();
        if (raw >= threshold) {
            break;
        }
    }
    const unsigned value = static_cast<unsigned>(raw % range) + 1U;
    log_.push_back(DiceRollRecord{log_.size(), sides, value});
    return value;
}

int DiceRoller::roll_expression(const DiceExpression& expression) {
    if (expression.count == 0 || expression.sides == 0) {
        throw std::invalid_argument("dice expression count and sides must be at least 1");
    }
    std::int64_t total = 0;
    for (unsigned index = 0; index < expression.count; ++index) {
        total += static_cast<std::int64_t>(roll(expression.sides));
    }
    total += expression.modifier;
    // 結果は 1 未満にしない（ダイス式の下限）
    return static_cast<int>(std::max<std::int64_t>(total, 1));
}

std::uint64_t DiceRoller::seed() const noexcept {
    return seed_;
}

const std::vector<DiceRollRecord>& DiceRoller::log() const noexcept {
    return log_;
}

DiceExpression parse_dice_expression(std::string_view text) {
    const std::size_t dice_pos = text.find_first_of("dD");
    if (dice_pos == std::string_view::npos) {
        throw std::invalid_argument("dice expression must contain d: " + std::string(text));
    }
    DiceExpression expression{};
    // 個数を省いた「d100」は 1 個振る意味にする
    expression.count = dice_pos == 0 ? 1U : parse_unsigned(text.substr(0, dice_pos));
    const std::string_view rest = text.substr(dice_pos + 1);
    const std::size_t sign_pos = rest.find_first_of("+-");
    expression.sides = parse_unsigned(rest.substr(0, sign_pos));
    if (sign_pos != std::string_view::npos) {
        const bool negative = rest[sign_pos] == '-';
        const unsigned magnitude = parse_unsigned(rest.substr(sign_pos + 1));
        expression.modifier = negative ? -static_cast<int>(magnitude) : static_cast<int>(magnitude);
    }
    if (expression.count == 0 || expression.sides == 0) {
        throw std::invalid_argument("dice expression count and sides must be at least 1");
    }
    return expression;
}

// ---------------------------------------------------------------- SkillSheet

const std::vector<std::string>& generic_skill_ids() {
    static const std::vector<std::string> ids = {
        // 認知・探索技能
        "search",
        "deep_read",
        "tactics",
        "evaluation",
        "danger_sense",
        "opponent_insight",
        "candidate_generation",
        "memory_recall",
        "uncertainty_judgment",
        "long_term_planning",
        "endgame",
        "time_management",
        // 行動技能
        "execution",
        "attack",
        "defense",
        "capture",
        "exchange",
        "escape",
        "sacrifice",
        "check",
        "drop",
        "promotion",
    };
    return ids;
}

void SkillSheet::set(const std::string& id, int value) {
    if (id.empty()) {
        throw std::invalid_argument("skill id must not be empty");
    }
    if (value < kSkillMin || value > kSkillMax) {
        throw std::invalid_argument("skill value must be within 0-100: " + id);
    }
    values_[id] = value;
}

int SkillSheet::get(const std::string& id) const {
    const auto found = values_.find(id);
    if (found == values_.end()) {
        throw std::out_of_range("skill is not registered: " + id);
    }
    return found->second;
}

bool SkillSheet::has(const std::string& id) const {
    return values_.find(id) != values_.end();
}

const std::map<std::string, int>& SkillSheet::values() const noexcept {
    return values_;
}

SkillSheet SkillSheet::make_default() {
    SkillSheet sheet;
    for (const std::string& id : generic_skill_ids()) {
        sheet.set(id, kDefaultSkillValue);
    }
    return sheet;
}

namespace {

// 型で高める技能の値、下げる技能の値（設定値、#335。実測後に定義し直す）
constexpr int kBuildHighValue = 80;
constexpr int kBuildLowValue = 20;
constexpr int kSpecialistHighValue = 90;
constexpr int kSpecialistLowValue = 10;

/*
{
  "責務": { "apply_build_pair": "技能表の 2 件を、高める技能と下げる技能の値へ設定する" },
  "引数": {
    "sheet": "変更する技能表",
    "high": "高める技能 id",
    "low": "下げる技能 id"
  },
  "副作用": { "sheet": "2 件の技能値が変わる" }
}
*/
void apply_build_pair(SkillSheet& sheet, const std::string& high, const std::string& low) {
    sheet.set(high, kBuildHighValue);
    sheet.set(low, kBuildLowValue);
}

} // namespace

const std::vector<std::string>& character_build_names() {
    static const std::vector<std::string> names = {
        "all_round",         "high_search_low_tactics", "high_danger_low_planning", "high_memory_low_insight",
        "specialist_search",
    };
    return names;
}

SkillSheet make_character_build(std::string_view build) {
    SkillSheet sheet = SkillSheet::make_default();
    if (build == "all_round") {
        return sheet;
    }
    if (build == "high_search_low_tactics") {
        apply_build_pair(sheet, "search", "tactics");
        return sheet;
    }
    if (build == "high_danger_low_planning") {
        apply_build_pair(sheet, "danger_sense", "long_term_planning");
        return sheet;
    }
    if (build == "high_memory_low_insight") {
        apply_build_pair(sheet, "memory_recall", "opponent_insight");
        return sheet;
    }
    if (build == "specialist_search") {
        // 探索以外の汎用技能をすべて低くし、探索だけを極端に高くする
        for (const std::string& id : generic_skill_ids()) {
            sheet.set(id, kSpecialistLowValue);
        }
        sheet.set("search", kSpecialistHighValue);
        return sheet;
    }
    throw std::invalid_argument("unknown character build: " + std::string(build));
}

// ---------------------------------------------------------------- 判定

int difficulty_modifier(const DifficultyTable& table, Difficulty difficulty) {
    switch (difficulty) {
    case Difficulty::Easy:
        return table.easy;
    case Difficulty::Normal:
        return table.normal;
    case Difficulty::Hard:
        return table.hard;
    case Difficulty::Extreme:
        return table.extreme;
    }
    return table.normal;
}

int effective_target(int skill, int modifier) {
    return clamp_skill(skill + modifier);
}

bool CheckResult::succeeded() const noexcept {
    return outcome == CheckOutcome::Success || outcome == CheckOutcome::Critical;
}

CheckResult resolve_check(DiceRoller& roller, const SkillSheet& sheet, const std::string& skill, Difficulty difficulty,
                          const CheckRules& rules) {
    const int skill_value = sheet.get(skill);
    const int target = effective_target(skill_value, difficulty_modifier(rules.difficulties, difficulty));
    const unsigned roll = roller.roll(100);

    CheckOutcome outcome = CheckOutcome::Failure;
    if (rules.fumble_enabled && roll >= rules.fumble_min_roll) {
        outcome = CheckOutcome::Fumble;
    } else if (static_cast<int>(roll) <= target) {
        outcome = (rules.critical_enabled && roll <= rules.critical_max_roll) ? CheckOutcome::Critical
                                                                              : CheckOutcome::Success;
    }
    return CheckResult{skill, difficulty, target, roll, outcome};
}

// ---------------------------------------------------------------- 計算量

std::uint64_t ComputeLedger::request(std::uint64_t cost) {
    requested += cost;
    const std::uint64_t amount = std::min(cost, remaining);
    remaining -= amount;
    granted += amount;
    denied += cost - amount;
    return amount;
}

void ComputeLedger::deny(std::uint64_t cost) {
    requested += cost;
    denied += cost;
}

void ComputeLedger::add_bonus(std::uint64_t bonus) {
    remaining += bonus;
    critical_bonus += bonus;
}

// ---------------------------------------------------------------- 知識・思考経路

void KnowledgeState::record_check(const CheckResult& check) {
    checks.push_back(check);
    std::size_t successes = 0;
    for (const CheckResult& record : checks) {
        if (record.succeeded()) {
            ++successes;
        }
    }
    // 確信度は成功した判定の割合（0-100）
    confidence = static_cast<int>(successes * 100 / checks.size());
}

void KnowledgeState::record_grant(const ToolGrant& grant) {
    if (grant.granted) {
        acquired_evidence.insert(grant.tool_id);
    } else {
        unavailable_tools.insert(grant.tool_id);
    }
}

std::string outcome_name(CheckOutcome outcome) {
    switch (outcome) {
    case CheckOutcome::Success:
        return "SUCCESS";
    case CheckOutcome::Failure:
        return "FAILURE";
    case CheckOutcome::Critical:
        return "CRITICAL";
    case CheckOutcome::Fumble:
        return "FUMBLE";
    }
    return "FAILURE";
}

std::string format_thought_path(const std::vector<ThoughtStep>& steps) {
    std::string line;
    for (const ThoughtStep& step : steps) {
        if (!line.empty()) {
            line += " -> ";
        }
        line += step.label + " " + outcome_name(step.outcome);
        if (!step.detail.empty()) {
            line += "(" + step.detail + ")";
        }
    }
    return line;
}

// ---------------------------------------------------------------- 成長

double leave_one_tool_out(double value_with, double value_without) {
    return value_with - value_without;
}

std::map<std::string, int> apply_growth(SkillSheet& sheet, const std::vector<SkillCredit>& credits,
                                        const GrowthRule& rule) {
    std::map<std::string, int> raw;
    for (const SkillCredit& credit : credits) {
        if (credit.harmful) {
            raw[credit.skill] -= rule.harm_penalty;
        } else if (credit.successful_use && credit.contribution > 0.0) {
            // 寄与に係数を掛け、1 以上 max_step 以下の増分にする
            const double scaled = std::floor(credit.contribution * rule.gain_per_unit);
            const int step = std::clamp(static_cast<int>(scaled), 1, rule.max_step);
            raw[credit.skill] += step;
        }
    }
    std::map<std::string, int> deltas;
    for (const auto& [id, delta] : raw) {
        const int before = sheet.get(id);
        const int after = clamp_skill(before + delta);
        sheet.set(id, after);
        if (after != before) {
            deltas[id] = after - before;
        }
    }
    return deltas;
}

// ---------------------------------------------------------------- 技能の対応付け

std::string SkillAdapter::to_generic(const std::string& game_skill) const {
    const auto found = mapping.find(game_skill);
    return found == mapping.end() ? std::string() : found->second;
}

SkillAdapter shogi_adapter() {
    return SkillAdapter{"shogi",
                        {
                            {"王手", "check"},
                            {"駒打ち", "drop"},
                            {"昇格", "promotion"},
                            {"捕獲", "capture"},
                            {"交換", "exchange"},
                            {"王の安全", "danger_sense"},
                            {"相手の狙い", "opponent_insight"},
                        }};
}

SkillAdapter chess_adapter() {
    return SkillAdapter{"chess",
                        {
                            {"check", "check"},
                            {"castling", "defense"},
                            {"promotion", "promotion"},
                            {"capture", "capture"},
                            {"exchange", "exchange"},
                            {"sacrifice", "sacrifice"},
                        }};
}

SkillAdapter othello_adapter() {
    return SkillAdapter{"othello",
                        {
                            {"corner", "evaluation"},
                            {"flip", "attack"},
                            {"parity", "long_term_planning"},
                        }};
}

// ---------------------------------------------------------------- 判定の粒度

CheckPlan check_plan_for(CheckGranularity granularity) {
    switch (granularity) {
    case CheckGranularity::Fine:
        // 候補ごとの判定を加える。段階の判定は Medium と同じ。
        return CheckPlan{true, true, true, true};
    case CheckGranularity::Medium:
        return CheckPlan{true, true, true, false};
    case CheckGranularity::Coarse:
        // 1 手につき実行の段階だけで判定する。
        return CheckPlan{false, false, true, false};
    }
    return CheckPlan{true, true, true, false};
}

int checkpoint_count(const CheckPlan& plan) {
    return static_cast<int>(plan.evaluation) + static_cast<int>(plan.deep_read) + static_cast<int>(plan.execution);
}

std::string_view granularity_name(CheckGranularity granularity) {
    switch (granularity) {
    case CheckGranularity::Fine:
        return "fine";
    case CheckGranularity::Medium:
        return "medium";
    case CheckGranularity::Coarse:
        return "coarse";
    }
    return "medium";
}

} // namespace kadoka::shogi::skill_check
