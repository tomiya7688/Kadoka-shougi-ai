#include "kadoka/official/hooks.hpp"
#include "kadoka/position.hpp"
#include "kadoka/trainer_v1/trainer_v1.hpp"
#include "kadoka/training_sample/training_sample.hpp"
#include "kadoka/usi.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::official::GenerationContext;
using kadoka::official::GenerationStatus;
using kadoka::official::OneGenerationRunner;
using kadoka::official::RunnerConfig;
using kadoka::official::RunnerHooks;
using kadoka::trainer_v1::KeyMode;
using kadoka::training_sample::Candidate;
using kadoka::training_sample::TrainingSample;

// 平手の初期局面と、そこから 7g7f と進めた局面
const std::string kStartSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
const std::string kAfter7g7f = "lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 2";

// 失敗した検査の件数。CHECK が加算し、main の戻り値に使う。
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
//   責務: [write_jsonl: sample を JSON Lines として書き出す],
//   引数: [path: 書き出し先] [samples: 書き出す sample 一覧],
//   戻り値: []
// }
void write_jsonl(const std::filesystem::path& path, const std::vector<TrainingSample>& samples) {
    std::ofstream out(path);
    for (const auto& sample : samples) {
        out << kadoka::training_sample::to_json_line(sample) << '\n';
    }
}

// {
//   責務: [expect_throw: 関数が指定の例外型を送出することを検査する],
//   引数: [action: 検査する処理] [what: 検査内容の説明],
//   戻り値: []
// }
template <typename Error> void expect_throw(const std::function<void()>& action, const std::string& what) {
    try {
        action();
    } catch (const Error&) {
        return;
    } catch (...) {
        check(false, what + " (別の例外)");
        return;
    }
    check(false, what + " (例外なし)");
}

// {
//   責務: [replay_sfen: 開始局面から USI 着手列を合法手として再生し、到達局面の SFEN を求める],
//   処理: [1: 開始局面を解析する 2: 各着手を合法手から探して適用する 3: 最終局面を SFEN にする],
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
//   責務: [test_train_hook_saves_checkpoint: train フックが実データを学習し、checkpoint を保存して識別子を返すことを確かめる],
//   処理: [2件のJSON Linesを作る] [フックを呼ぶ] [返った checkpoint を復元して件数を確かめる],
//   引数: [],
//   戻り値: []
// }
void test_train_hook_saves_checkpoint() {
    TempDir dir("kadoka-official-hooks-train");
    const auto data_path = dir.path / "dataset.jsonl";
    write_jsonl(data_path, {make_sample(kAfter7g7f, {"7g7f"}, "w", 1, "7g7f"),
                            make_sample(replay_sfen(kStartSfen, {"2g2f", "8c8d", "7g7f"}), {"2g2f", "8c8d", "7g7f"},
                                        "w", 0, "2g2f")});

    const auto hook = kadoka::official::make_trainer_v1_train_hook(dir.path / "checkpoints");
    const std::string dataset_ref = data_path.string();
    const std::string checkpoint_id = hook(GenerationContext{}, dataset_ref);
    check(!checkpoint_id.empty(), "train: checkpoint の識別子は空でない");
    check(std::filesystem::exists(checkpoint_id), "train: 識別子の指すcheckpointが存在する");

    const auto restored =
        kadoka::trainer_v1::load_trainer_checkpoint(checkpoint_id, KeyMode::history_aware, dataset_ref);
    check(restored.accepted_count() == 2, "train: checkpoint には取り込んだ2件が保存される");
}

// {
//   責務: [test_train_hook_rejects_bad_input: 空の参照・0件・不正行を失敗として拒否することを確かめる],
//   処理: [空の参照] [0件のファイル] [不正行を含むファイル] を順に与える,
//   引数: [],
//   戻り値: []
// }
void test_train_hook_rejects_bad_input() {
    TempDir dir("kadoka-official-hooks-reject");
    const auto hook = kadoka::official::make_trainer_v1_train_hook(dir.path / "checkpoints");

    expect_throw<std::invalid_argument>([&] { hook(GenerationContext{}, ""); }, "train: 空の参照は拒否する");

    const auto empty_path = dir.path / "empty.jsonl";
    write_jsonl(empty_path, {});
    expect_throw<std::runtime_error>([&] { hook(GenerationContext{}, empty_path.string()); },
                                     "train: 0件のデータは失敗にする");

    const auto bad_path = dir.path / "bad.jsonl";
    {
        std::ofstream out(bad_path);
        out << "{ not json\n";
    }
    expect_throw<std::invalid_argument>([&] { hook(GenerationContext{}, bad_path.string()); },
                                        "train: 不正行は拒否する");
}

// {
//   責務: [test_unconnected_hooks_fail: 未接続の selfplay・evaluate が例外で失敗として扱われることを確かめる],
//   処理: [両フックを呼び、runtime_error になることを確かめる],
//   引数: [],
//   戻り値: []
// }
void test_unconnected_hooks_fail() {
    const auto selfplay = kadoka::official::make_unconnected_selfplay_hook();
    const auto evaluate = kadoka::official::make_unconnected_evaluate_hook();
    expect_throw<std::runtime_error>([&] { selfplay(GenerationContext{}); }, "selfplay: 未接続は失敗する");
    expect_throw<std::runtime_error>(
        [&] { evaluate(GenerationContext{}, kadoka::best::ArtifactReference{"official-gen-1", "1"}); },
        "evaluate: 未接続は失敗する");
}

// {
//   責務: [test_runner_records_failure_at_selfplay: 未接続の selfplay で1世代が失敗として状態に残ることを確かめる],
//   処理: [フックを注入して run する] [failed と error_stage が selfplay であることを確かめる] [学習が呼ばれていないことを確かめる],
//   引数: [],
//   戻り値: []
// }
void test_runner_records_failure_at_selfplay() {
    TempDir dir("kadoka-official-hooks-runner");
    RunnerConfig config;
    config.state_path = dir.path / "state.json";
    config.decision_path = dir.path / "decision.json";
    config.generation = 1;
    config.initial_champion = kadoka::best::ArtifactReference{"official-base", "1"};
    config.thresholds.min_games_champion = 1;
    config.thresholds.min_games_candidate = 1;

    bool train_called = false;
    RunnerHooks hooks;
    hooks.selfplay = kadoka::official::make_unconnected_selfplay_hook();
    hooks.train = [&](const GenerationContext&, const std::string&) {
        train_called = true;
        return std::string("unused");
    };
    hooks.evaluate = kadoka::official::make_unconnected_evaluate_hook();

    OneGenerationRunner runner(config, hooks);
    const auto state = runner.run();
    check(state.status == GenerationStatus::failed, "runner: 未接続の selfplay は failed になる");
    check(state.error_stage == "selfplay", "runner: 失敗段階は selfplay として保存される");
    check(!train_called, "runner: selfplay が失敗したら train は呼ばれない");
    check(std::filesystem::exists(config.state_path), "runner: 失敗時も状態ファイルが残る");
}

} // namespace

// {
//   責務: [main: hooks の検査を全て実行し、失敗件数を戻り値にする],
//   引数: [],
//   戻り値: [int: 0 は全件合格、1 は失敗あり]
// }
int main() {
    test_train_hook_saves_checkpoint();
    test_train_hook_rejects_bad_input();
    test_unconnected_hooks_fail();
    test_runner_records_failure_at_selfplay();

    if (g_failures != 0) {
        std::cerr << g_failures << " official hooks check(s) failed\n";
        return 1;
    }
    std::cout << "official_hooks_test: all checks passed\n";
    return 0;
}
