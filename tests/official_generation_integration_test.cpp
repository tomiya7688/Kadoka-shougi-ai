#include "kadoka/official/generation_runner.hpp"
#include "kadoka/official/hooks.hpp"
#include "kadoka/position.hpp"
#include "kadoka/trainer_v1/trainer_v1.hpp"
#include "kadoka/training_sample/training_sample.hpp"
#include "kadoka/usi.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::best::ArtifactReference;
using kadoka::best::EvaluationSummary;
using kadoka::official::EvaluationPair;
using kadoka::official::GenerationContext;
using kadoka::official::GenerationOutcome;
using kadoka::official::GenerationStage;
using kadoka::official::GenerationStatus;
using kadoka::official::OneGenerationRunner;
using kadoka::official::RunnerConfig;
using kadoka::official::RunnerHooks;
using kadoka::training_sample::Candidate;
using kadoka::training_sample::TrainingSample;

// 平手の初期局面と、そこから 7g7f と進めた局面
const std::string kStartSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
const std::string kAfter7g7f = "lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 2";

// 失敗した検査の件数。check が加算し、main の戻り値に使う。
int g_failures = 0;

// {
//   責務: [check: 条件を1件検査し、失敗なら説明を表示して件数を増やす],
//   引数: [ok: 検査する条件の結果] [what: 検査内容の説明],
//   戻り値: []
// }
void check(bool ok, const std::string& what) {
    if (!ok) {
        ++g_failures;
        std::cerr << "FAILED: " << what << '\n';
    }
}

// {
//   責務: [TempDir: 一時directoryを作り、破棄時に再帰的に削除する（RAII）],
//   フィールド: [path: 作成したdirectory]
// }
struct TempDir {
    std::filesystem::path path;

    // {
    //   責務: [TempDir: 一意な名前のdirectoryを作る],
    //   引数: [name: 接頭辞],
    //   戻り値: []
    // }
    explicit TempDir(const std::string& name) {
        const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path() / (name + "-" + std::to_string(unique));
        std::filesystem::create_directories(path);
    }

    // {
    //   責務: [~TempDir: directoryを再帰的に削除する],
    //   引数: [],
    //   戻り値: []
    // }
    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

// {
//   責務: [make_sample: 検査を通る training sample を作る],
//   引数: [position: 現在局面] [moves: 着手列] [side: 手番] [result: 手番側の結果] [chosen: 選んだ手],
//   戻り値: [TrainingSample: 検査を通る sample]
// }
TrainingSample make_sample(const std::string& position, std::vector<std::string> moves, const std::string& side,
                           int result, const std::string& chosen) {
    TrainingSample sample;
    sample.format_id = "kadoka.path_history.full";
    sample.position_sfen = position;
    sample.moves_usi = std::move(moves);
    sample.initial_position_sfen = kStartSfen;
    sample.side_to_move = side;
    sample.candidates = {Candidate{"7g7f", 0.5}, Candidate{"2g2f", 0.25}};
    sample.chosen_move = chosen;
    sample.result = result;
    sample.model_id = "model-a";
    sample.model_version = "1";
    return sample;
}

// {
//   責務: [replay_sfen: 開始局面から USI 着手列を合法手として再生し、到達局面の SFEN を求める],
//   引数: [start: 開始局面のSFEN] [moves: USI着手列],
//   戻り値: [到達局面のSFEN],
//   エラー: [合法手にない着手があれば std::invalid_argument]
// }
std::string replay_sfen(const std::string& start, const std::vector<std::string>& moves) {
    auto position = kadoka::shogi::Position::from_sfen(start);
    for (const auto& text : moves) {
        const auto move = kadoka::shogi::move_from_usi(position, text);
        if (!move) {
            throw std::invalid_argument("illegal move in replay: " + text);
        }
        position = position.after_move(*move);
    }
    return position.to_sfen();
}

// {
//   責務: [write_dataset: 検査を通る sample 2件を JSON Lines として書き出す（自己対局の代替データ）],
//   引数: [path: 書き出し先] [valid: false なら0件の空ファイルを書く],
//   戻り値: []
// }
void write_dataset(const std::filesystem::path& path, bool valid) {
    std::ofstream out(path);
    if (!valid) {
        return;
    }
    const std::vector<TrainingSample> samples = {
        make_sample(kAfter7g7f, {"7g7f"}, "w", 1, "7g7f"),
        make_sample(replay_sfen(kStartSfen, {"2g2f", "8c8d", "7g7f"}), {"2g2f", "8c8d", "7g7f"}, "w", 0, "2g2f")};
    for (const auto& sample : samples) {
        out << kadoka::training_sample::to_json_line(sample) << '\n';
    }
}

// {
//   責務: [make_summary: 評価集計を作る],
//   引数: [id: モデルID] [games: 対局数] [wins: 勝数] [losses: 負数] [rating: rating],
//   戻り値: [EvaluationSummary: 作成した集計]
// }
EvaluationSummary make_summary(const std::string& id, std::uint64_t games, std::uint64_t wins, std::uint64_t losses,
                               double rating) {
    EvaluationSummary summary;
    summary.model = ArtifactReference{id, "v1"};
    summary.games = games;
    summary.wins = wins;
    summary.losses = losses;
    summary.draws = games - wins - losses;
    summary.rating = rating;
    return summary;
}

// {
//   責務: [IntegrationHooks: 実データの train フックと、呼び出し回数を数える selfplay・evaluate の代替を組にして保持する],
//   フィールド: [dataset_path: selfplay が書き出すデータの場所] [selfplay_calls・evaluate_calls: 呼び出し回数] [dataset_valid: selfplay が有効なデータを書くか] [checkpoint_dir: train の保存先]
// }
struct IntegrationHooks {
    std::filesystem::path dataset_path;
    std::filesystem::path checkpoint_dir;
    int selfplay_calls = 0;
    int evaluate_calls = 0;
    bool dataset_valid = true;

    // {
    //   責務: [make: 本構成のフック一式を作る],
    //   引数: [],
    //   戻り値: [RunnerHooks: 参照先が本オブジェクトのフック一式],
    //   副作用: [selfplay は dataset_path を書き、呼ばれるたびに回数を増やす]
    // }
    RunnerHooks make() {
        RunnerHooks hooks;
        hooks.selfplay = [this](const GenerationContext&) {
            ++selfplay_calls;
            write_dataset(dataset_path, dataset_valid);
            return dataset_path.string();
        };
        hooks.train = kadoka::official::make_trainer_v1_train_hook(checkpoint_dir);
        hooks.evaluate = [this](const GenerationContext&, const ArtifactReference&) {
            ++evaluate_calls;
            EvaluationPair pair;
            pair.champion = make_summary("champion", 100, 40, 50, 1500.0);
            pair.candidate = make_summary("official-gen-1", 100, 70, 20, 1600.0);
            return pair;
        };
        return hooks;
    }
};

// {
//   責務: [make_config: 統合検査用の設定を作る],
//   引数: [root: 作業ディレクトリ],
//   戻り値: [RunnerConfig: 保存先を root 以下にした設定]
// }
RunnerConfig make_config(const std::filesystem::path& root) {
    RunnerConfig config;
    config.state_path = root / "state.json";
    config.decision_path = root / "decision.json";
    config.generation = 1;
    config.initial_champion = ArtifactReference{"champion", "v1"};
    config.thresholds.min_games_champion = 10;
    config.thresholds.min_games_candidate = 10;
    config.thresholds.min_score_rate = 0.5;
    config.thresholds.min_rating_margin = 0.0;
    return config;
}

// {
//   責務: [test_full_generation_promotes: selfplay から promote まで実データの train で1世代を通し、完了後は再実行しないことを確かめる],
//   処理: [1回目の run で completed と promoted を確かめる] [checkpoint と決定の保存を確かめる] [2回目の run で何も呼ばれないことを確かめる],
//   引数: [],
//   戻り値: []
// }
void test_full_generation_promotes() {
    TempDir dir("kadoka-official-integration-full");
    const auto config = make_config(dir.path);
    IntegrationHooks owner{dir.path / "dataset.jsonl", dir.path / "checkpoints", 0, 0, true};
    OneGenerationRunner runner(config, owner.make());

    const auto state = runner.run();
    check(state.status == GenerationStatus::completed, "full: 1世代が completed になる");
    check(state.outcome == GenerationOutcome::promoted, "full: 候補が条件を満たし promoted になる");
    check(state.champion.id == "official-gen-1", "full: 公式モデルが候補へ差し替わる");
    check(state.dataset_ref == owner.dataset_path.string(), "full: selfplay の出力が状態に残る");
    check(!state.checkpoint_id.empty() && std::filesystem::exists(state.checkpoint_id),
          "full: train が保存した checkpoint が存在する");
    check(std::filesystem::exists(config.decision_path), "full: 決定が保存される");
    check(owner.selfplay_calls == 1 && owner.evaluate_calls == 1, "full: selfplay と evaluate が1回ずつ呼ばれる");

    const auto again = runner.run();
    check(again.status == GenerationStatus::completed && again.champion.id == "official-gen-1",
          "full: 完了後の再実行は保存済みの結果を返す");
    check(owner.selfplay_calls == 1 && owner.evaluate_calls == 1, "full: 完了後の再実行でフックは呼ばれない");
}

// {
//   責務: [test_train_failure_resumes_from_train: 学習の失敗後に保存済みの段階から再開し、selfplay と evaluate を再実行しないことを確かめる],
//   処理: [空のデータで train を失敗させる] [データを直してから再実行する] [selfplay と evaluate が1回ずつであることを確かめる],
//   引数: [],
//   戻り値: []
// }
void test_train_failure_resumes_from_train() {
    TempDir dir("kadoka-official-integration-resume");
    const auto config = make_config(dir.path);
    IntegrationHooks owner{dir.path / "dataset.jsonl", dir.path / "checkpoints", 0, 0, false};
    OneGenerationRunner runner(config, owner.make());

    const auto failed = runner.run();
    check(failed.status == GenerationStatus::failed, "resume: 0件のデータで1回目は failed になる");
    check(failed.error_stage == "train", "resume: 失敗段階は train として記録される");
    check(failed.next_stage == GenerationStage::train, "resume: 再開位置は train のまま保存される");
    check(owner.selfplay_calls == 1, "resume: 1回目は selfplay が1回呼ばれる");

    // 運用者がデータを直した状況を再現する（selfplay の出力は保存済みの dataset_ref で再利用される）
    owner.dataset_valid = true;
    write_dataset(owner.dataset_path, true);

    OneGenerationRunner resumed_runner(config, owner.make());
    const auto resumed = resumed_runner.run();
    check(resumed.status == GenerationStatus::completed, "resume: 再実行で1世代が completed になる");
    check(resumed.outcome == GenerationOutcome::promoted, "resume: 再開後に promoted になる");
    check(owner.selfplay_calls == 1, "resume: 再開時に selfplay は再実行されない");
    check(owner.evaluate_calls == 1, "resume: evaluate は1回だけ呼ばれる");
}

} // namespace

// {
//   責務: [main: 統合検査を全て実行し、失敗件数を戻り値にする],
//   引数: [],
//   戻り値: [int: 0 は全件合格、1 は失敗あり]
// }
int main() {
    test_full_generation_promotes();
    test_train_failure_resumes_from_train();

    if (g_failures != 0) {
        std::cerr << g_failures << " official generation integration check(s) failed\n";
        return 1;
    }
    std::cout << "official_generation_integration_test: all checks passed\n";
    return 0;
}
