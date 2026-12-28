#include "kadoka/trainer_v1/trainer_v1.hpp"
#include "kadoka/training/checkpoint_manager.hpp"
#include "kadoka/training_sample/training_sample.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

using kadoka::trainer_v1::add_json_lines;
using kadoka::trainer_v1::KeyMode;
using kadoka::trainer_v1::load_trainer_checkpoint;
using kadoka::trainer_v1::save_trainer_checkpoint;
using kadoka::trainer_v1::TrainerV1;
using kadoka::training::CheckpointManager;
using kadoka::training_sample::Candidate;
using kadoka::training_sample::TrainingSample;

namespace {

// 平手の初期局面と、そこから 7g7f と進めた局面（手番は交互に変わる）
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
//   責務: [expect_throw: 関数が指定の例外型を送出することを検査する],
//   引数: [action: 検査する処理] [what: 検査内容の説明]
//   戻り値: []
// }
template <typename Error> void expect_throw(const std::function<void()>& action, const std::string& what) {
    try {
        action();
        check(false, what + " (no exception)");
    } catch (const Error&) {
        check(true, what);
    } catch (const std::exception& error) {
        check(false, what + " (wrong exception: " + error.what() + ")");
    }
}

// {
//   責務: [make_sample: 検査用の正しいsampleを作る],
//   処理: [初期局面は平手、履歴と現在局面・手番は呼び出し側が与える],
//   引数: [position: 現在局面] [moves: 着手列] [side: 現在の手番] [result: 手番側から見た結果] [chosen: 選んだ手（7g7f か 2g2f）],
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
//   責務: [TempDir: 一時directoryを作り、破棄時に再帰的に削除する（RAII）],
//   フィールド: [path: 作成したdirectory]
// }
struct TempDir {
    std::filesystem::path path;

    // {
    //   責務: [TempDir: 一意な名前のdirectoryを作る],
    //   引数: [name: 名前の接頭辞],
    //   戻り値: [],
    //   副作用: [directoryを作成する]
    // }
    explicit TempDir(const std::string& name) {
        const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path() / (name + "-" + std::to_string(unique));
        std::filesystem::create_directories(path);
    }

    // {
    //   責務: [~TempDir: directoryを再帰的に削除する],
    //   引数: [],
    //   戻り値: [],
    //   副作用: [directoryを削除する（失敗は無視する）]
    // }
    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

// 同じ局面（7g7f 後）へ至る2つの経路。着手数が違うが手番は同じ（後手番）。
const std::vector<std::string> kShortPath{"7g7f"};
const std::vector<std::string> kLongPath{"2g2f", "8c8d", "7g7f"};

// {
//   責務: [test_path_differentiation: 同じ局面でも履歴が違えばhistory-awareで別keyになり、position-onlyでは同じkeyになることを確かめる],
//   処理: [2経路の key を作って比べる] [両 mode で統計の件数を確かめる],
//   引数: [],
//   戻り値: []
// }
void test_path_differentiation() {
    const TrainingSample short_path = make_sample(kAfter7g7f, kShortPath, "w", 1, "7g7f");
    const TrainingSample long_path = make_sample(kAfter7g7f, kLongPath, "w", 1, "7g7f");

    const auto history_short = TrainerV1::make_key(KeyMode::history_aware, short_path);
    const auto history_long = TrainerV1::make_key(KeyMode::history_aware, long_path);
    check(history_short != history_long, "history-aware: 同一局面・異履歴は別keyになる");

    const auto position_short = TrainerV1::make_key(KeyMode::position_only, short_path);
    const auto position_long = TrainerV1::make_key(KeyMode::position_only, long_path);
    check(position_short == position_long, "position-only: 同一局面なら履歴が違っても同じkeyになる");

    TrainerV1 history_trainer(KeyMode::history_aware);
    history_trainer.add(short_path);
    history_trainer.add(long_path);
    check(history_trainer.stats().size() == 2, "history-aware: 統計のkeyは2件になる");

    TrainerV1 position_trainer(KeyMode::position_only);
    position_trainer.add(short_path);
    position_trainer.add(long_path);
    check(position_trainer.stats().size() == 1, "position-only: 統計のkeyは1件になる");
    check(position_trainer.stats().begin()->second.count == 2, "position-only: 件数は2になる");

    // 着手列の順序も経路の違いとして区別する（長さ付きの正準表現）
    const TrainingSample reordered = make_sample(kAfter7g7f, {"8c8d", "2g2f", "7g7f"}, "w", 1, "7g7f");
    check(TrainerV1::make_key(KeyMode::history_aware, reordered) != history_long,
          "history-aware: 着手列の順序が違えば別keyになる");
}

// {
//   責務: [test_statistics: 件数・手番視点の結果の平均・chosen_move件数が正しく更新されることを確かめる],
//   処理: [同じ局面の4件を取り込み、統計を確かめる],
//   引数: [],
//   戻り値: []
// }
void test_statistics() {
    TrainerV1 trainer(KeyMode::position_only);
    trainer.add(make_sample(kAfter7g7f, kShortPath, "w", 1, "7g7f"));
    trainer.add(make_sample(kAfter7g7f, kShortPath, "w", 0, "2g2f"));
    trainer.add(make_sample(kAfter7g7f, kShortPath, "w", -1, "7g7f"));
    trainer.add(make_sample(kAfter7g7f, kShortPath, "w", 1, "7g7f"));

    check(trainer.accepted_count() == 4, "統計: 取り込み件数は4");
    check(trainer.stats().size() == 1, "統計: keyは1件");
    const auto& statistics = trainer.stats().begin()->second;
    check(statistics.count == 4, "統計: 件数は4");
    check(statistics.mean_result() == 0.25, "統計: 結果の平均は0.25（合計1・件数4）");
    check(statistics.chosen_counts.at("7g7f") == 3, "統計: 7g7f の chosen 件数は3");
    check(statistics.chosen_counts.at("2g2f") == 1, "統計: 2g2f の chosen 件数は1");
}

// {
//   責務: [test_order_independence: 取り込み順を変えても統計が同じになることを確かめる],
//   処理: [同じ sample 群を正順と逆順で取り込み、学習器の比較と直列化の一致を見る],
//   引数: [],
//   戻り値: []
// }
void test_order_independence() {
    const std::vector<TrainingSample> samples{
        make_sample(kAfter7g7f, kShortPath, "w", 1, "7g7f"),
        make_sample(kAfter7g7f, kLongPath, "w", -1, "2g2f"),
        make_sample(kAfter7g7f, kShortPath, "w", 0, "7g7f"),
        make_sample(kStartSfen, {}, "b", 1, "2g2f"),
    };

    TrainerV1 forward(KeyMode::history_aware);
    for (const auto& sample : samples)
        forward.add(sample);

    TrainerV1 backward(KeyMode::history_aware);
    for (auto it = samples.rbegin(); it != samples.rend(); ++it)
        backward.add(*it);

    check(forward == backward, "取り込み順: 逆順でも統計が一致する");
    check(forward.serialize_stats() == backward.serialize_stats(), "取り込み順: 直列化の結果も一致する");
}

// {
//   責務: [test_rejects_invalid_sample: 不正な sample を拒否し、統計を変えないことを確かめる],
//   処理: [不正な sample を1件ずつ add して例外と件数の不変を確かめる],
//   引数: [],
//   戻り値: []
// }
void test_rejects_invalid_sample() {
    TrainerV1 trainer(KeyMode::history_aware);
    trainer.add(make_sample(kAfter7g7f, kShortPath, "w", 1, "7g7f"));
    const TrainerV1 before = trainer;

    TrainingSample bad_result = make_sample(kAfter7g7f, kShortPath, "w", 2, "7g7f");
    TrainingSample bad_chosen = make_sample(kAfter7g7f, kShortPath, "w", 1, "7g7f");
    bad_chosen.chosen_move = "3c3d";
    TrainingSample bad_model = make_sample(kAfter7g7f, kShortPath, "w", 1, "7g7f");
    bad_model.model_id.clear();
    TrainingSample bad_side = make_sample(kAfter7g7f, kShortPath, "b", 1, "7g7f");

    expect_throw<std::invalid_argument>([&] { trainer.add(bad_result); }, "不正: result が範囲外");
    expect_throw<std::invalid_argument>([&] { trainer.add(bad_chosen); }, "不正: chosen_move が candidates に無い");
    expect_throw<std::invalid_argument>([&] { trainer.add(bad_model); }, "不正: model_id が空");
    expect_throw<std::invalid_argument>([&] { trainer.add(bad_side); }, "不正: 手番と履歴の parity が合わない");
    check(trainer == before, "不正な sample の後も統計と件数は変わらない");
}

// {
//   責務: [test_json_lines: JSON Lines を読んで集計する経路と、不正行での不変を確かめる],
//   処理: [正しい2件を書き出して集計する] [不正行を含むファイルでは何も取り込まないことを確かめる],
//   引数: [],
//   戻り値: []
// }
void test_json_lines() {
    TempDir dir("kadoka-trainer-v1-jsonl");
    const auto good_path = dir.path / "good.jsonl";
    {
        std::ofstream out(good_path);
        out << kadoka::training_sample::to_json_line(make_sample(kAfter7g7f, kShortPath, "w", 1, "7g7f")) << '\n';
        out << kadoka::training_sample::to_json_line(make_sample(kAfter7g7f, kLongPath, "w", 0, "2g2f")) << '\n';
    }
    TrainerV1 trainer(KeyMode::history_aware);
    check(add_json_lines(trainer, good_path) == 2, "JSON Lines: 2件を取り込む");
    check(trainer.accepted_count() == 2, "JSON Lines: 集計件数は2");
    check(trainer.stats().size() == 2, "JSON Lines: 経路の違う2件は別keyになる");

    const auto bad_path = dir.path / "bad.jsonl";
    {
        std::ofstream out(bad_path);
        out << kadoka::training_sample::to_json_line(make_sample(kAfter7g7f, kShortPath, "w", 1, "7g7f")) << '\n';
        out << "{ broken\n";
    }
    const TrainerV1 before = trainer;
    expect_throw<std::invalid_argument>([&] { add_json_lines(trainer, bad_path); }, "JSON Lines: 不正行は拒否する");
    check(trainer == before, "JSON Lines: 不正行を含む場合は統計を変えない");
}

// {
//   責務: [test_checkpoint_round_trip: checkpointへの保存と読込で統計が一致し、設定・datasetの不一致を拒否することを確かめる],
//   処理: [保存して latest から読み直す] [mode と dataset の不一致を拒否する] [空のdataset版を拒否する],
//   引数: [],
//   戻り値: []
// }
void test_checkpoint_round_trip() {
    TempDir dir("kadoka-trainer-v1-checkpoint");
    CheckpointManager manager(dir.path / "checkpoints", 2);

    TrainerV1 trainer(KeyMode::history_aware);
    trainer.add(make_sample(kAfter7g7f, kShortPath, "w", 1, "7g7f"));
    trainer.add(make_sample(kAfter7g7f, kLongPath, "w", -1, "2g2f"));
    trainer.add(make_sample(kStartSfen, {}, "b", 0, "7g7f"));

    save_trainer_checkpoint(manager, trainer, "dataset-v1");
    const auto latest = manager.latest_path();
    check(latest.has_value(), "checkpoint: latest が作られる");
    if (!latest)
        return;

    const TrainerV1 restored = load_trainer_checkpoint(*latest, KeyMode::history_aware, "dataset-v1");
    check(restored == trainer, "checkpoint: 保存→読込で統計が一致する");
    check(restored.accepted_count() == 3, "checkpoint: 取り込み件数が一致する");

    expect_throw<std::runtime_error>([&] { load_trainer_checkpoint(*latest, KeyMode::position_only, "dataset-v1"); },
                                     "checkpoint: keyの作り方が違えば拒否する");
    expect_throw<std::runtime_error>([&] { load_trainer_checkpoint(*latest, KeyMode::history_aware, "dataset-v2"); },
                                     "checkpoint: dataset版が違えば拒否する");
    expect_throw<std::invalid_argument>([&] { save_trainer_checkpoint(manager, trainer, ""); },
                                        "checkpoint: dataset版が空なら保存を拒否する");

    // 統計の直列化は破損を拒否する（先頭の識別子・末尾の余分なbyte）
    auto bytes = trainer.serialize_stats();
    check(TrainerV1::deserialize_stats(KeyMode::history_aware, bytes) == trainer, "直列化: 往復で一致する");
    auto corrupted = bytes;
    corrupted[0] = 'X';
    expect_throw<std::runtime_error>(
        [&] { static_cast<void>(TrainerV1::deserialize_stats(KeyMode::history_aware, corrupted)); },
        "直列化: 識別子が不正なら拒否する");
    auto trailing = bytes;
    trailing.push_back(0);
    expect_throw<std::runtime_error>(
        [&] { static_cast<void>(TrainerV1::deserialize_stats(KeyMode::history_aware, trailing)); },
        "直列化: 末尾の余分なbyteを拒否する");
}

} // namespace

int main() {
    test_path_differentiation();
    test_statistics();
    test_order_independence();
    test_rejects_invalid_sample();
    test_json_lines();
    test_checkpoint_round_trip();

    if (g_failures != 0) {
        std::cerr << g_failures << " trainer_v1 check(s) failed\n";
        return 1;
    }
    std::cout << "trainer_v1_test passed\n";
    return 0;
}
