#undef NDEBUG
#include "kadoka/json/json_document.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/skill_check/skill_check_analysis.hpp"

#include <cassert>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::skill_check;

namespace {

/*
{
  "責務": { "rejects": "処理が std::invalid_argument を投げるかを返す" },
  "引数": { "action": "試す処理" },
  "戻り値": { "rejected": "投げたら true" }
}
*/
template <typename Action> bool rejects(Action&& action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/*
{
  "責務": { "test_dice_seed_varies_by_position": "出目の seed が局面で変わり、同じ入力では一致することを確かめる" }
}
*/
void test_dice_seed_varies_by_position() {
    const Position start = Position::startpos();
    const Position next = start.after_move(generate_legal_moves(start).front());
    assert(derive_dice_seed(5, start) == derive_dice_seed(5, start));
    assert(derive_dice_seed(5, start) != derive_dice_seed(5, next));
    assert(derive_dice_seed(5, start) != derive_dice_seed(6, start));
}

/*
{
  "責務": { "test_growth_timeline": "成長が再現でき、成功使用だけで技能が上がり、保存形式が往復することを確かめる" }
}
*/
void test_growth_timeline() {
    const std::vector<Position> positions{Position::startpos()};
    const SkillCheckReasonerConfig config = make_reasoner_config(kReferenceSkillCheckReasonerV1, 1);
    const auto first = run_skill_growth(config, positions, GrowthRule{}, 8, SearchLimits{});
    const auto second = run_skill_growth(config, positions, GrowthRule{}, 8, SearchLimits{});
    assert(first.size() == 9);
    assert(first.front().skills.values() == config.skills.values());
    assert(first.back().skills.values() == second.back().skills.values());
    assert(first.back().skills.values() != config.skills.values());
    assert(first.back().experience > 0);
    assert(parse_skill_sheet(serialize_skill_sheet(first.back().skills)).values() == first.back().skills.values());
    assert(rejects([] { (void)parse_skill_sheet("search"); }));
    assert(rejects([] { (void)parse_skill_sheet("search=1x"); }));
    assert(rejects([] { (void)parse_skill_sheet("search=101"); }));
    assert(rejects([] { (void)parse_skill_sheet("search=1\nsearch=2"); }));
    assert(rejects([&] { (void)run_skill_growth(config, {}, GrowthRule{}, 1, SearchLimits{}); }));
    (void)kadoka::shogi::json::parse(growth_timeline_json(first));
}

/*
{
  "責務": { "test_survey_and_json": "seed 調査の集計が整合し、JSON が解析できることを確かめる" }
}
*/
void test_survey_and_json() {
    const Position position = Position::startpos();
    const SkillCheckReasonerConfig config = make_reasoner_config(kReferenceSkillCheckReasonerV1, 1);
    const SeedSurvey survey = survey_seeds(config, position, 16, SearchLimits{});
    std::size_t moves = 0;
    for (const auto& [move, count] : survey.move_counts) {
        moves += count;
    }
    assert(moves == 16);
    assert(survey.move_entropy_bits > 0.0);
    assert(survey.granted + survey.denied == survey.requested);
    assert(survey.outcome_counts.count("evaluation") == 1);
    assert(rejects([&] { (void)survey_seeds(config, position, 0, SearchLimits{}); }));
    (void)kadoka::shogi::json::parse(seed_survey_json(config.skills, survey));

    SkillCheckReasoner reasoner(config);
    (void)reasoner.search(position, SearchLimits{});
    const std::string report = skill_report_json(config.skills, reasoner.last_report());
    (void)kadoka::shogi::json::parse(report);
    assert(report.find("kadoka.skill_check.report.v1") != std::string::npos);
    assert(report.find("static_evaluation") != std::string::npos);
}

} // namespace

/*
{
  "責務": { "main": "分析層の試験を順に実行する" },
  "戻り値": { "code": "成功は 0" }
}
*/
int main() {
    test_dice_seed_varies_by_position();
    test_growth_timeline();
    test_survey_and_json();
    return 0;
}
