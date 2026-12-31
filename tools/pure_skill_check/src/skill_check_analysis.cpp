#include "kadoka/skill_check/skill_check_analysis.hpp"

#include "kadoka/usi.hpp"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::skill_check {

namespace {

/*
{
  "責務": { "json_string": "文字列を JSON の文字列リテラルにする" },
  "引数": { "text": "UTF-8 の文字列" },
  "戻り値": { "literal": "引用符付きの文字列" }
}
*/
std::string json_string(std::string_view text) {
    std::string out = "\"";
    for (const char ch : text) {
        if (ch == '"' || ch == '\\') {
            out += '\\';
            out += ch;
        } else if (static_cast<unsigned char>(ch) < 0x20U) {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(ch)));
            out += buffer;
        } else {
            out += ch;
        }
    }
    return out + "\"";
}

/*
{
  "責務": { "joined": "JSON の要素を区切り、開きと閉じの括弧で囲む" },
  "引数": { "items": "整形済みの要素", "open": "開き括弧", "close": "閉じ括弧" },
  "戻り値": { "json": "配列またはオブジェクト" }
}
*/
std::string joined(const std::vector<std::string>& items, char open, char close) {
    std::string out(1, open);
    for (std::size_t index = 0; index < items.size(); ++index) {
        out += (index == 0 ? "" : ",") + items[index];
    }
    return out + close;
}

/*
{
  "責務": { "int_object": "名前から整数への表を JSON オブジェクトにする" },
  "引数": { "table": "表" },
  "戻り値": { "json": "オブジェクト" }
}
*/
template <typename Table> std::string int_object(const Table& table) {
    std::vector<std::string> items;
    for (const auto& [name, value] : table) {
        items.push_back(json_string(name) + ":" + std::to_string(value));
    }
    return joined(items, '{', '}');
}

/*
{
  "責務": { "compute_object": "計算量の 4 項目を JSON オブジェクトにする" },
  "引数": { "requested": "要求", "granted": "付与", "denied": "拒否", "critical_bonus": "致命の追加" },
  "戻り値": { "json": "オブジェクト" }
}
*/
std::string compute_object(std::uint64_t requested, std::uint64_t granted, std::uint64_t denied,
                           std::uint64_t critical_bonus) {
    return "{\"requested\":" + std::to_string(requested) + ",\"granted\":" + std::to_string(granted) +
           ",\"denied\":" + std::to_string(denied) + ",\"critical_bonus\":" + std::to_string(critical_bonus) + "}";
}

} // namespace

std::vector<SkillGeneration> run_skill_growth(const SkillCheckReasonerConfig& config,
                                              const std::vector<Position>& positions, const GrowthRule& rule,
                                              std::size_t generations, const SearchLimits& limits) {
    if (positions.empty()) {
        throw std::invalid_argument("skill growth needs at least one position");
    }
    std::vector<SkillGeneration> timeline{SkillGeneration{0, 0, config.skills, {}}};
    for (std::size_t generation = 1; generation <= generations; ++generation) {
        SkillGeneration next{generation, timeline.back().experience, timeline.back().skills, {}};
        for (const Position& position : positions) {
            SkillCheckReasonerConfig current = config;
            current.seed = config.seed + generation;
            current.skills = next.skills;
            SkillCheckReasoner reasoner(std::move(current));
            (void)reasoner.search(position, limits);
            const std::vector<SkillCredit>& credits = reasoner.last_report().credits;
            for (const SkillCredit& credit : credits) {
                if (credit.successful_use && !credit.harmful && credit.contribution > 0.0) {
                    ++next.experience;
                }
            }
            for (const auto& [id, delta] : apply_growth(next.skills, credits, rule)) {
                next.deltas[id] += delta;
            }
        }
        timeline.push_back(std::move(next));
    }
    return timeline;
}

std::string serialize_skill_sheet(const SkillSheet& sheet) {
    std::string text;
    for (const auto& [id, value] : sheet.values()) {
        text += id + "=" + std::to_string(value) + "\n";
    }
    return text;
}

SkillSheet parse_skill_sheet(std::string_view text) {
    SkillSheet sheet;
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        const std::string_view line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        const std::size_t equal = line.find('=');
        if (equal == std::string_view::npos) {
            throw std::invalid_argument("skill sheet line must be id=value");
        }
        const std::string id(line.substr(0, equal));
        const char* first = line.data() + equal + 1;
        const char* last = line.data() + line.size();
        int value = 0;
        const auto parsed = std::from_chars(first, last, value);
        if (parsed.ec != std::errc{} || parsed.ptr != last || sheet.has(id)) {
            throw std::invalid_argument("invalid or duplicate skill sheet line: " + std::string(line));
        }
        sheet.set(id, value);
    }
    return sheet;
}

SeedSurvey survey_seeds(const SkillCheckReasonerConfig& config, const Position& position, std::size_t samples,
                        const SearchLimits& limits) {
    if (samples == 0) {
        throw std::invalid_argument("seed survey needs at least one sample");
    }
    SeedSurvey survey;
    survey.samples = samples;
    double sum = 0.0;
    double square_sum = 0.0;
    for (std::size_t sample = 0; sample < samples; ++sample) {
        SkillCheckReasonerConfig current = config;
        current.seed = config.seed + sample;
        SkillCheckReasoner reasoner(std::move(current));
        const SearchResult result = reasoner.search(position, limits);
        const SkillCheckReport& report = reasoner.last_report();
        ++survey.move_counts[report.stop_reason == "no_legal_moves" ? "none" : move_to_usi(result.best_move)];
        for (const CheckResult& check : report.knowledge.checks) {
            ++survey.outcome_counts[check.skill][static_cast<std::size_t>(check.outcome)];
        }
        survey.requested += report.compute.requested;
        survey.granted += report.compute.granted;
        survey.denied += report.compute.denied;
        survey.critical_bonus += report.compute.critical_bonus;
        const auto granted = static_cast<double>(report.compute.granted);
        sum += granted;
        square_sum += granted * granted;
    }
    const auto count = static_cast<double>(samples);
    for (const auto& [move, times] : survey.move_counts) {
        const double share = static_cast<double>(times) / count;
        survey.move_entropy_bits -= share * std::log2(share);
    }
    survey.granted_variance = square_sum / count - (sum / count) * (sum / count);
    return survey;
}

std::string skill_report_json(const SkillSheet& sheet, const SkillCheckReport& report) {
    std::vector<std::string> path;
    for (const ThoughtStep& step : report.thought_path) {
        path.push_back("{\"label\":" + json_string(step.label) + ",\"outcome\":" +
                       json_string(outcome_name(step.outcome)) + ",\"detail\":" + json_string(step.detail) + "}");
    }
    std::vector<std::string> checks;
    for (const CheckResult& check : report.knowledge.checks) {
        checks.push_back("{\"skill\":" + json_string(check.skill) + ",\"target\":" + std::to_string(check.target) +
                         ",\"roll\":" + std::to_string(check.roll) +
                         ",\"outcome\":" + json_string(outcome_name(check.outcome)) + "}");
    }
    std::vector<std::string> tools;
    for (const ToolGrant& grant : report.grants) {
        tools.push_back("{\"tool\":" + json_string(grant.tool_id) +
                        ",\"granted\":" + (grant.granted ? "true" : "false") +
                        ",\"misleading\":" + (grant.misleading ? "true" : "false") + "}");
    }
    std::vector<std::string> credits;
    for (const SkillCredit& credit : report.credits) {
        credits.push_back("{\"skill\":" + json_string(credit.skill) +
                          ",\"contribution\":" + std::to_string(credit.contribution) +
                          ",\"successful_use\":" + (credit.successful_use ? "true" : "false") +
                          ",\"harmful\":" + (credit.harmful ? "true" : "false") + "}");
    }
    std::vector<std::string> dice;
    for (const DiceRollRecord& roll : report.dice_log) {
        dice.push_back(std::to_string(roll.value));
    }
    return "{\"schema\":\"kadoka.skill_check.report.v1\",\"skills\":" + int_object(sheet.values()) +
           ",\"thought_path\":" + joined(path, '[', ']') + ",\"checks\":" + joined(checks, '[', ']') +
           ",\"tools\":" + joined(tools, '[', ']') + ",\"compute\":" +
           compute_object(report.compute.requested, report.compute.granted, report.compute.denied,
                          report.compute.critical_bonus) +
           ",\"credits\":" + joined(credits, '[', ']') + ",\"dice\":" + joined(dice, '[', ']') +
           ",\"stop_reason\":" + json_string(report.stop_reason) + "}";
}

std::string seed_survey_json(const SkillSheet& sheet, const SeedSurvey& survey) {
    std::vector<std::string> outcomes;
    for (const auto& [skill, counts] : survey.outcome_counts) {
        outcomes.push_back(json_string(skill) + ":{\"success\":" + std::to_string(counts[0]) +
                           ",\"failure\":" + std::to_string(counts[1]) + ",\"critical\":" + std::to_string(counts[2]) +
                           ",\"fumble\":" + std::to_string(counts[3]) + "}");
    }
    return "{\"schema\":\"kadoka.skill_check.seed_survey.v1\",\"skills\":" + int_object(sheet.values()) +
           ",\"samples\":" + std::to_string(survey.samples) + ",\"moves\":" + int_object(survey.move_counts) +
           ",\"move_entropy_bits\":" + std::to_string(survey.move_entropy_bits) +
           ",\"outcomes\":" + joined(outcomes, '{', '}') +
           ",\"compute\":" + compute_object(survey.requested, survey.granted, survey.denied, survey.critical_bonus) +
           ",\"granted_variance\":" + std::to_string(survey.granted_variance) + "}";
}

std::string growth_timeline_json(const std::vector<SkillGeneration>& timeline) {
    std::vector<std::string> generations;
    for (const SkillGeneration& entry : timeline) {
        generations.push_back("{\"generation\":" + std::to_string(entry.generation) + ",\"experience\":" +
                              std::to_string(entry.experience) + ",\"skills\":" + int_object(entry.skills.values()) +
                              ",\"deltas\":" + int_object(entry.deltas) + "}");
    }
    return "{\"schema\":\"kadoka.skill_check.growth.v1\",\"generations\":" + joined(generations, '[', ']') + "}";
}

} // namespace kadoka::shogi::skill_check
