#include "kadoka/ai_package/preset_manifest.hpp"
#include "kadoka/preset_checkpoint/preset_checkpoint_store.hpp"
#include "kadoka/preset_training/preset_training.hpp"
#include "kadoka/trainer_v1/trainer_v1.hpp"
#include "kadoka/training_sample/training_sample.hpp"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

using kadoka::shogi::ai_package::LearningMode;
using kadoka::shogi::ai_package::PresetManifest;
using kadoka::shogi::preset_checkpoint::PresetCheckpointStore;
using kadoka::shogi::preset_checkpoint::PresetOrigin;
using kadoka::shogi::preset_training::run_preset_training;
using kadoka::trainer_v1::KeyMode;
using kadoka::training_sample::Candidate;
using kadoka::training_sample::TrainingSample;

namespace {

// 失敗した検査の件数。check が加算し、main の戻り値に使う。
int g_failures = 0;

// 平手の初期局面と、そこから 7g7f と進めた局面
const std::string kStartSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
const std::string kAfter7g7f = "lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 2";

// {
//   責務: [check: 条件を1件検査し、失敗なら説明を表示して件数を増やす],
//   引数: [ok: 検査する条件の結果] [what: 検査内容の説明],
//   戻り値: [],
//   副作用: [失敗時は標準エラーへ表示し g_failures を増やす]
// }
void check(bool ok, const std::string& what) {
    if (!ok) {
        ++g_failures;
        std::fprintf(stderr, "FAILED: %s\n", what.c_str());
    }
}

// {
//   責務: [expect_invalid: 関数が std::invalid_argument で拒否されるかを検査する],
//   引数: [action: 検査する操作] [what: 検査内容の説明],
//   戻り値: [bool: invalid_argument で拒否されたら true]
// }
bool expect_invalid(const std::function<void()>& action, const std::string& what) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "  unexpected exception for %s: %s\n", what.c_str(), error.what());
        return false;
    }
    std::fprintf(stderr, "  no exception for %s\n", what.c_str());
    return false;
}

// {
//   責務: [TempDirectory: テスト用の一時directoryを作り、破棄時に削除する],
//   フィールド: [path: 一時directoryのpath]
// }
struct TempDirectory {
    std::filesystem::path path;

    // {
    //   責務: [TempDirectory: 一意な名前の一時directoryを作る],
    //   引数: [],
    //   戻り値: [],
    //   副作用: [directoryを作成する]
    // }
    TempDirectory() {
        const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path() / ("kadoka-preset-training-test-" + std::to_string(unique));
        std::filesystem::create_directories(path);
    }

    // {
    //   責務: [~TempDirectory: 一時directoryを再帰的に削除する],
    //   引数: [],
    //   戻り値: [],
    //   副作用: [一時directoryとその中身を削除する（失敗は無視する）]
    // }
    ~TempDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

// {
//   責務: [make_manifest: テスト用の Preset manifest を作る],
//   引数: [learning: 学習の扱い],
//   戻り値: [PresetManifest: 検証を通る manifest]
// }
PresetManifest make_manifest(LearningMode learning) {
    PresetManifest manifest;
    manifest.id = "tech-train";
    manifest.version = "1";
    manifest.compatible_games = {"shogi"};
    manifest.learning = learning;
    manifest.config = "{}";
    return manifest;
}

// {
//   責務: [make_sample: 検査を通る sample を作る],
//   引数: [position: 現在局面] [moves: 着手列] [side: 手番] [result: 手番側から見た結果] [chosen: 選んだ手],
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
//   責務: [write_samples: sample を JSON Lines のファイルへ書く],
//   引数: [path: 書き出すファイル] [samples: 書き出す sample の一覧],
//   戻り値: [],
//   副作用: [ファイルを作成または上書きする]
// }
void write_samples(const std::filesystem::path& path, const std::vector<TrainingSample>& samples) {
    std::ofstream out(path, std::ios::binary);
    for (const auto& sample : samples)
        out << kadoka::training_sample::to_json_line(sample) << '\n';
}

// {
//   責務: [test_rejects_untrainable: learning が trainable でない Preset の学習を拒否し、checkpoint を作らないことを検査する],
//   引数: [root: 一時directory],
//   戻り値: []
// }
void test_rejects_untrainable(const std::filesystem::path& root) {
    const auto samples = root / "samples.jsonl";
    write_samples(samples, {make_sample(kAfter7g7f, {"7g7f"}, "w", 1, "7g7f")});
    for (const auto learning : {LearningMode::none, LearningMode::fixed}) {
        const auto manifest = make_manifest(learning);
        PresetCheckpointStore store(root / "fixed", manifest,
                                    kadoka::trainer_v1::training_config_hash(KeyMode::history_aware),
                                    PresetOrigin::user, "", 1);
        check(expect_invalid(
                  [&] {
                      static_cast<void>(
                          run_preset_training(manifest, store, samples, KeyMode::history_aware, "dataset-v1"));
                  },
                  "untrainable"),
              "learning が none と fixed の Preset は学習を拒否する");
        check(!store.load().has_value(), "拒否後は checkpoint が無い");
    }
}

// {
//   責務: [test_run_and_continue: 未学習から学習して保存し、続きから学習できること、不正入力で状態が変わらないことを検査する],
//   引数: [root: 一時directory],
//   戻り値: []
// }
void test_run_and_continue(const std::filesystem::path& root) {
    const auto manifest = make_manifest(LearningMode::trainable);
    const auto config_hash = kadoka::trainer_v1::training_config_hash(KeyMode::history_aware);
    PresetCheckpointStore store(root / "run", manifest, config_hash, PresetOrigin::user, "", 1);

    const auto first = root / "first.jsonl";
    write_samples(
        first, {make_sample(kAfter7g7f, {"7g7f"}, "w", 1, "7g7f"), make_sample(kAfter7g7f, {"7g7f"}, "w", 0, "2g2f")});
    const auto r1 = run_preset_training(manifest, store, first, KeyMode::history_aware, "dataset-v1");
    check(r1.added == 2 && r1.total == 2, "未学習から2件を学習し総数2になる");
    check(store.load().has_value(), "保存後は checkpoint が読める");

    const auto second = root / "second.jsonl";
    write_samples(second, {make_sample(kAfter7g7f, {"7g7f"}, "w", 1, "7g7f")});
    const auto r2 = run_preset_training(manifest, store, second, KeyMode::history_aware, "dataset-v1");
    check(r2.added == 1 && r2.total == 3, "保存済みの checkpoint から続けて学習し総数3になる");

    const auto latest_before = store.load();
    const auto empty = root / "empty.jsonl";
    write_samples(empty, {});
    check(expect_invalid(
              [&] {
                  static_cast<void>(run_preset_training(manifest, store, empty, KeyMode::history_aware, "dataset-v1"));
              },
              "empty samples"),
          "取り込みが0件の学習は拒否する");
    const auto broken = root / "broken.jsonl";
    {
        std::ofstream out(broken, std::ios::binary);
        out << kadoka::training_sample::to_json_line(make_sample(kAfter7g7f, {"7g7f"}, "w", 1, "7g7f")) << '\n';
        out << "{not json}\n";
    }
    check(expect_invalid(
              [&] {
                  static_cast<void>(run_preset_training(manifest, store, broken, KeyMode::history_aware, "dataset-v1"));
              },
              "broken samples"),
          "不正行を含む学習は拒否する");
    check(store.load() == latest_before, "拒否された学習では checkpoint が変わらない");

    check(expect_invalid(
              [&] { static_cast<void>(run_preset_training(manifest, store, first, KeyMode::history_aware, "")); },
              "empty dataset"),
          "dataset_version が空の学習は拒否する");
}

} // namespace

// {
//   責務: [main: Preset 学習テンプレートの検査を実行し、失敗件数を戻り値にする],
//   戻り値: [int: 失敗が0件なら0]
// }
int main() {
    TempDirectory dir;
    test_rejects_untrainable(dir.path);
    test_run_and_continue(dir.path);
    if (g_failures == 0)
        std::printf("preset_training_test: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
