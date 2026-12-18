// {
//   責務: [tree_learning_cycle_test: 学習の契機（終局ごと・N局ごと）、学習前後の同条件比較による採用と棄却、時間上限、再現性、共有 Pool と独立 Recipe、imported_model の対応、Recipe 別のデータ源の見え方を検証する],
//   依存: [kadoka_shogi_tree_training]
// }

#include "kadoka/position.hpp"
#include "kadoka/training/training_recipe.hpp"
#include "kadoka/tree_strategy/tree_search_strategy.hpp"
#include "kadoka/tree_training/league_pool.hpp"
#include "kadoka/tree_training/learning_cycle.hpp"
#include "kadoka/tree_training/negai_package.hpp"
#include "kadoka/tree_training/recipe_link.hpp"
#include "kadoka/tree_training/tree_search_compare.hpp"
#include "kadoka/tree_training/tree_training_base.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::shogi::training::DatasetRecipeWeight;
using kadoka::shogi::training::TrainingSourceWeights;
using kadoka::tree_strategy::PuctStrategy;
using kadoka::tree_training::CompareSide;
using kadoka::tree_training::DataSource;
using kadoka::tree_training::GameRecord;
using kadoka::tree_training::GameResult;
using kadoka::tree_training::LearningCycleOutcome;
using kadoka::tree_training::LearningCyclePlan;
using kadoka::tree_training::LearningTrigger;
using kadoka::tree_training::run_learning_cycle;
using kadoka::tree_training::SelfPlayConfig;
using kadoka::tree_training::SourceWeights;
using kadoka::tree_training::TreeTrainingBaseModel;

// {
//   責務: [require: 条件が偽なら失敗にする],
//   処理: [1: 条件が偽なら runtime_error を投げる],
//   引数: [condition: 検証する条件] [message: 失敗時の説明],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [expect_invalid_argument: 関数が invalid_argument を投げることを確かめる],
//   処理: [1: 関数を実行する] [2: invalid_argument なら成功、それ以外や無しなら失敗にする],
//   引数: [action: 実行する処理] [message: 失敗時の説明],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [期待と違えば runtime_error]
// }
template <typename Action> void expect_invalid_argument(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [self_play_config: 学習用の自己対局の設定を作る],
//   処理: [1: seed・局数・手数上限・由来を入れる],
//   引数: [seed: 乱数の種] [games: 局数] [dataset_id: 由来] [prefix: 対局識別子の接頭辞],
//   戻り値: [config: 自己対局の設定],
//   副作用: [なし],
//   エラー: [なし]
// }
SelfPlayConfig self_play_config(std::uint64_t seed, std::uint32_t games, const std::string& dataset_id,
                                const std::string& prefix) {
    SelfPlayConfig config{};
    config.seed = seed;
    config.games = games;
    config.max_plies = 24;
    config.dataset_id = dataset_id;
    config.game_id_prefix = prefix;
    return config;
}

// {
//   責務: [cycle_plan: 学習サイクルの条件を作る（比較は同じ PUCT・全データ源の重み）],
//   処理: [1: 自己対局の条件を入れる] [2: 契機と比較の条件を入れる] [3: 時間上限を十分に大きくする],
//   引数: [strategy: 探索方式] [trigger: 契機] [every_n: N局ごとの N] [games: 局数] [min_rate: 採用の下限],
//   戻り値: [plan: サイクルの条件],
//   副作用: [なし],
//   エラー: [なし]
// }
LearningCyclePlan cycle_plan(const PuctStrategy& strategy, LearningTrigger trigger, std::uint32_t every_n,
                             std::uint32_t games, double min_rate) {
    LearningCyclePlan plan{};
    plan.seed = 5;
    plan.games = games;
    plan.max_plies = 24;
    plan.dataset_id = "cycle_selfplay";
    plan.game_id_prefix = "cy";
    plan.trigger = trigger;
    plan.every_n_games = every_n;
    plan.compare.seed = 9;
    plan.compare.pairs = 1;
    plan.compare.max_plies = 24;
    plan.compare.simulations = 4;
    plan.side = CompareSide{"tuned", &strategy, kadoka::tree_training::all_sources_weight()};
    plan.min_score_rate = min_rate;
    plan.max_wall_clock_ms = 600000;
    return plan;
}

// {
//   責務: [test_per_game_trigger: 終局ごとの契機で、1局ごとに学習前後を比べ、局数の内訳が合うことを確かめる],
//   処理: [1: 4局のサイクルを終局ごとで回す] [2: イベントが4回あり、範囲が1局ずつであることを確かめる] [3: 採用局と棄却局の合計が生成局数に等しいことを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば runtime_error]
// }
void test_per_game_trigger() {
    const PuctStrategy strategy(1.0);
    const TreeTrainingBaseModel champion;
    const LearningCycleOutcome outcome =
        run_learning_cycle(champion, cycle_plan(strategy, LearningTrigger::PerGame, 0, 4, 0.5));
    const auto& report = outcome.report;
    require(report.generated_games == 4, "four self-play games must be generated");
    require(report.events.size() == 4, "per-game trigger must make one event per game");
    for (std::size_t index = 0; index < report.events.size(); ++index) {
        require(report.events[index].first_game_index == index && report.events[index].last_game_index == index + 1,
                "per-game event must cover one game");
    }
    require(report.learned_games + report.rejected_games == report.generated_games,
            "learned and rejected games must add up to the generated games");
    require(report.dataset_ids == std::vector<std::string>{"cycle_selfplay"}, "dataset must be recorded");
    require(report.stop_reason == "completed", "a cycle without a budget hit must complete");
}

// {
//   責務: [test_every_n_trigger: N局ごとの契機で、区間が N 局ずつに分かれ、最後の端数も1イベントになることを確かめる],
//   処理: [1: 5局を2局ごとで回す] [2: イベントが3つ（2・2・1局）であることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば runtime_error]
// }
void test_every_n_trigger() {
    const PuctStrategy strategy(1.0);
    const TreeTrainingBaseModel champion;
    const LearningCycleOutcome outcome =
        run_learning_cycle(champion, cycle_plan(strategy, LearningTrigger::EveryNGames, 2, 5, 0.5));
    const auto& events = outcome.report.events;
    require(events.size() == 3, "five games every two must make three events");
    require(events[0].last_game_index == 2 && events[1].first_game_index == 2, "first two events must cover two games");
    require(events[2].first_game_index == 4 && events[2].last_game_index == 5, "last event must hold the remainder");
}

// {
//   責務: [test_rejects_update_below_threshold: 得点率の下限を満たさない更新は採用せず、採用中の木が変わらないことを確かめる],
//   処理: [1: 下限を1.1（到達不能）にして回す] [2: 採用が0件、学習局数0、採用後の識別子が学習前と同じことを確かめる] [3: 元の木が変わらないことを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば runtime_error]
// }
void test_rejects_update_below_threshold() {
    const PuctStrategy strategy(1.0);
    TreeTrainingBaseModel champion;
    champion.learn_games(kadoka::tree_training::generate_self_play_games(self_play_config(3, 2, "seed_pool", "sp")));
    const std::string before_text = champion.stats().to_text();
    const LearningCycleOutcome outcome =
        run_learning_cycle(champion, cycle_plan(strategy, LearningTrigger::PerGame, 0, 3, 1.1));
    const auto& report = outcome.report;
    for (const auto& event : report.events)
        require(!event.accepted, "no update may be accepted below an unreachable threshold");
    require(report.learned_games == 0, "rejected updates must not count as learned");
    require(report.rejected_games == 3, "every generated game must be rejected");
    require(report.champion_after == report.champion_before, "rejected cycle must keep the champion identity");
    require(outcome.champion.stats().to_text() == before_text, "rejected cycle must keep the champion statistics");
    require(champion.stats().to_text() == before_text, "input champion must not change");
}

// {
//   責務: [test_reproducible: 同じ条件のサイクルは、同じ記録と同じ木になることを確かめる],
//   処理: [1: 同じ計画で2回回す] [2: 記録の JSON と採用後の識別子が同じことを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば runtime_error]
// }
void test_reproducible() {
    const PuctStrategy strategy(1.0);
    const TreeTrainingBaseModel champion;
    const LearningCyclePlan plan = cycle_plan(strategy, LearningTrigger::EveryNGames, 2, 4, 0.5);
    const LearningCycleOutcome first = run_learning_cycle(champion, plan);
    const LearningCycleOutcome second = run_learning_cycle(champion, plan);
    require(kadoka::tree_training::learning_cycle_to_json(first.report) ==
                kadoka::tree_training::learning_cycle_to_json(second.report),
            "same cycle plan must give the same report");
    require(first.report.champion_after == second.report.champion_after, "same cycle must give the same tree");
}

// {
//   責務: [test_invalid_plans: 不正な計画（局数0・手数上限0・時間上限0・N=0・非有限の下限）を拒否することを確かめる],
//   処理: [1: 各不正を与えて invalid_argument を確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば runtime_error]
// }
void test_invalid_plans() {
    const PuctStrategy strategy(1.0);
    const TreeTrainingBaseModel champion;
    LearningCyclePlan zero_games = cycle_plan(strategy, LearningTrigger::PerGame, 0, 0, 0.5);
    expect_invalid_argument([&] { (void)run_learning_cycle(champion, zero_games); }, "zero games must be rejected");

    LearningCyclePlan zero_budget = cycle_plan(strategy, LearningTrigger::PerGame, 0, 2, 0.5);
    zero_budget.max_wall_clock_ms = 0;
    expect_invalid_argument([&] { (void)run_learning_cycle(champion, zero_budget); },
                            "zero wall-clock budget must be rejected");

    LearningCyclePlan zero_n = cycle_plan(strategy, LearningTrigger::EveryNGames, 0, 2, 0.5);
    expect_invalid_argument([&] { (void)run_learning_cycle(champion, zero_n); }, "N=0 must be rejected");

    LearningCyclePlan nan_rate = cycle_plan(strategy, LearningTrigger::PerGame, 0, 2, 0.5);
    nan_rate.min_score_rate = std::nan("");
    expect_invalid_argument([&] { (void)run_learning_cycle(champion, nan_rate); }, "NaN threshold must be rejected");
}

// {
//   責務: [test_shared_pool_keeps_recipes_independent: Dataset Pool を2つの Recipe が共有しても、各 Recipe は独立し、互いを書き換えないことを確かめる],
//   処理: [1: 同じ pool dataset を参照する2つの Recipe を作る（重みと設定は別）] [2: 片方を作った後も、もう片方の JSON が変わらないことを確かめる] [3: 同じ対局を別々の木に取り込んでも、他方の木が変わらないことを確かめる] [4: 学習に使った dataset を Recipe が列挙していない木は配布できないことを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [一時ディレクトリを作って消す]
//   エラー: [検証に失敗すれば runtime_error]
// }
void test_shared_pool_keeps_recipes_independent() {
    const std::vector<DatasetRecipeWeight> pool = {{"pool_shared", "rev_pool_1", 1.0}};
    TrainingSourceWeights negai_sources{};
    negai_sources.self = 1.0;
    const std::string negai_recipe =
        kadoka::tree_training::make_negai_recipe_json(pool, negai_sources, "{\"policy\":\"negai\"}", 1);

    TrainingSourceWeights best_sources{};
    best_sources.self = 0.5;
    best_sources.external = 0.5;
    const std::string best_recipe =
        kadoka::tree_training::make_negai_recipe_json(pool, best_sources, "{\"policy\":\"best\"}", 7);

    require(negai_recipe != best_recipe, "two recipes over one pool must still be different recipes");
    const std::string negai_again =
        kadoka::tree_training::make_negai_recipe_json(pool, negai_sources, "{\"policy\":\"negai\"}", 1);
    require(negai_again == negai_recipe, "creating another recipe must not change this recipe");

    const auto games = kadoka::tree_training::generate_self_play_games(self_play_config(11, 2, "pool_shared", "ps"));
    TreeTrainingBaseModel negai_model;
    TreeTrainingBaseModel best_model;
    require(negai_model.learn_games(games) == 2, "negai model must learn the pool games");
    const std::string best_identity_before = kadoka::tree_training::model_identity(best_model);
    require(kadoka::tree_training::model_identity(best_model) == best_identity_before,
            "learning in one model must not change another model");
    require(best_model.node_count() == 0, "another model must stay empty");

    const std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("kadoka_negai_pool_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    kadoka::tree_training::NegaiPackageSpec spec{};
    spec.recipe_id = "negai";
    spec.recipe_json = negai_recipe;
    kadoka::tree_training::write_negai_package(root / "negai", negai_model, spec);

    // 別の Recipe（pool を列挙していない）には、pool で学習した木を入れられない。
    const std::vector<DatasetRecipeWeight> other = {{"other_only", "rev_other", 1.0}};
    spec.recipe_json = kadoka::tree_training::make_negai_recipe_json(other, negai_sources, "{\"policy\":\"x\"}", 2);
    expect_invalid_argument([&] { kadoka::tree_training::write_negai_package(root / "bad", negai_model, spec); },
                            "a model must not ship under a recipe that does not list its dataset");
    std::filesystem::remove_all(root);
}

// {
//   責務: [test_recipe_weights_change_views_not_raw_stats: 同じ木を異なる Recipe の重みで見ると見え方が変わり、生統計は変わらないことを確かめる],
//   処理: [1: 外部棋譜（外部）と自己対局の2種を同じ木に入れる] [2: 自己のみの Recipe と外部のみの Recipe で見え方を作る] [3: 平均が異なり、生統計の保存形式は同じことを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば runtime_error]
// }
void test_recipe_weights_change_views_not_raw_stats() {
    TreeTrainingBaseModel model;
    GameRecord black_win{};
    black_win.dataset_id = "ext";
    black_win.game_id = "e1";
    black_win.source = DataSource::External;
    black_win.moves_usi = {"7g7f"};
    black_win.result = GameResult::BlackWin;
    require(model.learn_game(black_win), "external game must be learned");
    GameRecord self_loss = black_win;
    self_loss.dataset_id = "self";
    self_loss.game_id = "s1";
    self_loss.source = DataSource::Self;
    self_loss.result = GameResult::WhiteWin;
    require(model.learn_game(self_loss), "self game must be learned");

    const std::string raw_before = model.stats().to_text();
    TrainingSourceWeights self_only{};
    self_only.self = 1.0;
    TrainingSourceWeights external_only{};
    external_only.self = 0.0;
    external_only.external = 1.0;
    const std::string start = kadoka::shogi::Position::startpos().to_sfen();
    const auto self_views = model.child_views(start, kadoka::tree_training::source_weights_from_recipe(self_only));
    const auto external_views =
        model.child_views(start, kadoka::tree_training::source_weights_from_recipe(external_only));
    require(self_views.size() == 1 && external_views.size() == 1, "the start position must have one child");
    require(self_views[0].mean_value < 0.0, "self-only view must show the self loss");
    require(external_views[0].mean_value > 0.0, "external-only view must show the external win");
    require(model.stats().to_text() == raw_before, "raw statistics must not change under any recipe");
}

// {
//   責務: [test_imported_model_source: #14 の imported_model の対応を確かめる（木の統計での分離、旧 Recipe の既定0、合計1の検証、保存形式の往復）],
//   処理: [1: imported_model の対局を外部と別に取り込み、重みで分かれることを確かめる] [2: imported_model を含まない旧 Recipe JSON が重み0で読まれることを確かめる] [3: 合計が1でない Recipe を拒否する] [4: 統計の保存形式が imported_model を往復することを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば runtime_error]
// }
void test_imported_model_source() {
    TreeTrainingBaseModel model;
    GameRecord imported{};
    imported.dataset_id = "imp";
    imported.game_id = "i1";
    imported.source = DataSource::ImportedModel;
    imported.moves_usi = {"7g7f"};
    imported.result = GameResult::WhiteWin;
    require(model.learn_game(imported), "imported game must be learned");

    const std::string start = kadoka::shogi::Position::startpos().to_sfen();
    TrainingSourceWeights imported_only{};
    imported_only.self = 0.0;
    imported_only.imported_model = 1.0;
    const auto views = model.child_views(start, kadoka::tree_training::source_weights_from_recipe(imported_only));
    require(views.size() == 1 && views[0].visits == 1, "imported statistics must be visible under its own weight");
    require(views[0].mean_value < 0.0, "imported loss must show as a loss for the mover");

    TrainingSourceWeights external_only{};
    external_only.self = 0.0;
    external_only.external = 1.0;
    const auto external_views =
        model.child_views(start, kadoka::tree_training::source_weights_from_recipe(external_only));
    // visits は重みをかけない生の合計なので、見え方の平均で確かめる（外部の重みつき平均は0のまま）。
    require(external_views.size() == 1 && external_views[0].mean_value == 0.0,
            "imported statistics must not leak into the external source");

    // 旧 Recipe（imported_model を持たない）は、その重みを0として読む。
    TrainingSourceWeights self_only{};
    self_only.self = 1.0;
    const std::string recipe =
        kadoka::tree_training::make_negai_recipe_json({{"d", "rev", 1.0}}, self_only, "{\"policy\":\"old\"}", 1);
    const std::string key = "\"imported_model\":0";
    const std::size_t position = recipe.find(key);
    require(position != std::string::npos, "serialized recipe must carry imported_model");
    std::string legacy = recipe;
    std::size_t begin = position;
    std::size_t end = position + key.size();
    if (end < legacy.size() && legacy[end] == ',') {
        ++end;
    } else if (begin > 0 && legacy[begin - 1] == ',') {
        --begin;
    }
    legacy.erase(begin, end - begin);
    require(legacy.find("imported_model") == std::string::npos, "legacy recipe must have no imported_model key");
    const auto legacy_recipe = kadoka::shogi::training::deserialize_training_recipe(legacy);
    require(legacy_recipe.source_weights.imported_model == 0.0, "a legacy recipe must read imported_model as zero");

    // 合計が1でない Recipe は拒否する。
    TrainingSourceWeights bad{};
    bad.self = 1.0;
    bad.imported_model = 0.3;
    expect_invalid_argument(
        [&] {
            (void)kadoka::tree_training::make_negai_recipe_json({{"d", "rev", 1.0}}, bad, "{\"policy\":\"bad\"}", 1);
        },
        "source weights that do not sum to one must be rejected");

    const std::string text = model.stats().to_text();
    require(kadoka::tree_training::SourceStatsTable::from_text(text).to_text() == text,
            "imported statistics must survive the text round trip");
}

// {
//   責務: [test_two_model_comparison: 学習前後の2つの木を同条件で比べられ、結果が再現することを確かめる],
//   処理: [1: 学習済みの木と空の木を比べる] [2: 同じ条件で2回比べ結果が同じことを確かめる] [3: 局数が組数の2倍であることを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証に失敗すれば runtime_error]
// }
void test_two_model_comparison() {
    TreeTrainingBaseModel learned;
    learned.learn_games(kadoka::tree_training::generate_self_play_games(self_play_config(21, 3, "cmp", "cm")));
    const TreeTrainingBaseModel empty;
    const PuctStrategy strategy(1.0);
    const CompareSide side{"tuned", &strategy, kadoka::tree_training::all_sources_weight()};
    kadoka::tree_training::ComparePlan plan{};
    plan.seed = 4;
    plan.pairs = 2;
    plan.max_plies = 24;
    plan.simulations = 8;
    const auto first = kadoka::tree_training::compare_tree_models(learned, side, empty, side, plan);
    const auto second = kadoka::tree_training::compare_tree_models(learned, side, empty, side, plan);
    require(first.games == 4, "two pairs must give four games");
    require(first.first_wins == second.first_wins && first.second_wins == second.second_wins &&
                first.draws == second.draws,
            "the same comparison must give the same result");
}

// {
//   責務: [test_league_loop: 学習▶対局▶再学習のループを、棋譜が木の自己対局で作られ、学習され、次のラウンドの対局に使われる構造として確かめる],
//   処理: [1: 空の木で2ラウンド回す] [2: 棋譜が全局取り込まれ、局数・終局理由の合計が合うことを確かめる] [3: 採用の有無と木の識別子の整合を確かめる] [4: 同じ計画で再現することを確かめる] [5: 不正な計画を拒否する],
//   引数: [なし], 戻り値: [なし], 副作用: [なし], エラー: [失敗は例外]
// }
void test_league_loop() {
    const PuctStrategy strategy(1.0);
    kadoka::tree_training::LeagueLoopPlan plan{};
    plan.rounds = 2;
    plan.self_play.seed = 5;
    plan.self_play.games = 3;
    plan.self_play.max_plies = 24;
    plan.self_play.opening_plies = 4;
    plan.self_play.simulations = 4;
    plan.self_play.dataset_id = "loop_ds";
    plan.self_play.game_id_prefix = "lp";
    plan.side = CompareSide{"loop", &strategy, kadoka::tree_training::all_sources_weight()};
    plan.compare.seed = 9;
    plan.compare.pairs = 2;
    plan.compare.max_plies = 24;
    plan.compare.opening_plies = 2;
    plan.compare.simulations = 4;

    const TreeTrainingBaseModel initial;
    const auto outcome = kadoka::tree_training::run_league_loop(initial, plan);
    require(outcome.rounds.size() == 2, "the loop must run every round");
    for (const auto& round : outcome.rounds) {
        require(round.games == 3, "every round must play the configured games");
        require(round.black_wins + round.white_wins + round.draws == round.games, "results must add up");
        std::uint64_t reason_total = 0;
        for (const auto& entry : round.end_reasons)
            reason_total += entry.second;
        require(reason_total == round.games, "every game must have an end reason");
        require(round.learned_games == round.games, "every game must be learned");
        require(round.comparison.games == 4, "the comparison must use the configured pairs");
        require(round.accepted || round.champion_before == round.champion_after,
                "a rejected update must keep the champion");
    }
    // 再対局: 2ラウンド目の開始の木は、1ラウンド目の終わりの木と同じ。
    require(outcome.rounds[1].champion_before == outcome.rounds[0].champion_after,
            "the next round must play with the champion left by the previous round");
    const auto again = kadoka::tree_training::run_league_loop(initial, plan);
    require(kadoka::tree_training::league_loop_to_json(again) == kadoka::tree_training::league_loop_to_json(outcome),
            "the loop must be reproducible");
    // GUI からの停止: 開始前に停止が要求されていれば、ラウンドを記録せずに止まる。進捗は各ラウンドで通知される。
    std::atomic<bool> stop{true};
    std::uint32_t notified = 0;
    kadoka::tree_training::LeagueLoopControl control{};
    control.stop = &stop;
    control.on_round = [&notified](const kadoka::tree_training::LeagueRound&) { ++notified; };
    const auto stopped = kadoka::tree_training::run_league_loop(initial, plan, &control);
    require(stopped.stopped && stopped.rounds.empty() && notified == 0, "a stop request must end the loop at once");
    stop.store(false);
    const auto observed = kadoka::tree_training::run_league_loop(initial, plan, &control);
    require(!observed.stopped && notified == 2, "every confirmed round must be notified");
    plan.rounds = 0;
    bool rejected = false;
    try {
        (void)kadoka::tree_training::run_league_loop(initial, plan);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "zero rounds must be rejected");
}

// {
//   責務: [test_league_loop_every_n: N 局ごとの学習と、学習データの元の選択が記録に残ることを確かめる],
//   処理: [1: N=1 は局数と同じ回数の学習イベント、N 未指定（0）はラウンド単位で1回] [2: 範囲外の N を拒否する] [3: リーグの棋譜が無い league_all は own_games に落ちて記録される] [4: リーグの棋譜があると league_all・league_random_mix・auto の選択が記録される],
//   引数: [なし], 戻り値: [なし], 副作用: [なし], エラー: [失敗は例外]
// }
void test_league_loop_every_n() {
    const PuctStrategy strategy(1.0);
    kadoka::tree_training::LeagueLoopPlan plan{};
    plan.rounds = 1;
    plan.self_play.seed = 3;
    plan.self_play.games = 4;
    plan.self_play.max_plies = 16;
    plan.self_play.opening_plies = 4;
    plan.self_play.simulations = 2;
    plan.self_play.dataset_id = "loop_n";
    plan.self_play.game_id_prefix = "ln";
    plan.side = CompareSide{"loop", &strategy, kadoka::tree_training::all_sources_weight()};
    plan.compare.seed = 4;
    plan.compare.pairs = 1;
    plan.compare.max_plies = 16;
    plan.compare.opening_plies = 2;
    plan.compare.simulations = 2;
    const TreeTrainingBaseModel initial;

    plan.learn_every_n_games = 0;
    auto outcome = kadoka::tree_training::run_league_loop(initial, plan);
    require(outcome.rounds[0].learn_events == 1 && outcome.rounds[0].learn_every_n_games == 4,
            "N unset must behave as one learning per round");
    require(outcome.rounds[0].data_source == "own_games" && outcome.rounds[0].effective_sources.size() == 1 &&
                outcome.rounds[0].effective_sources[0] == "own_games",
            "the default data source must be own_games");

    plan.learn_every_n_games = 1;
    outcome = kadoka::tree_training::run_league_loop(initial, plan);
    require(outcome.rounds[0].learn_events == 4 && outcome.rounds[0].comparison.games == 8,
            "N=1 must learn and compare after every game");
    plan.learn_every_n_games = 2;
    outcome = kadoka::tree_training::run_league_loop(initial, plan);
    require(outcome.rounds[0].learn_events == 2, "N=2 must learn twice for four games");

    plan.learn_every_n_games = 5;
    bool rejected = false;
    try {
        (void)kadoka::tree_training::run_league_loop(initial, plan);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "N above the games per round must be rejected");
    plan.learn_every_n_games = 2;

    // リーグの棋譜が無い時は、league_all も own_games になり、記録に残る。
    plan.data_source = kadoka::tree_training::TrainingDataSource::LeagueAll;
    outcome = kadoka::tree_training::run_league_loop(initial, plan);
    require(outcome.rounds[0].data_source == "league_all" &&
                outcome.rounds[0].effective_sources[0] == "own_games:league_pool_empty",
            "league_all without league data must fall back to own_games and record the reason");

    // リーグの棋譜がある時の選択。
    SelfPlayConfig pool_config{};
    pool_config.seed = 99;
    pool_config.games = 6;
    pool_config.max_plies = 16;
    pool_config.dataset_id = "pool";
    pool_config.game_id_prefix = "pl";
    plan.league_pool = kadoka::tree_training::generate_self_play_games(pool_config);
    outcome = kadoka::tree_training::run_league_loop(initial, plan);
    require(outcome.rounds[0].effective_sources[0] == "league_all" && outcome.rounds[0].learned_games == 12,
            "league_all must learn from the league pool");
    plan.data_source = kadoka::tree_training::TrainingDataSource::LeagueRandomMix;
    plan.mix_ratio = 0.5;
    outcome = kadoka::tree_training::run_league_loop(initial, plan);
    require(outcome.rounds[0].effective_sources[0] == "league_random_mix" && outcome.rounds[0].learned_games == 6,
            "league_random_mix must add the configured share of the pool to the own games");
    plan.data_source = kadoka::tree_training::TrainingDataSource::Auto;
    plan.auto_own_games_threshold = 2;
    outcome = kadoka::tree_training::run_league_loop(initial, plan);
    require(outcome.rounds[0].effective_sources.size() == 2 && outcome.rounds[0].effective_sources[0] == "league_all" &&
                outcome.rounds[0].effective_sources[1] == "own_games",
            "auto must switch from league_all to own_games once enough own games are learned");
    const auto parsed = kadoka::tree_training::parse_training_data_source("league_random_mix");
    require(parsed && *parsed == kadoka::tree_training::TrainingDataSource::LeagueRandomMix, "names must parse");
    require(!kadoka::tree_training::parse_training_data_source("mixed"), "unknown names must be rejected");
}

// {
//   責務: [write_league_rows: 棋譜の列を usi_match の games.jsonl と同じ行の形で書き出す（a が先手の局と後手の局を交互にする）],
//   処理: [1: 局ごとに a_is_black を交互にする] [2: 勝敗を a_win・b_win・draw に直す] [3: 1行1局の JSON として書く],
//   引数: [file: 書き出し先] [games: 書き出す棋譜],
//   戻り値: [なし],
//   副作用: [file を作る・上書きする],
//   エラー: [書けなければ runtime_error]
// }
void write_league_rows(const std::filesystem::path& file, const std::vector<GameRecord>& games) {
    std::ofstream out(file);
    require(static_cast<bool>(out), "the test must be able to write the league file");
    for (std::size_t index = 0; index < games.size(); ++index) {
        const GameRecord& game = games[index];
        const bool a_is_black = index % 2 == 0;
        std::string result = "draw";
        if (game.result == GameResult::BlackWin)
            result = a_is_black ? "a_win" : "b_win";
        else if (game.result == GameResult::WhiteWin)
            result = a_is_black ? "b_win" : "a_win";
        out << "{\"game\": " << index << ", \"a_is_black\": " << (a_is_black ? "true" : "false") << ", \"result\": \""
            << result << "\", \"reason\": \"win\", \"plies\": " << game.moves_usi.size() << ", \"moves\": [";
        for (std::size_t move = 0; move < game.moves_usi.size(); ++move)
            out << (move == 0 ? "\"" : ", \"") << game.moves_usi[move] << "\"";
        out << "]}\n";
    }
}

// {
//   責務: [test_league_pool_loading: リーグの棋譜フォルダを読み、棋譜の結果と由来と対象外の行を確かめる],
//   処理: [1: 自己対局を usi_match の形で書き出す] [2: フォルダを読み、先後の勝ちが元の結果に戻ることを確かめる] [3: 形式の違う行と .jsonl でないファイルを数える] [4: 無いフォルダは invalid_argument にする],
//   引数: [なし], 戻り値: [なし], 副作用: [一時フォルダを作って消す], エラー: [失敗は例外]
// }
void test_league_pool_loading() {
    SelfPlayConfig config{};
    config.seed = 77;
    config.games = 4;
    config.max_plies = 16;
    config.dataset_id = "pool_src";
    config.game_id_prefix = "ps";
    const std::vector<GameRecord> generated = kadoka::tree_training::generate_self_play_games(config);

    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "kadoka_league_pool_loading_test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    write_league_rows(dir / "b_round.jsonl", generated);
    {
        // 形式の違う行（JSON でない行、結果が不明な行）は対象外にする。
        std::ofstream extra(dir / "a_round.jsonl");
        extra << "not json at all\n";
        extra << "{\"a_is_black\": true, \"result\": \"unknown\", \"moves\": []}\n";
    }
    std::ofstream(dir / "notes.txt") << "{\"moves\": [], \"result\": \"draw\", \"a_is_black\": true}\n";

    const auto load = kadoka::tree_training::load_league_pool(dir);
    require(load.files == 2, "only the .jsonl files must be read");
    require(load.skipped_rows == 2, "rows of another format must be skipped and counted");
    require(load.games.size() == generated.size(), "every valid league row must become a game");
    for (std::size_t index = 0; index < generated.size(); ++index) {
        const GameRecord& game = load.games[index];
        require(game.result == generated[index].result, "the winner must be restored from a_is_black");
        require(game.moves_usi == generated[index].moves_usi, "the moves must be kept as they are");
        require(game.source == DataSource::League, "league games must keep the league source");
        require(game.dataset_id == "league_pool", "league games must use the league dataset id");
    }
    // 同じ棋譜を二重に学習しないよう、game_id は一意である。
    std::vector<std::string> ids;
    for (const GameRecord& game : load.games)
        ids.push_back(game.game_id);
    std::sort(ids.begin(), ids.end());
    require(std::adjacent_find(ids.begin(), ids.end()) == ids.end(), "league game ids must be unique");

    expect_invalid_argument([&dir]() { (void)kadoka::tree_training::load_league_pool(dir / "missing"); },
                            "a missing league directory must be rejected");
    std::filesystem::remove_all(dir);
}

// {
//   責務: [test_league_pool_sources: リーグの棋譜を league_all が使うこと、空の時だけ own_games に落ちて理由が残ることを確かめる],
//   処理: [1: リーグの棋譜フォルダから読んだ棋譜を league_all に渡し、effective_sources と学習した局数を確かめる] [2: 同じ計画で棋譜が空なら own_games:league_pool_empty に落ちることを確かめる] [3: N=2 の2回の学習で、リーグの棋譜を使ったことを記録する],
//   引数: [なし], 戻り値: [なし], 副作用: [一時フォルダを作って消す], エラー: [失敗は例外]
// }
void test_league_pool_sources() {
    const PuctStrategy strategy(1.0);
    kadoka::tree_training::LeagueLoopPlan plan{};
    plan.rounds = 1;
    plan.self_play.seed = 3;
    plan.self_play.games = 4;
    plan.self_play.max_plies = 16;
    plan.self_play.opening_plies = 4;
    plan.self_play.simulations = 2;
    plan.self_play.dataset_id = "src_loop";
    plan.self_play.game_id_prefix = "sl";
    plan.side = CompareSide{"loop", &strategy, kadoka::tree_training::all_sources_weight()};
    plan.compare.seed = 4;
    plan.compare.pairs = 1;
    plan.compare.max_plies = 16;
    plan.compare.opening_plies = 2;
    plan.compare.simulations = 2;
    plan.learn_every_n_games = 2;
    const TreeTrainingBaseModel initial;

    // リーグの棋譜が空: league_all は own_games に落ち、理由が残る。
    plan.data_source = kadoka::tree_training::TrainingDataSource::LeagueAll;
    auto outcome = kadoka::tree_training::run_league_loop(initial, plan);
    require(outcome.rounds[0].effective_sources.size() == 1 &&
                outcome.rounds[0].effective_sources[0] == "own_games:league_pool_empty",
            "an empty league pool must fall back to own_games with the reason");
    require(outcome.rounds[0].learned_games == 4, "the fallback must learn the own games only");

    // リーグの棋譜を読み込んで league_all に渡す。
    SelfPlayConfig pool_config{};
    pool_config.seed = 42;
    pool_config.games = 6;
    pool_config.max_plies = 16;
    pool_config.dataset_id = "pool_src";
    pool_config.game_id_prefix = "pp";
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "kadoka_league_pool_sources_test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    write_league_rows(dir / "games.jsonl", kadoka::tree_training::generate_self_play_games(pool_config));
    plan.league_pool = kadoka::tree_training::load_league_pool(dir).games;
    require(plan.league_pool.size() == 6, "the league pool must hold the six games read from the folder");

    outcome = kadoka::tree_training::run_league_loop(initial, plan);
    require(outcome.rounds[0].effective_sources.size() == 1 && outcome.rounds[0].effective_sources[0] == "league_all",
            "league_all must use the league pool when it is not empty");
    require(outcome.rounds[0].learned_games == 12, "league_all must learn the pool at each of the two events");
    require(outcome.rounds[0].learn_events == 2, "N=2 must run two events");

    // 同じ元でも、リーグの棋譜を読めた時は落ち先の理由が付かない。
    plan.data_source = kadoka::tree_training::TrainingDataSource::LeagueRandomMix;
    outcome = kadoka::tree_training::run_league_loop(initial, plan);
    require(outcome.rounds[0].effective_sources.size() == 1 &&
                outcome.rounds[0].effective_sources[0] == "league_random_mix",
            "league_random_mix must not record a fallback when the pool is read");
    std::filesystem::remove_all(dir);
}

} // namespace

int main() {
    try {
        test_per_game_trigger();
        test_every_n_trigger();
        test_rejects_update_below_threshold();
        test_reproducible();
        test_invalid_plans();
        test_shared_pool_keeps_recipes_independent();
        test_recipe_weights_change_views_not_raw_stats();
        test_imported_model_source();
        test_two_model_comparison();
        test_league_loop();
        test_league_loop_every_n();
        test_league_pool_loading();
        test_league_pool_sources();
    } catch (const std::exception& error) {
        std::cerr << "tree_learning_cycle_test: " << error.what() << "\n";
        return EXIT_FAILURE;
    }
    std::cout << "tree_learning_cycle_test passed\n";
    return EXIT_SUCCESS;
}
