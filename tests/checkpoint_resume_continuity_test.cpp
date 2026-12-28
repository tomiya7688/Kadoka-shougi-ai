#include "kadoka/training/checkpoint_manager.hpp"
#include "kadoka/training/checkpoint_store.hpp"

#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

// {
//   責務: [TrainingRun: 決定的な学習ループの再開に必要な状態を保持する],
//   フィールド: [step: 完了したoptimizer更新数] [cursor: dataset読取位置] [weights: モデル重み]
//              [velocity: SGD momentumのoptimizer状態] [rng: 入力生成に使う乱数生成器],
//   補足: [テスト専用の最小モデル。重みは線形回帰、更新はmomentum付きSGD]
// }
struct TrainingRun {
    std::uint64_t step = 0;
    std::uint64_t cursor = 0;
    std::vector<double> weights;
    std::vector<double> velocity;
    std::mt19937_64 rng;
};

// {
//   責務: [make_initial_run: 全テストで共通の初期学習状態を作る],
//   処理: [1: 固定seedの乱数生成器を作る] [2: 重みとoptimizer状態を0で初期化する],
//   引数: [],
//   戻り値: [TrainingRun: step 0の学習状態]
// }
TrainingRun make_initial_run() {
    TrainingRun run;
    run.rng.seed(20261221);
    run.weights.assign(4, 0.5);
    run.velocity.assign(4, 0.0);
    return run;
}

// {
//   責務: [train_one_step: 1回のmomentum付きSGD更新を決定的に行う],
//   処理: [1: 乱数から入力と教師値を引く] [2: 誤差を計算し勾配でvelocityを更新する] [3: 重みを更新しstep・cursorを進める],
//   引数: [run: 更新対象の学習状態],
//   戻り値: []
// }
void train_one_step(TrainingRun& run) {
    std::uniform_real_distribution<double> dist(-1.0, 1.0);
    std::vector<double> input(run.weights.size());
    for (double& value : input)
        value = dist(run.rng);
    const double target = dist(run.rng);

    double prediction = 0.0;
    for (std::size_t i = 0; i < input.size(); ++i)
        prediction += run.weights[i] * input[i];
    const double error = prediction - target;

    for (std::size_t i = 0; i < input.size(); ++i) {
        const double gradient = error * input[i];
        run.velocity[i] = 0.9 * run.velocity[i] + gradient;
        run.weights[i] -= 0.01 * run.velocity[i];
    }
    ++run.step;
    ++run.cursor;
}

// {
//   責務: [to_bytes: double列をlittle-endian相当のbyte列へ符号化する],
//   処理: [1: 各doubleのbit列をmemcpyで取り出す] [2: byte列へ連結する],
//   引数: [values: 符号化するdouble列],
//   戻り値: [std::vector<std::uint8_t>: 符号化したbyte列]
// }
std::vector<std::uint8_t> to_bytes(const std::vector<double>& values) {
    std::vector<std::uint8_t> bytes(values.size() * sizeof(double));
    if (!values.empty())
        std::memcpy(bytes.data(), values.data(), bytes.size());
    return bytes;
}

// {
//   責務: [from_bytes: to_bytesで作ったbyte列をdouble列へ復元する],
//   処理: [1: byte数が要素幅の倍数か検証する] [2: memcpyで復元する],
//   引数: [bytes: 復元するbyte列],
//   戻り値: [std::vector<double>: 復元したdouble列],
//   エラー: [byte数が不正ならruntime_error]
// }
std::vector<double> from_bytes(const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() % sizeof(double) != 0)
        throw std::runtime_error("double vector byte size is invalid");
    std::vector<double> values(bytes.size() / sizeof(double));
    if (!values.empty())
        std::memcpy(values.data(), bytes.data(), bytes.size());
    return values;
}

// {
//   責務: [u64_to_bytes: 読取位置などの64bit整数を8byteへ符号化する],
//   処理: [1: 下位byteから順に8byteへ分解する],
//   引数: [value: 符号化する整数],
//   戻り値: [std::vector<std::uint8_t>: 8byteの列]
// }
std::vector<std::uint8_t> u64_to_bytes(std::uint64_t value) {
    std::vector<std::uint8_t> bytes(8);
    for (std::size_t i = 0; i < bytes.size(); ++i)
        bytes[i] = static_cast<std::uint8_t>(value >> (8 * i));
    return bytes;
}

// {
//   責務: [bytes_to_u64: u64_to_bytesで作った8byteを整数へ復元する],
//   処理: [1: byte数を検証する] [2: 下位byteから組み立てる],
//   引数: [bytes: 8byteの列],
//   戻り値: [std::uint64_t: 復元した整数],
//   エラー: [byte数が8でなければruntime_error]
// }
std::uint64_t bytes_to_u64(const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() != 8)
        throw std::runtime_error("cursor byte size is invalid");
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < bytes.size(); ++i)
        value |= static_cast<std::uint64_t>(bytes[i]) << (8 * i);
    return value;
}

// {
//   責務: [rng_to_bytes: 乱数生成器の内部状態を標準の文字列表現でbyte列にする],
//   処理: [1: mt19937_64の標準出力表現を書き出す] [2: 文字列のbyte列へ変換する],
//   引数: [rng: 保存する乱数生成器],
//   戻り値: [std::vector<std::uint8_t>: 乱数状態のbyte列]
// }
std::vector<std::uint8_t> rng_to_bytes(const std::mt19937_64& rng) {
    std::ostringstream out;
    out << rng;
    const std::string text = out.str();
    return std::vector<std::uint8_t>(text.begin(), text.end());
}

// {
//   責務: [rng_from_bytes: rng_to_bytesで保存した乱数状態を復元する],
//   処理: [1: byte列を文字列へ戻す] [2: 標準入力表現から乱数生成器を読み込む],
//   引数: [bytes: 乱数状態のbyte列],
//   戻り値: [std::mt19937_64: 復元した乱数生成器],
//   エラー: [読込に失敗したらruntime_error]
// }
std::mt19937_64 rng_from_bytes(const std::vector<std::uint8_t>& bytes) {
    std::istringstream in(std::string(bytes.begin(), bytes.end()));
    std::mt19937_64 rng;
    in >> rng;
    if (!in)
        throw std::runtime_error("rng state could not be restored");
    return rng;
}

// {
//   責務: [to_checkpoint: 学習状態を checkpoint の状態へ変換する],
//   処理: [1: 重み・optimizer・RNG・cursorをbyte列にする] [2: 設定hashとdataset版を付けて返す],
//   引数: [run: 保存する学習状態],
//   戻り値: [kadoka::training::CheckpointState: 保存用の状態]
// }
kadoka::training::CheckpointState to_checkpoint(const TrainingRun& run) {
    kadoka::training::CheckpointState state;
    state.epoch = 1;
    state.step = run.step;
    state.weights = to_bytes(run.weights);
    state.optimizer_state = to_bytes(run.velocity);
    state.rng_state = rng_to_bytes(run.rng);
    state.dataset_cursor = u64_to_bytes(run.cursor);
    state.training_config_hash = "sha256:resume-continuity-config";
    state.dataset_version = "dataset-resume-continuity";
    state.metrics = {{"loss", 0.25}};
    return state;
}

// {
//   責務: [from_checkpoint: 読み込んだcheckpoint状態から学習を再開できる形へ戻す],
//   処理: [1: 重み・optimizer・RNG・cursorをbyte列から復元する] [2: stepを復元する],
//   引数: [state: 読み込んだcheckpoint状態],
//   戻り値: [TrainingRun: 再開用の学習状態],
//   エラー: [復元できない形式ならruntime_error]
// }
TrainingRun from_checkpoint(const kadoka::training::CheckpointState& state) {
    TrainingRun run;
    run.step = state.step;
    run.cursor = bytes_to_u64(state.dataset_cursor);
    run.weights = from_bytes(state.weights);
    run.velocity = from_bytes(state.optimizer_state);
    run.rng = rng_from_bytes(state.rng_state);
    return run;
}

// {
//   責務: [same_run: 2つの学習状態が再開後の全要素で一致するかを判定する],
//   処理: [1: step・cursor・重み・optimizer状態を比較する] [2: 乱数生成器の内部状態を比較する],
//   引数: [left: 比較する一方の状態] [right: 比較する他方の状態],
//   戻り値: [bool: 全要素が一致すればtrue]
// }
bool same_run(const TrainingRun& left, const TrainingRun& right) {
    return left.step == right.step && left.cursor == right.cursor && left.weights == right.weights &&
           left.velocity == right.velocity && left.rng == right.rng;
}

// {
//   責務: [verify_latest_resume: CheckpointManagerのlatest pointerから再開しても中断なしの学習と一致することを検証する],
//   処理: [1: 中断なしで10 stepの基準結果を作る] [2: 4 stepの状態をsave_latestで保存する]
//         [3: managerを作り直してlatest_pathから読み直す] [4: 残り6 stepを進めて基準と比較する],
//   引数: [directory: 検証用の一時directory],
//   戻り値: [void: 一致すれば正常終了する],
//   エラー: [latest pointerが復元できない、または学習状態が一致しない場合はruntime_error],
//   補足: [Issue #9 の latest pointer と resume state 復元の完了条件を確認する（periodic_keep は 1 とする）]
// }
void verify_latest_resume(const std::filesystem::path& directory) {
    using kadoka::training::CheckpointCompatibility;
    using kadoka::training::CheckpointManager;
    using kadoka::training::load_checkpoint;

    const std::filesystem::path manager_directory = directory / "latest";
    std::filesystem::create_directories(manager_directory);

    TrainingRun reference = make_initial_run();
    for (int i = 0; i < 10; ++i)
        train_one_step(reference);

    TrainingRun interrupted = make_initial_run();
    for (int i = 0; i < 4; ++i)
        train_one_step(interrupted);
    {
        CheckpointManager manager(manager_directory, 1);
        manager.save_latest(to_checkpoint(interrupted));
    }

    // 保存側の状態に頼らず、新しいmanagerがlatest pointerから読み直せることを確認する。
    const CheckpointManager reopened(manager_directory, 1);
    const auto latest = reopened.latest_path();
    if (!latest)
        throw std::runtime_error("latest pointer was not restored by a new manager");

    const auto loaded = load_checkpoint(
        *latest, CheckpointCompatibility{"sha256:resume-continuity-config", "dataset-resume-continuity"});
    TrainingRun resumed = from_checkpoint(loaded);
    if (resumed.step != 4)
        throw std::runtime_error("latest checkpoint step does not match the saved step");
    for (int i = 0; i < 6; ++i)
        train_one_step(resumed);

    if (!same_run(resumed, reference))
        throw std::runtime_error("resume from latest pointer diverged from uninterrupted training");
}

// {
//   責務: [verify_latest_after_clock_reset: 時計が戻った後の保存でもlatestが新しいcheckpointを指すことを確認する],
//   処理: [1: 大きい世代と桁数の少ない世代の古いpointerを置く] [2: 新しいmanagerで保存する]
//         [3: latest_pathが新しい保存を指すことを確認する],
//   引数: [directory: テスト用の作業directory],
//   戻り値: [],
//   エラー: [古いcheckpointが選ばれた場合はruntime_error]
// }
void verify_latest_after_clock_reset(const std::filesystem::path& directory) {
    const std::filesystem::path managed = directory / "clock-reset";
    kadoka::training::CheckpointManager first(managed, 1);
    TrainingRun run = make_initial_run();
    const auto old_checkpoint = first.save_latest(to_checkpoint(run));
    // 再起動前の世代（現在の時計より大きい値）と、文字列順では後ろになる短い世代を再現する。
    for (const char* generation : {"9000000000000000000", "9"}) {
        std::ofstream pointer(managed / (std::string("latest.pointer.") + generation), std::ios::binary);
        pointer << old_checkpoint.filename().string() << "\n\n";
        if (!pointer)
            throw std::runtime_error("could not prepare the old pointer fixture");
    }
    train_one_step(run);
    kadoka::training::CheckpointManager restarted(managed, 1);
    const auto new_checkpoint = restarted.save_latest(to_checkpoint(run));
    const auto latest = restarted.latest_path();
    if (!latest || *latest != new_checkpoint)
        throw std::runtime_error("latest pointer kept the checkpoint saved before the clock reset");
}

} // namespace

// {
//   責務: [main: 保存・再開後の学習が中断なしの学習と完全に一致することを検証する],
//   処理: [1: 中断なしで10 stepの基準結果を作る] [2: 4 step後に保存しload後に残り6 stepを進める]
//         [3: 基準と一致することを確認し、RNGを復元しない場合は一致しないことも確認する]
//         [4: CheckpointManagerのlatest pointerから再開しても一致することを確認する],
//   引数: [],
//   戻り値: [int: 成功なら0、検証失敗なら1]
// }
int main() {
    using kadoka::training::CheckpointCompatibility;
    using kadoka::training::load_checkpoint;
    using kadoka::training::save_checkpoint;

    const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path directory =
        std::filesystem::temp_directory_path() / ("kadoka-resume-continuity-test-" + std::to_string(unique));
    try {
        std::filesystem::create_directories(directory);
        const std::filesystem::path checkpoint_path = directory / "resume-step-4.ckpt";

        TrainingRun reference = make_initial_run();
        for (int i = 0; i < 10; ++i)
            train_one_step(reference);

        TrainingRun interrupted = make_initial_run();
        for (int i = 0; i < 4; ++i)
            train_one_step(interrupted);
        save_checkpoint(checkpoint_path, to_checkpoint(interrupted));

        const auto loaded = load_checkpoint(
            checkpoint_path, CheckpointCompatibility{"sha256:resume-continuity-config", "dataset-resume-continuity"});
        TrainingRun resumed = from_checkpoint(loaded);
        if (resumed.step != 4)
            throw std::runtime_error("resumed step does not match the saved step");
        for (int i = 0; i < 6; ++i)
            train_one_step(resumed);

        if (!same_run(resumed, reference))
            throw std::runtime_error("resumed training diverged from uninterrupted training");

        // 乱数状態を復元しない場合は結果が変わることを確認し、上の一致検査が意味を持つことを保証する。
        TrainingRun without_rng = from_checkpoint(loaded);
        without_rng.rng.seed(1);
        for (int i = 0; i < 6; ++i)
            train_one_step(without_rng);
        if (same_run(without_rng, reference))
            throw std::runtime_error("continuity test does not depend on restored RNG state");

        verify_latest_resume(directory);
        verify_latest_after_clock_reset(directory);

        std::filesystem::remove_all(directory);
        std::cout << "checkpoint_resume_continuity_test passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::error_code ignored;
        std::filesystem::remove_all(directory, ignored);
        std::cerr << error.what() << '\n';
        return 1;
    }
}
