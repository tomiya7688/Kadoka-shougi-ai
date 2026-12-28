// {
//   責務: [対局単位の分割、重み学習、構造候補の制約、archiveの往復、昇格とrollbackを検証する],
//   依存: [kadoka_shogi_elder_piyoru]
// }

#include "kadoka/fuzzy/piyoru_knowledge.hpp"

#include <cstdlib>
#include <iostream>
#include <set>

namespace {

namespace piyoru = kadoka::fuzzy::piyoru;

// {
//   責務: [check: 条件が偽なら内容を出して失敗終了する],
//   引数: [condition: 期待する条件] [message: 内容]
// }
void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

} // namespace

// {
//   責務: [main: 各検証を順に実行する],
//   戻り値: [成功なら0]
// }
int main() {
    std::vector<piyoru::Sample> samples;
    for (int game = 0; game < 30; ++game) {
        const double material = (game % 3) * 0.3 + 0.2;
        std::vector<std::optional<double>> values(piyoru::kFeatureCount, 0.5);
        values[piyoru::kMaterialBalance] = material;
        values[piyoru::kActivityBalance] = material;
        samples.push_back({"g" + std::to_string(game), values, material > 0.5 ? 1.0 : material < 0.5 ? 0.0 : 0.5});
    }
    const auto split = piyoru::split_by_game(samples);
    check(split.train.size() + split.validation.size() + split.test.size() == samples.size(), "split size");
    std::set<std::string> ids;
    for (const auto* part : {&split.train, &split.validation, &split.test}) {
        check(!part->empty(), "non-empty split");
        for (const auto& sample : *part) {
            check(ids.insert(sample.game_id).second, "no leak");
        }
    }

    const auto base = piyoru::initial_rule_set();
    const auto mse = [&](const piyoru::RuleSet& set, const std::vector<piyoru::Sample>& data) {
        return *piyoru::mean_squared_error(set, data, piyoru::InferenceKind::mamdani);
    };
    const auto tuned = piyoru::tune_parameters(base, split.train, {});
    check(mse(tuned, split.train) < mse(base, split.train), "training improves");
    check(tuned.rules.size() == base.rules.size(), "structure unchanged");
    for (const auto& rule : tuned.rules) {
        check(rule.rule.weight >= 0.0 && rule.rule.weight <= 1.0, "weight bounds");
    }

    check(piyoru::inspect_structure(base).contradictions.empty(), "initial rules consistent");
    auto broken = base;
    broken.rules.push_back(base.rules[0]);
    broken.rules.back().rule.id = "copy";
    check(piyoru::inspect_structure(broken).duplicates.size() == 1, "duplicate detected");
    broken.rules.back().rule.output_set = 0;
    check(piyoru::inspect_structure(broken).contradictions.size() == 1, "contradiction detected");

    for (const auto& candidate : piyoru::propose_structures(base, base.rules.size())) {
        std::size_t protected_count = 0;
        for (const auto& rule : candidate.rules) {
            protected_count += rule.protected_rule ? 1 : 0;
        }
        check(candidate.rules.size() <= base.rules.size() && protected_count == 4, "complexity and protection");
    }

    piyoru::KnowledgeArchive archive;
    const auto rejected = piyoru::improve_structure(base, split, 20, 1.0, 0, archive);
    check(rejected.version == base.version && !archive.entries().back().accepted, "gain not reached");
    const auto text = piyoru::serialize_archive(archive);
    check(piyoru::serialize_archive(piyoru::deserialize_archive(text)) == text, "archive round trip");
    bool threw = false;
    try {
        (void)piyoru::deserialize_archive(text.substr(0, text.size() - 4));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "truncated archive rejected");

    kadoka::best::GateInput gate;
    gate.champion.model = {"elder_piyoru", "1"};
    gate.champion.games = 10;
    gate.champion.draws = 10;
    gate.candidate = gate.champion;
    gate.candidate.model.id = "elder_piyoru_g2";
    gate.candidate.draws = 0;
    gate.candidate.wins = 10;
    gate.candidate.rating = 1600.0;
    gate.thresholds.min_games_champion = 10;
    gate.thresholds.min_games_candidate = 10;
    gate.thresholds.min_score_rate = 0.55;
    gate.policy.require_safety_metrics = false;
    piyoru::ChampionLine line(1);
    check(!line.rollback() && line.apply(2, gate) && line.champion() == 2, "promote");
    check(line.rollback() && line.champion() == 1, "rollback");
    gate.candidate.wins = 0;
    gate.candidate.losses = 10;
    check(!line.apply(3, gate) && line.champion() == 1, "keep champion");
    return 0;
}
