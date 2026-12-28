#include "kadoka/dataset/dataset_registry.hpp"
#include "kadoka/tree/negai.hpp"
#include "kadoka/tree/shogi_tree_game.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <stdexcept>

using namespace kadoka::shogi::tree;
namespace fs = std::filesystem;

namespace {

/* {"責務": {"kOne・kTwo": "1個・2個を取る手。Pure Tree が受け付ける USI の形にする"}} */
const std::string kOne = "1a1b";
const std::string kTwo = "1a1c";

/*
{
  "責務": {"Nim": "試験用の小さいゲーム。石7個から1か2個を取り、最後の石を取った側が勝つ"}
}
*/
class Nim final : public TreeGame {
  public:
    /* {"責務": {"legal_moves": "取れる個数を返す"}} */
    std::vector<std::string> legal_moves(const Line& line) const override {
        const int left = remaining(line);
        std::vector<std::string> moves;
        if (left >= 1) {
            moves.push_back(kOne);
        }
        if (left >= 2) {
            moves.push_back(kTwo);
        }
        return moves;
    }
    /* {"責務": {"outcome": "石がなければ手番の負け"}} */
    std::optional<int> outcome(const Line& line) const override {
        return remaining(line) == 0 ? std::optional<int>(-1) : std::nullopt;
    }
    /* {"責務": {"position_key": "残数と手番を返す"}} */
    std::string position_key(const Line& line) const override {
        return std::to_string(remaining(line)) + "-" + std::to_string(line.size() % 2);
    }

  private:
    /* {"責務": {"remaining": "残りの石"}} */
    static int remaining(const Line& line) {
        int left = 7;
        for (const auto& move : line) {
            left -= move == kOne ? 1 : 2;
        }
        return left;
    }
};

/* {"責務": {"throws": "例外が出るかを返す"}} */
template <typename F> bool throws(F&& f) {
    try {
        f();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

/* {"責務": {"recipe_for": "試験用の Recipe を作る"}} */
kadoka::shogi::training::OfficialTrainingRecipe recipe_for(const std::string& dataset) {
    kadoka::shogi::training::OfficialTrainingRecipe recipe{};
    recipe.datasets = {{dataset, "1", 1.0}};
    recipe.architecture_id = "negai";
    recipe.architecture_version = "1";
    recipe.effective_config_json = "{}";
    recipe.config_hash = "sha256:" + std::string(64, 'a');
    return recipe;
}

} /* namespace */

/* {"責務": {"main": "学習・再開・view・探索・調整・評価・配布・登録を順に検証する"}, "戻り値": ["成功で0"]} */
int main() {
    const Nim nim;
    const fs::path work = fs::temp_directory_path() / "kadoka_negai_test";
    fs::remove_all(work);
    fs::create_directories(work);

    // 空木からの自己対局は再現でき、checkpoint からの再開も一括実行と一致する
    TreeTrainingBaseModel a;
    a.config.simulations = 40;
    a.config.sample_plies = 2;
    TreeTrainingBaseModel b = a;
    std::vector<SearchLog> logs;
    a.self_play(nim, 6, "self_v1", {}, &logs);
    b.self_play(nim, 3, "self_v1", {});
    save_checkpoint(work / "ck", b);
    b = load_checkpoint(work / "ck");
    b.self_play(nim, 3, "self_v1", {});
    assert(serialize_pure_tree(a.tree) == serialize_pure_tree(b.tree));
    assert(source_stats_to_json(a.ledger) == source_stats_to_json(b.ledger));
    assert(!logs.empty() && logs.front().stop_reason == "budget" && logs.front().config_hash.size() == 64);

    // 同じ対局は二重加算しない。非合法手は状態を変えずに拒否する
    const GameRecord record{"g1", "league_v1", TreeSource::league, {kOne, kTwo, kOne, kTwo, kOne}, 1};
    assert(a.ingest(nim, {record}) == 1);
    assert(a.ingest(nim, {record}) == 0);
    const std::string before = serialize_pure_tree(a.tree);
    assert(throws([&] { a.ingest(nim, {{"g2", "league_v1", TreeSource::league, {"9a9b"}, 1}}); }));
    assert(before == serialize_pure_tree(a.tree));

    // 同じ木を異なる重みで評価でき、生の統計は変わらない。分散と引分を持つ
    SourceStatsTable table{};
    table[0] = {4, 2, 1, 1.0};
    table[1] = {2, 0, 2, -2.0};
    const std::array<double, kTreeSourceCount> squares{3.0, 2.0, 0.0, 0.0, 0.0};
    const WeightedStats self_only = weighted_view(table, &squares, {1, 0, 0, 0, 0});
    const WeightedStats both = weighted_view(table, &squares, {1, 1, 0, 0, 0});
    assert(self_only.visits == 4 && self_only.draws == 1 && self_only.mean_value == 0.25);
    assert(self_only.value_variance == 0.75 - 0.0625);
    assert(both.visits == 6 && both.mean_value < 0.0);

    // UCT と PUCT を同じ条件で比べる。取消は理由に残る
    SearchConfig uct = a.config;
    uct.simulations = 200;
    SearchConfig puct = uct;
    puct.strategy = "puct";
    const SearchLog u = search_tree(nim, a.tree, a.ledger, {kTwo, kTwo}, uct, {}, 5);
    const SearchLog p = search_tree(nim, a.tree, a.ledger, {kTwo, kTwo}, puct, {}, 5);
    assert(!u.move.empty() && !p.move.empty() && u.config_hash != p.config_hash);
    SearchHooks cancel;
    cancel.cancel = [] { return true; };
    assert(search_tree(nim, a.tree, a.ledger, {}, uct, cancel, 5).stop_reason == "cancelled");
    assert(search_tree(nim, a.tree, a.ledger, {kTwo, kTwo, kTwo, kOne}, uct, {}, 5).stop_reason == "terminal");
    assert(search_config_to_json(search_config_from_json(search_config_to_json(puct))) == search_config_to_json(puct));

    // Dataset Registry への登録は一度だけ
    const DatasetExport target{"negai_log_v1", work / "data", "2026-12-28T00:00:00Z", "test", false};
    assert(export_search_logs(logs, a.config, target, work / "datasets"));
    assert(!export_search_logs(logs, a.config, target, work / "datasets"));

    // 共有 Pool でも Recipe が指定したデータだけを取り込む
    auto recipe = recipe_for("self_v1");
    assert(records_for_recipe({record}, recipe).empty());
    assert(records_for_recipe({record}, recipe_for("league_v1")).size() == 1);
    assert(weights_from_recipe(recipe)[0] == 1.0 && weights_from_recipe(recipe)[4] == 0.0);

    // autotune は木を変えずに候補を作り、同じ seed で同じ履歴になる
    TuningState state{};
    state.seed = 3;
    state.generation = 1;
    state.space.parameters = {{"simulations", 8, 32, 2}, {"exploration", 0.5, 1.5, 2}};
    const kadoka::tuning::GridSearchStrategy grid;
    TreeTrainingBaseModel candidate = autotune(nim, a, grid, "grid", state, 4, {Line{}});
    assert(state.trials.size() == 4);
    assert(serialize_pure_tree(candidate.tree) == serialize_pure_tree(a.tree));
    TuningState again = state;
    const auto repeated = autotune(nim, a, grid, "grid", again, 4, {Line{}});
    assert(search_config_to_json(repeated.config) == search_config_to_json(candidate.config));

    // 評価ゲート。強い候補は昇格し、対局不足と同一性能は昇格しない
    TreeTrainingBaseModel weak;
    weak.config.simulations = 1;
    TreeTrainingBaseModel strong;
    strong.config.simulations = 400;
    EvaluationSuite suite;
    suite.openings = {{}, {kOne}, {kTwo}, {kOne, kOne}, {kOne, kTwo}, {kTwo, kOne}};
    suite.min_games = 12;
    suite.min_rating_margin = -10000.0;
    suite.max_resource_ratio = 1000.0;
    suite.max_family_regression = 1.0;
    suite.others = {{"weak", tree_player(nim, weak)}};
    suite.unknown_openings = {{kTwo, kTwo}};
    const Evaluation promoted = evaluate_candidate(nim, weak, strong, suite, recipe);
    assert(promoted.decision.decision == kadoka::best::GateDecisionKind::promote);
    const Evaluation rejected = evaluate_candidate(nim, strong, weak, suite, recipe);
    assert(rejected.decision.decision != kadoka::best::GateDecisionKind::promote);
    suite.min_games = 1000;
    assert(evaluate_candidate(nim, weak, strong, suite, recipe).decision.decision ==
           kadoka::best::GateDecisionKind::needs_more_games);
    assert(
        throws([&] { static_cast<void>(evaluate_candidate(nim, weak, strong, suite, recipe_for(suite.dataset_id))); }));
    assert(elo_lower_bound({10, 0, 0}) > 0.0 && elo_lower_bound({5, 5, 0}) < 0.0);

    // 配布物は追跡情報を復元でき、改変を拒否し、昇格と登録ができる
    NegaiPackage package{"1", candidate, state, recipe, evaluation_to_json(promoted)};
    write_package(work / "candidate", package);
    const NegaiPackage loaded = load_package(work / "candidate");
    assert(loaded.tuning.optimizer == "grid" && loaded.tuning.trials.size() == 4);
    assert(loaded.recipe.datasets.front().dataset_id == "self_v1");
    assert(loaded.evaluation_json == package.evaluation_json);
    assert(serialize_pure_tree(loaded.model.tree) == serialize_pure_tree(candidate.tree));
    assert(!promote_package(work / "candidate", work / "champion", rejected.decision));
    assert(promote_package(work / "candidate", work / "champion", promoted.decision));
    write_package(work / "candidate", package);
    assert(promote_package(work / "candidate", work / "champion", promoted.decision));
    assert(fs::exists(work / "champion.prev-1"));
    kadoka::model_registry::LocalModelRegistry registry(work / "models");
    register_package(registry, work / "champion", "test");
    assert(registry.get(kNegaiModelId, "1").has_value());
    std::ofstream(work / "champion" / "tree.dat", std::ios::app) << "x";
    assert(throws([&] { static_cast<void>(load_package(work / "champion")); }));

    // 将棋の Core 接続。平手は30手で、自己対局が再現する
    const ShogiTreeGame shogi;
    assert(shogi.legal_moves({}).size() == 30 && !shogi.outcome({}));
    TreeTrainingBaseModel s;
    s.config.simulations = 8;
    s.config.max_plies = 6;
    TreeTrainingBaseModel t = s;
    s.self_play(shogi, 2, "self_shogi", {});
    t.self_play(shogi, 2, "self_shogi", {});
    assert(serialize_pure_tree(s.tree) == serialize_pure_tree(t.tree));
    assert(serialize_pure_tree(deserialize_pure_tree(serialize_pure_tree(s.tree))) == serialize_pure_tree(s.tree));
    assert(shogi.outcome({"2h3h", "8b7b", "3h2h", "7b8b", "2h3h", "8b7b", "3h2h", "7b8b", "2h3h", "8b7b", "3h2h",
                          "7b8b"}) == std::optional<int>(0));

    fs::remove_all(work);
    return 0;
}
