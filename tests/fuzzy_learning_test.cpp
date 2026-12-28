#include "kadoka/fuzzy/archive.hpp"
#include "kadoka/fuzzy/learning.hpp"

#include <iostream>
#include <set>
#include <stdexcept>
#include <string>

namespace {

namespace fz = kadoka::fuzzy;
namespace shogi = kadoka::shogi;

// {
//   責務: [expect: 条件が偽ならテストを失敗させる],
//   引数: [condition: 条件] [message: 失敗理由]
// }
void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [make_samples: 駒得した側が勝つ30局の標本を作る],
//   戻り値: [標本]
// }
std::vector<fz::Sample> make_samples() {
    const std::vector<shogi::Position> positions = {
        shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b R 1"),
        shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w R 2"),
        shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b G 1"),
    };
    std::vector<fz::Sample> samples;
    for (int game = 0; game < 30; ++game) {
        const auto part = fz::collect_samples(positions, shogi::Color::Black, "game-" + std::to_string(game));
        samples.insert(samples.end(), part.begin(), part.end());
    }
    return samples;
}

// {
//   責務: [test_split_and_learning: 対局単位の分割と、学習が誤差を悪化させず決定的であることを検証する]
// }
void test_split_and_learning() {
    const auto split = fz::split_by_game(make_samples());
    std::set<std::string> seen;
    for (const auto* part : {&split.train, &split.validation, &split.holdout}) {
        expect(!part->empty(), "each split has games");
        std::set<std::string> games;
        for (const auto& sample : *part) {
            games.insert(sample.game_id);
        }
        for (const auto& game : games) {
            expect(seen.insert(game).second, "a game belongs to one split");
        }
    }
    const auto base = fz::initial_knowledge();
    const fz::LearningConfig config;
    const auto learned = fz::learn_parameters(base, split.train, config, "param-1");
    expect(fz::validate_knowledge(learned) && learned.kind == fz::KnowledgeKind::Parameter &&
               learned.parent == base.version,
           "learned knowledge keeps lineage");
    expect(*fz::mean_squared_error(learned, split.train) < *fz::mean_squared_error(base, split.train),
           "training loss improves");
    expect(fz::serialize_knowledge(learned) ==
               fz::serialize_knowledge(fz::learn_parameters(base, split.train, config, "param-1")),
           "learning is deterministic");
}

// {
//   責務: [test_structure: 矛盾の検出、構造改善の上限と保護、独立評価を検証する]
// }
void test_structure() {
    const auto split = fz::split_by_game(make_samples());
    auto base = fz::initial_knowledge();
    auto contradiction = base.rules[0];
    contradiction.rule.id = "contradiction";
    contradiction.rule.output_set = 0;
    contradiction.protected_rule = false;
    base.rules.push_back(contradiction);
    const auto report = fz::evaluate_knowledge(base, split.holdout);
    expect(report.conflicts == 1 && report.duplicates == 0 && report.loss && report.uncovered_ratio, "report");
    fz::LearningConfig config;
    config.max_rules = base.rules.size();
    const auto improved = fz::improve_structure(base, split.train, split.validation, config, "structure-1");
    expect(fz::validate_knowledge(improved) && improved.rules.size() <= config.max_rules, "rule limit");
    expect(*fz::mean_squared_error(improved, split.validation) < *fz::mean_squared_error(base, split.validation),
           "harmful contradiction is handled");
    for (const auto& rule : base.rules) {
        bool kept = !rule.protected_rule;
        for (const auto& after : improved.rules) {
            kept = kept || after.rule.id == rule.rule.id;
        }
        expect(kept, "protected rules are kept");
    }
}

// {
//   責務: [test_archive: 昇格条件、記録の保存復元、rollback を検証する]
// }
void test_archive() {
    fz::PromotionEvidence evidence;
    evidence.games = 100;
    evidence.score_rate = 0.6;
    evidence.candidate.loss = 0.1;
    evidence.champion.loss = 0.2;
    evidence.candidate.rule_count = 12;
    expect(fz::judge_promotion(evidence, {}) == "needs_more_games", "unset criteria never promote");
    const fz::PromotionCriteria criteria{50, 0.55, 0.0, 32, 0, 100.0};
    expect(fz::judge_promotion(evidence, criteria) == "promote", "promotes");
    evidence.score_rate = 0.5;
    expect(fz::judge_promotion(evidence, criteria) == "score_rate", "strength is required");

    fz::KnowledgeArchive archive;
    auto first = fz::initial_knowledge();
    archive.add({first, true, "initial", {}});
    auto second = first;
    second.version = "v2";
    archive.add({second, true, "promote", {"game-1", "game-2"}});
    auto third = first;
    third.version = "v3";
    archive.add({third, false, "score_rate", {"game-3"}});
    expect(archive.champion()->version == "v2", "accepted record is champion");
    expect(archive.rollback() && archive.champion()->version == first.version && !archive.rollback(), "rollback");
    const auto restored = fz::KnowledgeArchive::deserialize(archive.serialize());
    expect(restored && restored->serialize() == archive.serialize() && restored->records().size() == 3,
           "archive round trip");
    expect(!fz::KnowledgeArchive::deserialize("broken\n"), "broken archive is rejected");
}

} // namespace

// {
//   責務: [main: 学習・構造改善・archive の試験を実行する],
//   戻り値: [全て通れば0、失敗すれば1]
// }
int main() {
    try {
        test_split_and_learning();
        test_structure();
        test_archive();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
