#include "kadoka/successor/sf_gpi_league.hpp"
#include "kadoka/successor/sf_gpi_learning.hpp"

#include <cassert>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::successor;

namespace {

/*
{
  "責務": { "rejects": "不正な設定テキストが拒否されることを返す" },
  "引数": { "text": "設定テキスト" },
  "戻り値": { "rejected": "std::invalid_argument なら true" }
}
*/
bool rejects(const std::string& text) {
    try {
        static_cast<void>(parse_config(text));
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/*
{
  "責務": { "check_config_text": "設定の往復と不正入力の拒否を確かめる" }
}
*/
void check_config_text() {
    const SuccessorFeatureGpiConfig config;
    const std::string text = serialize_config(config);
    assert(serialize_config(parse_config("# note\n" + text)) == text);
    assert(rejects(""));
    assert(rejects("sf_gpi_config_v2\n"));
    assert(rejects("sf_gpi_config_v1\nweights 1 2 3\n"));
    assert(rejects(text + "policy 1 2 3\n"));
    assert(rejects(text + "unknown\n"));
}

/*
{
  "責務": { "check_learning": "学習が固定 seed で再現し、設定を更新し、範囲外を拒否することを確かめる" }
}
*/
void check_learning() {
    LearningRecipe recipe;
    recipe.games = 2;
    recipe.max_plies = 30;
    const SuccessorFeatureGpiConfig initial;
    const LearningResult first = train_successor_features(initial, recipe);
    const LearningResult second = train_successor_features(initial, recipe);
    assert(first.transitions == 60);
    assert(serialize_config(first.config) == serialize_config(second.config));
    assert(serialize_config(first.config) != serialize_config(initial));
    const std::string saved = serialize_provenance(initial, recipe, first) + serialize_config(first.config);
    assert(serialize_config(parse_config(saved)) == serialize_config(first.config));
    recipe.gamma = 1.0;
    bool thrown = false;
    try {
        static_cast<void>(train_successor_features(initial, recipe));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    assert(thrown);
}

/*
{
  "責務": { "check_league": "Registry 登録、先後交換の対局、計測、開始局面の再現を確かめる" }
}
*/
void check_league() {
    kadoka::best::ParticipantRegistry registry;
    const kadoka::best::Participant registered = register_sf_gpi_participant(registry, {});
    assert(registry.find(registered.id) != nullptr);

    const std::vector<Position> openings = make_openings(2, 4, 1);
    assert(openings.size() == 2);
    assert(openings[0].to_sfen() == make_openings(2, 4, 1)[0].to_sfen());

    SuccessorFeatureGpiEngine full;
    SuccessorFeatureGpiEngine material({{SuccessorFeatureGpiConfig{}.policies}, {1.0, 0.0, 0.0}});
    MeasuredEngine measured_full(full);
    MeasuredEngine measured_material(material);
    runtime::MatchLimits limits;
    limits.black_search.node_limit = 4;
    limits.white_search.node_limit = 4;
    limits.max_plies = 12;
    const std::vector<LeagueEntrant> entrants{{make_participant("a", "1"), &measured_full},
                                              {make_participant("b", "2"), &measured_material}};
    const LeagueSummary summary = run_league(entrants, openings, limits);
    assert(summary.games == 4);
    assert(summary.illegal_outputs == 0);
    const Wdl wdl = summary.pairs.at({entrants[0].participant.id.value, entrants[1].participant.id.value});
    assert(wdl.win + wdl.draw + wdl.loss + wdl.unresolved == 4);
    assert(measured_full.calls > 0 && measured_full.node_violations == 0);
    assert(measured_full.max_us <= measured_full.total_us);
}

} // namespace

/*
{
  "責務": { "main": "学習・設定・リーグの試験を順に実行する" },
  "戻り値": { "code": "成功は 0。失敗は assert で異常終了" }
}
*/
int main() {
    check_config_text();
    check_learning();
    check_league();
    return 0;
}
