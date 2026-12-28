#include "kadoka/dormant/dormant_ai.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace dormant = kadoka::dormant;
namespace shogi = kadoka::shogi;
namespace cma = kadoka::pure_cma_es;

/*
{
  "責務": { "check": "条件が偽ならテストを失敗させる" },
  "引数": { "condition": "検証条件", "message": "失敗理由" }
}
*/
static void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "small_recipes": "試験の時間を抑えた2世代の recipe を返す" },
  "戻り値": { "recipes": "件数を減らした既定の先頭2世代" }
}
*/
static std::vector<dormant::GenerationRecipe> small_recipes() {
    std::vector<dormant::GenerationRecipe> recipes = dormant::default_recipes();
    recipes.resize(2);
    for (auto& recipe : recipes) {
        recipe.train_positions = 30;
        recipe.holdout_positions = 10;
    }
    return recipes;
}

/*
{
  "責務": { "test_data": "特徴の次元、データの再現性、holdout の独立性を検証する" }
}
*/
static void test_data() {
    check(dormant::shogi_features(shogi::Position::startpos()) == std::vector<double>(dormant::kShogiFeatureCount, 0.0),
          "初期局面の特徴が対称でない");
    const auto recipe = small_recipes().front();
    const auto first = dormant::make_generation_data(recipe);
    const auto second = dormant::make_generation_data(recipe);
    check(first.train.size() == 30 && first.holdout.size() == 10, "件数が recipe と違う");
    for (std::size_t i = 0; i < first.train.size(); ++i) {
        check(first.train[i].features == second.train[i].features && first.train[i].target == second.train[i].target,
              "データが再現しない");
    }
    check(dormant::default_recipes().size() == 3, "既定の世代数が違う");
    check(dormant::make_generation_data(dormant::default_recipes()[2]).train.size() == 200,
          "戦型の開始局面からデータを作れない");
}

/*
{
  "責務": { "test_training_and_model": "ablation の同予算・所有の有無・モデルの往復と版の拒否を検証する" }
}
*/
static void test_training_and_model() {
    const auto recipes = small_recipes();
    const auto full = dormant::train_generations({}, recipes, dormant::Variant::full);
    for (const auto variant : {dormant::Variant::no_isolation, dormant::Variant::no_distill,
                               dormant::Variant::no_replay, dormant::Variant::pure}) {
        const auto other = dormant::train_generations({}, recipes, variant);
        check(other.update_steps == full.update_steps, "ablation の更新回数が違う");
        const bool owns = std::any_of(other.model.owner.begin(), other.model.owner.end(),
                                      [](std::uint32_t owner) { return owner != 0; });
        check(owns == (variant == dormant::Variant::no_distill || variant == dormant::Variant::no_replay),
              "所有の有無が種類と違う");
    }
    check(full.forgetting.size() == 2 && full.holdout_mse.back().size() == 2, "忘却量の件数が違う");
    check(full.replay_bytes > 0, "再生のメモリが0");

    const std::string text = dormant::serialize_model(full.model);
    const auto restored = dormant::deserialize_model(text);
    check(dormant::serialize_model(restored) == text, "モデルが往復しない");
    std::string broken = text;
    broken.replace(broken.find(".v1"), 3, ".v9");
    bool rejected = false;
    try {
        (void)dormant::deserialize_model(broken);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "版の違うモデルを拒否しない");
}

/*
{
  "責務": { "test_engine_and_league": "Engine の合法 fallback・中断・上限、先後交換の測定、League 登録を検証する" }
}
*/
static void test_engine_and_league() {
    const auto model = dormant::train_generations({}, small_recipes(), dormant::Variant::full).model;
    dormant::DormantEngine engine(model);
    const shogi::Position start = shogi::Position::startpos();
    const auto is_legal = [&start](const shogi::Move& move) {
        for (const shogi::Move& legal : shogi::generate_legal_moves(start)) {
            if (legal.from == move.from && legal.to == move.to && legal.promote == move.promote) {
                return true;
            }
        }
        return false;
    };
    shogi::SearchLimits limits;
    limits.depth_limit = 2;
    check(is_legal(engine.search(start, limits).best_move), "合法手を返さない");
    engine.request_cancel();
    const auto cancelled = engine.search(start, limits);
    check(is_legal(cancelled.best_move) && cancelled.info.find("cancel") != std::string::npos,
          "中断で合法な fallback を返さない");
    engine.clear_cancel();
    limits.node_limit = 1;
    check(is_legal(engine.search(start, limits).best_move), "ノード上限で合法手を返さない");

    dormant::MeasureConfig config;
    config.pairs = 1;
    config.budget.depth = 1;
    config.budget.max_plies = 12;
    const auto opponent = cma::make_fixed_opponent();
    const auto measured = dormant::measure_against(engine, *opponent, config);
    check(measured.stats.games == 2 && measured.stats.a_illegal == 0 && measured.moves > 0, "測定が不正");

    const std::vector<cma::LeagueEntrant> entrants = {
        {dormant::make_dormant_participant(model, config.budget), &engine},
        {cma::make_fixed_opponent_participant(config.budget), opponent.get()}};
    const auto run = cma::run_league(entrants, {}, config.budget, 4);
    check(!run.games.empty(), "League の対局が無い");
    check(run.registry_text.find(entrants.front().participant.id.value) != std::string::npos, "Registry に無い");
}

int main() {
    try {
        test_data();
        test_training_and_model();
        test_engine_and_league();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_dormant_ai_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_dormant_ai_test passed\n";
    return 0;
}
