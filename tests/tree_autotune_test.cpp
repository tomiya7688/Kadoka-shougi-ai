#include "kadoka/model_registry/model_registry.hpp"
#include "kadoka/tree_autotune/negai_model_hub.hpp"
#include "kadoka/tree_autotune/tree_autotune.hpp"
#include "kadoka/tree_training/negai_package.hpp"
#include "kadoka/tree_training/recipe_link.hpp"
#include "kadoka/tree_training/tree_training_base.hpp"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

using kadoka::tree_autotune::run_tree_autotune;
using kadoka::tree_autotune::source_weights_of;
using kadoka::tree_autotune::TreeAutotuneReport;
using kadoka::tree_autotune::TreeAutotuneSpec;
using kadoka::tree_autotune::TreeCandidate;
using kadoka::tree_training::generate_self_play_games;
using kadoka::tree_training::NegaiPackageSpec;
using kadoka::tree_training::SelfPlayConfig;
using kadoka::tree_training::TreeTrainingBaseModel;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_learned_model: 固定の seed の自己対局を取り込んだ木を作る],
//   処理: [1: 自己対局を生成する] [2: 木へ取り込む],
//   引数: [なし],
//   戻り値: [model: 学習済みの木],
//   副作用: [なし],
//   エラー: [取り込みに失敗したら例外]
// }
TreeTrainingBaseModel make_learned_model() {
    SelfPlayConfig config;
    config.seed = 21;
    config.games = 10;
    config.max_plies = 30;
    config.dataset_id = "autotune_self_v1";
    config.game_id_prefix = "a";
    TreeTrainingBaseModel model;
    model.learn_games(generate_self_play_games(config));
    return model;
}

// {
//   責務: [make_spec: 自動チューニングの試験用の条件を作る],
//   処理: [1: 候補数・seed・比較条件を固定する] [2: 昇格条件を引数の値にする],
//   引数: [min_score_rate: 昇格に必要な得点率] [min_rating_margin: 昇格に必要な rating 差],
//   戻り値: [spec: 条件],
//   副作用: [なし],
//   エラー: [なし]
// }
TreeAutotuneSpec make_spec(double min_score_rate, double min_rating_margin) {
    TreeAutotuneSpec spec;
    spec.seed = 5;
    spec.candidates = 3;
    spec.plan.seed = 9;
    spec.plan.pairs = 2;
    spec.plan.max_plies = 30;
    spec.min_games = 0;
    spec.min_score_rate = min_score_rate;
    spec.min_rating_margin = min_rating_margin;
    return spec;
}

// {
//   責務: [test_autotune_is_reproducible: 同じ条件の自動チューニングは同じ候補と目的値になり、候補数が一致する],
//   処理: [1: 同じ条件で2回実行する] [2: 候補と目的値の一致を確かめる] [3: 最良の添字が範囲内か確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が破れたら例外]
// }
void test_autotune_is_reproducible() {
    const TreeTrainingBaseModel model = make_learned_model();
    const TreeCandidate champion{};
    const TreeAutotuneSpec spec = make_spec(0.5, 0.0);

    const TreeAutotuneReport a = run_tree_autotune(model, champion, spec);
    const TreeAutotuneReport b = run_tree_autotune(model, champion, spec);
    require(a.candidates.size() == 3 && a.objectives.size() == 3, "candidate count must match the spec");
    require(a.objectives == b.objectives, "objectives must be reproducible");
    require(a.best_index.has_value() && *a.best_index < a.candidates.size(), "best index must be in range");
    require(a.best_comparison.games == 4, "best comparison must play pairs times two games");
    require(a.tuning_state_json.find("\"random_search\"") != std::string::npos, "tuning state must name the optimizer");
    require(!a.gate_decision_json.empty(), "gate decision must be recorded");
}

// {
//   責務: [test_gate_promotes_or_rejects: 昇格条件の厳しさに応じて評価ゲートが promote と reject を分ける],
//   処理: [1: 到達不能な得点率の条件で、昇格しないことを確かめる] [2: 緩い条件で、最良候補が昇格することを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が破れたら例外]
// }
void test_gate_promotes_or_rejects() {
    const TreeTrainingBaseModel model = make_learned_model();
    const TreeCandidate champion{};

    const TreeAutotuneReport strict = run_tree_autotune(model, champion, make_spec(1.0, 1.0e9));
    require(!strict.promoted, "an unreachable score rate must reject the candidate");

    const TreeAutotuneReport lenient = run_tree_autotune(model, champion, make_spec(0.0, -1.0e9));
    require(lenient.promoted, "a lenient gate must promote the best candidate");
}

// {
//   責務: [test_empty_candidates_and_package: 候補が0件なら昇格しない。チューニング結果は配布パッケージへ書け、Model Hub に登録できる],
//   処理: [1: 候補0件で最良が無いことを確かめる] [2: 結果を配布パッケージへ書く] [3: Model Hub へ登録し、重複を拒否する],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [一時ディレクトリを作って消す],
//   エラー: [条件が破れたら例外]
// }
void test_empty_candidates_and_package() {
    const TreeTrainingBaseModel model = make_learned_model();
    const TreeCandidate champion{};
    TreeAutotuneSpec empty_spec = make_spec(0.5, 0.0);
    empty_spec.candidates = 0;
    const TreeAutotuneReport none = run_tree_autotune(model, champion, empty_spec);
    require(!none.best_index.has_value() && !none.promoted, "no candidates must not promote");

    const TreeAutotuneReport report = run_tree_autotune(model, champion, make_spec(0.0, -1.0e9));
    const auto root = std::filesystem::temp_directory_path() / "kadoka_tree_autotune_test";
    std::filesystem::remove_all(root);
    const auto package = root / "package";

    NegaiPackageSpec spec;
    spec.recipe_id = "autotune_recipe_v1";
    kadoka::shogi::training::TrainingSourceWeights sources{};
    sources.self = 1.0;
    spec.recipe_json = kadoka::tree_training::make_negai_recipe_json({{"autotune_self_v1", "rev_autotune", 1.0}},
                                                                     sources, "{\"policy\":\"autotune\"}", 1);
    spec.uct_exploration = champion.uct_exploration;
    spec.puct_exploration = champion.puct_exploration;
    spec.tuning_state_json = report.tuning_state_json;
    spec.evaluation_json = report.gate_decision_json;
    kadoka::tree_training::write_negai_package(package, model, spec);

    std::ifstream tuning(package / "tuning_state.json");
    std::stringstream tuning_text;
    tuning_text << tuning.rdbuf();
    require(tuning_text.str().find("\"completed\"") != std::string::npos, "package must hold the tuning result");

    kadoka::model_registry::LocalModelRegistry registry(root / "hub");
    const auto manifest = kadoka::tree_autotune::register_negai_package(registry, package, "v1");
    require(manifest.model_id == "kadoka.shogi.negai_no_taiju", "model id must be the official id");
    require(manifest.artifact_sha256.size() == 64, "artifact digest must be SHA-256");

    bool rejected = false;
    try {
        kadoka::tree_autotune::register_negai_package(registry, package, "v1");
    } catch (const std::exception&) {
        rejected = true;
    }
    require(rejected, "duplicate model version must be rejected");

    const auto weights = source_weights_of(TreeCandidate{1.0, 2.0, 0.5, 0.25});
    require(weights[0] == 1.0 && weights[1] == 0.5 && weights[2] == 0.25, "source weights must follow the candidate");
    std::filesystem::remove_all(root);
}

} // namespace

int main() {
    try {
        test_autotune_is_reproducible();
        test_gate_promotes_or_rejects();
        test_empty_candidates_and_package();
    } catch (const std::exception& error) {
        std::cerr << "tree_autotune_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "tree_autotune_test passed\n";
    return 0;
}
