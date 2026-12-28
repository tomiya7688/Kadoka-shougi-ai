#include "kadoka/movegen.hpp"
#include "kadoka/official/hooks.hpp"
#include "kadoka/official/match_hooks.hpp"
#include "kadoka/training_sample/training_sample.hpp"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>

namespace {

using kadoka::best::ArtifactReference;
using kadoka::official::GenerationContext;
using kadoka::official::MatchHookConfig;
namespace shogi = kadoka::shogi;

// 失敗した検査の件数。check が加算し、main の戻り値に使う。
int g_failures = 0;

// {
//   責務: [check: 条件を1件検査し、失敗なら説明を表示する]
//   引数: [ok: 条件] [what: 検査内容]
//   戻り値: []
// }
void check(bool ok, const std::string& what) {
    if (!ok) {
        ++g_failures;
        std::cerr << "FAILED: " << what << '\n';
    }
}

// {
//   責務: [ScriptedEngine: 候補は最初の合法手を指し、公式は投了する検査用 Engine]
//   フィールド: [resigns_: 2手目以降の手番で投了するか] [calls_: 呼び出し回数]
// }
class ScriptedEngine final : public shogi::Engine {
  public:
    // {
    //   責務: [ScriptedEngine: 投了するかを受け取る]
    //   引数: [resigns: true なら投了する（初手の局面は指す）]
    //   戻り値: []
    // }
    explicit ScriptedEngine(bool resigns) : resigns_(resigns) {}

    // {
    //   責務: [name: 名前を返す]
    //   引数: []
    //   戻り値: [固定の名前]
    // }
    std::string name() const override {
        return "scripted";
    }

    // {
    //   責務: [search: 投了側は初期局面以外で投了し、他は最初の合法手を返す]
    //   引数: [position: 局面] [limits: 未使用]
    //   戻り値: [探索結果。評価値は固定の12]
    // }
    shogi::SearchResult search(const shogi::Position& position, const shogi::SearchLimits&) override {
        shogi::SearchResult result;
        result.score_cp = 12;
        if (resigns_ && position.to_sfen() != shogi::Position::startpos().to_sfen()) {
            result.action = shogi::EngineAction::Resign;
            return result;
        }
        result.best_move = shogi::generate_legal_moves(position).front();
        return result;
    }

  private:
    bool resigns_;
};

// {
//   責務: [make_config: 公式は投了し候補は指し続ける生成口の設定を作る]
//   引数: [dir: データの書き出し先]
//   戻り値: [MatchHookConfig]
// }
MatchHookConfig make_config(const std::filesystem::path& dir) {
    MatchHookConfig config;
    config.engines = [](const ArtifactReference& model) -> std::unique_ptr<shogi::Engine> {
        return std::make_unique<ScriptedEngine>(model.id == "champion");
    };
    config.dataset_dir = dir;
    config.selfplay_games = 2;
    config.evaluation_games = 4;
    return config;
}

// {
//   責務: [test_full_generation: 対局フックと実 train フックで1世代を promote まで通す]
//   引数: [root: 作業directory]
//   戻り値: []
// }
void test_full_generation(const std::filesystem::path& root) {
    kadoka::official::RunnerConfig config;
    config.state_path = root / "state.json";
    config.decision_path = root / "decision.json";
    config.initial_champion = ArtifactReference{"champion", "v1"};
    config.thresholds.min_games_champion = 4;
    config.thresholds.min_games_candidate = 4;
    kadoka::official::RunnerHooks hooks;
    hooks.selfplay = kadoka::official::make_match_selfplay_hook(make_config(root / "data"));
    hooks.train = kadoka::official::make_trainer_v1_train_hook(root / "checkpoints");
    hooks.evaluate = kadoka::official::make_match_evaluate_hook(make_config(root / "data"));
    kadoka::official::OneGenerationRunner runner(config, hooks);
    const auto state = runner.run();
    check(state.status == kadoka::official::GenerationStatus::completed, "run: completed " + state.error_message);
    check(state.outcome == kadoka::official::GenerationOutcome::promoted, "run: promoted");

    const auto samples = kadoka::training_sample::load_json_lines(state.dataset_ref);
    check(samples.size() == 2, "selfplay: 2局で初手だけの sample が2件");
    check(!samples.empty() && samples.front().side_to_move == "b" && samples.front().result == 1,
          "selfplay: 後手の投了なので先手の sample は勝ち");
    check(!samples.empty() && samples.front().candidates.front().score == 12.0, "selfplay: 探索評価値を記録する");
    check(state.candidate_evaluation && state.candidate_evaluation->games == 4 &&
              state.candidate_evaluation->wins == 4 && state.champion_evaluation->losses == 4,
          "evaluate: 先後を交互にして候補が4勝");
    check(state.candidate_evaluation && state.candidate_evaluation->rating > 1500.0, "evaluate: rating が上がる");
}

// {
//   責務: [test_rejects: 不備な設定、空の Engine、結果なしの対局を失敗にする]
//   引数: [root: 作業directory]
//   戻り値: []
// }
void test_rejects(const std::filesystem::path& root) {
    auto config = make_config(root / "data");
    config.selfplay_games = 0;
    bool rejected = false;
    try {
        (void)kadoka::official::make_match_selfplay_hook(config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "config: 対局数0を拒否する");

    const GenerationContext context{1, ArtifactReference{"champion", "v1"}};
    const ArtifactReference candidate{"official-gen-1", "x"};
    // {
    //   責務: [throws_runtime: evaluate が std::runtime_error を送出するかを返す]
    //   引数: [settings: フックの設定]
    //   戻り値: [送出すれば true]
    // }
    const auto throws_runtime = [&](const MatchHookConfig& settings) {
        try {
            (void)kadoka::official::make_match_evaluate_hook(settings)(context, candidate);
        } catch (const std::runtime_error&) {
            return true;
        }
        return false;
    };
    auto empty = make_config(root / "data");
    empty.engines = [](const ArtifactReference&) { return std::unique_ptr<shogi::Engine>(); };
    check(throws_runtime(empty), "engine: 空の Engine は失敗");
    auto stopped = make_config(root / "data");
    stopped.engines = [](const ArtifactReference&) -> std::unique_ptr<shogi::Engine> {
        return std::make_unique<ScriptedEngine>(false);
    };
    stopped.limits.max_plies = 1;
    check(throws_runtime(stopped), "match: 結果なしの打ち切りは失敗");
}

} // namespace

// {
//   責務: [main: 全検査を作業directoryで実行し、失敗の有無を返す]
//   引数: []
//   戻り値: [0 は全件合格、1 は失敗あり]
// }
int main() {
    const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = std::filesystem::temp_directory_path() / ("kadoka-official-match-" + std::to_string(unique));
    std::filesystem::create_directories(root);
    try {
        test_full_generation(root);
        test_rejects(root);
    } catch (const std::exception& error) {
        check(false, error.what());
    }
    std::error_code error;
    std::filesystem::remove_all(root, error);
    return g_failures == 0 ? 0 : 1;
}
