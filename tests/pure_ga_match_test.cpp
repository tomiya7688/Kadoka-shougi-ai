#include "kadoka/pure_ga/match.hpp"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {

namespace ga = kadoka::pure_ga;

// {
//   責務: [require: 条件が偽なら理由つきの例外を送出する]
// }
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [test_presets_and_selection: 全 preset が世代を進められ、未知の名前を拒否することを検証する]
// }
void test_presets_and_selection() {
    const auto schema = ga::default_schema();
    for (const auto& name : ga::reference_preset_names()) {
        auto config = ga::reference_preset(name);
        config.population_size = 8;
        auto state = ga::initialize(schema, config);
        for (int i = 0; i < 3; ++i) {
            ga::assign_fitness(state, [](const ga::Genome& g) { return g.values.front(); });
            ga::step(state, schema);
        }
        require(state.population.size() == 8, name + ": 個体数が変わりました");
    }
    bool rejected = false;
    try {
        (void)ga::reference_preset("unknown");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "未知の preset を拒否していません");
}

// {
//   責務: [test_fitness_and_promotion: 相手の強さ・罰の反映と昇格基準を検証する]
// }
void test_fitness_and_promotion() {
    const ga::FitnessWeights weights;
    ga::MatchTally strong{"a", 1900.0, 4, 0, 0};
    ga::MatchTally weak{"b", 1100.0, 4, 0, 0};
    const auto versus_strong = ga::aggregate_fitness({strong}, weights);
    require(versus_strong.fitness > ga::aggregate_fitness({weak}, weights).fitness, "相手の強さが反映されていません");
    strong.crashes = 1;
    const auto crashed = ga::aggregate_fitness({strong}, weights);
    require(crashed.fitness < versus_strong.fitness, "例外の罰がありません");

    const ga::PromotionCriteria criteria;
    require(ga::decide_promotion(versus_strong, std::nullopt, 0.0, criteria) == "promoted", "初代が昇格しません");
    require(ga::decide_promotion(crashed, std::nullopt, 1.0, criteria) == "rejected_fault", "例外個体を棄却しません");
    require(ga::decide_promotion(versus_strong, versus_strong, 0.5, criteria) == "rejected_head_to_head",
            "直接対局の基準がありません");
}

// {
//   責務: [test_training_resume: 対局で世代を進め、再開が連続実行と一致し、系譜と参加者情報を出力できることを検証する]
// }
void test_training_resume() {
    const auto schema = ga::default_schema();
    ga::TrainerConfig config;
    config.ga.population_size = 4;
    config.ga.elite_count = 1;
    config.budget = {1, 200, 24, 4, 1};
    config.criteria.min_score = 0.0;
    const auto training = ga::training_opponents();
    const auto validation = ga::validation_opponents();

    auto straight = ga::start_run(schema, config, training, validation);
    ga::train_generation(straight, schema, config, training, validation);
    const std::string saved = ga::serialize_run(straight);
    ga::train_generation(straight, schema, config, training, validation);
    auto resumed = ga::deserialize_run(saved, schema);
    require(ga::serialize_run(resumed) == saved, "保存の往復が一致しません");
    ga::train_generation(resumed, schema, config, training, validation);
    require(ga::serialize_run(resumed) == ga::serialize_run(straight), "再開が連続実行と一致しません");

    require(straight.records.size() == 2 && straight.records[0].decision == "promoted", "世代記録が不正です");
    const auto hall = ga::hall_of_fathers(straight);
    require(hall.first_champion && hall.current_champion && hall.most_descendants, "HallOfFathers が空です");
    require(ga::genealogy(straight.ga).surviving_founders >= 1, "founder がありません");
    const std::string json = ga::family_tree_json(straight, schema);
    require(json.find("kadoka.pure_ga.family_tree.v1") != std::string::npos, "系譜 JSON が不正です");

    const auto& champion = straight.ga.archive[*hall.current_champion].genome;
    require(!ga::make_champion_participant(champion, schema, config.budget).id.value.empty(), "参加者 ID が空です");

    auto changed = config;
    changed.budget.node_limit += 1;
    bool rejected = false;
    try {
        ga::train_generation(resumed, schema, changed, training, validation);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected, "設定の違いを拒否していません");
}

} // namespace

int main() {
    try {
        test_presets_and_selection();
        test_fitness_and_promotion();
        test_training_resume();
    } catch (const std::exception& e) {
        std::cerr << "pure_ga_match_test failed: " << e.what() << '\n';
        return 1;
    }
    std::cout << "pure_ga_match_test passed\n";
    return 0;
}
