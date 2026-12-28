#include "kadoka/training/checkpoint_store.hpp"

#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

// {
//   責務: [ResumeProgress: 再開連続性テストで扱う学習進行状態を保持する],
//   フィールド: [step: 完了済みoptimizer step] [weights: 学習中の重み] [momentum: optimizer状態]
//              [learning_rate: scheduler状態] [rng: 学習中の乱数生成器] [cursor: dataset読取位置]
// }
struct ResumeProgress {
    std::uint64_t step = 0;
    std::vector<double> weights;
    std::vector<double> momentum;
    double learning_rate = 0.0;
    std::mt19937_64 rng{20261020};
    std::uint64_t cursor = 0;
};

// {
//   責務: [encode_doubles: double列をlittle-endianのIEEE 754 bit列としてbyte列へ符号化する],
//   処理: [1: 各値のbit表現を取り出す] [2: 下位byteから順に連結する],
//   引数: [values: 符号化する数値列],
//   戻り値: [std::vector<std::uint8_t>: 値ごと8 byteのbyte列]
// }
std::vector<std::uint8_t> encode_doubles(const std::vector<double>& values) {
    std::vector<std::uint8_t> bytes;
    for (const double value : values) {
        const auto bits = std::bit_cast<std::uint64_t>(value);
        for (unsigned shift = 0; shift < 64; shift += 8)
            bytes.push_back(static_cast<std::uint8_t>((bits >> shift) & 0xffU));
    }
    return bytes;
}

// {
//   責務: [decode_doubles: encode_doublesで作ったbyte列を数値列へ戻す],
//   処理: [1: 長さが8 byteの倍数か確認する] [2: 8 byteずつbit列を組み立てdoubleへ変換する],
//   引数: [bytes: 復元するbyte列],
//   戻り値: [std::vector<double>: 復元した数値列],
//   エラー: [長さが8 byteの倍数でなければruntime_error]
// }
std::vector<double> decode_doubles(const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() % 8 != 0)
        throw std::runtime_error("encoded double block has an invalid length");
    std::vector<double> values;
    for (std::size_t index = 0; index < bytes.size(); index += 8) {
        std::uint64_t bits = 0;
        for (unsigned shift = 0; shift < 64; shift += 8)
            bits |= static_cast<std::uint64_t>(bytes[index + shift / 8]) << shift;
        values.push_back(std::bit_cast<double>(bits));
    }
    return values;
}

// {
//   責務: [to_bytes: 文字列をcheckpointのbyte列へ変換する],
//   引数: [text: 変換する文字列],
//   戻り値: [std::vector<std::uint8_t>: 文字列と同じbyte列]
// }
std::vector<std::uint8_t> to_bytes(const std::string& text) {
    return std::vector<std::uint8_t>(text.begin(), text.end());
}

// {
//   責務: [from_bytes: checkpointのbyte列を文字列へ戻す],
//   引数: [bytes: 戻すbyte列],
//   戻り値: [std::string: byte列と同じ内容の文字列]
// }
std::string from_bytes(const std::vector<std::uint8_t>& bytes) {
    return std::string(bytes.begin(), bytes.end());
}

// {
//   責務: [advance_training: 1 optimizer stepを決定的に進め、乱数・scheduler・dataset cursorも更新する],
//   処理: [1: 乱数由来の微小ノイズ付き勾配でmomentum更新する] [2: learning rateを減衰させる] [3: step・cursorを進める],
//   引数: [progress: 更新する学習進行状態],
//   戻り値: []
// }
void advance_training(ResumeProgress& progress) {
    constexpr std::array<double, 3> kTargets = {0.5, -0.25, 1.0};
    for (std::size_t index = 0; index < progress.weights.size(); ++index) {
        const double noise = static_cast<double>(progress.rng() % 2001U) / 1000.0 - 1.0;
        const double gradient = (progress.weights[index] - kTargets[index]) + 0.001 * noise;
        progress.momentum[index] = 0.9 * progress.momentum[index] + gradient;
        progress.weights[index] -= progress.learning_rate * progress.momentum[index];
    }
    progress.learning_rate *= 0.9;
    ++progress.step;
    ++progress.cursor;
}

// {
//   責務: [make_initial_progress: 連続性テストの初期学習状態を作る],
//   引数: [],
//   戻り値: [ResumeProgress: step 0の初期状態]
// }
ResumeProgress make_initial_progress() {
    ResumeProgress progress;
    progress.weights = {0.0, 0.0, 0.0};
    progress.momentum = {0.0, 0.0, 0.0};
    progress.learning_rate = 0.1;
    return progress;
}

// {
//   責務: [to_checkpoint: 学習進行状態をCheckpointStateへ符号化する],
//   処理: [1: 重み・optimizer・schedulerをdouble列として符号化する] [2: 乱数状態を標準出力表現で保存する]
//         [3: dataset cursorを文字列として保存する],
//   引数: [progress: 保存する学習進行状態],
//   戻り値: [CheckpointState: checkpoint保存用の状態]
// }
kadoka::training::CheckpointState to_checkpoint(const ResumeProgress& progress) {
    kadoka::training::CheckpointState state;
    state.epoch = 0;
    state.step = progress.step;
    state.weights = encode_doubles(progress.weights);
    state.optimizer_state = encode_doubles(progress.momentum);
    state.scheduler_state = encode_doubles({progress.learning_rate});
    std::ostringstream rng_text;
    rng_text << progress.rng;
    state.rng_state = to_bytes(rng_text.str());
    state.dataset_cursor = to_bytes(std::to_string(progress.cursor));
    state.training_config_hash = "sha256:resume-continuity-config";
    state.dataset_version = "dataset-resume-continuity";
    state.metrics = {{"loss", 0.5}};
    return state;
}

// {
//   責務: [from_checkpoint: 読み込んだCheckpointStateから学習進行状態を復元する],
//   処理: [1: double列をweights・optimizer・schedulerへ戻す] [2: 乱数状態を読み戻し失敗を検出する]
//         [3: dataset cursorを整数へ戻す],
//   引数: [state: 読み込んだcheckpoint状態],
//   戻り値: [ResumeProgress: 再開用の学習進行状態],
//   エラー: [schedulerや乱数状態が不正ならruntime_error]
// }
ResumeProgress from_checkpoint(const kadoka::training::CheckpointState& state) {
    ResumeProgress progress;
    progress.step = state.step;
    progress.weights = decode_doubles(state.weights);
    progress.momentum = decode_doubles(state.optimizer_state);
    const std::vector<double> scheduler = decode_doubles(state.scheduler_state);
    if (scheduler.size() != 1)
        throw std::runtime_error("resume scheduler state is invalid");
    progress.learning_rate = scheduler[0];
    std::istringstream rng_text(from_bytes(state.rng_state));
    rng_text >> progress.rng;
    if (!rng_text)
        throw std::runtime_error("resume random generator state could not be restored");
    progress.cursor = std::stoull(from_bytes(state.dataset_cursor));
    return progress;
}

// {
//   責務: [verify_resume_continuity:
//   保存・再読込後も重み・optimizer・scheduler・乱数・cursorが連続して進むことを検証する], 処理: [1: 初期状態から6
//   stepを連続実行して基準を作る] [2: 3 stepでcheckpointを保存し再読込する]
//         [3: 再開後に3 step進めて基準とすべての状態・次の乱数を比較する],
//   引数: [directory: checkpointを置く作業directory],
//   戻り値: [],
//   エラー: [いずれかの状態が基準と一致しなければruntime_error]
// }
void verify_resume_continuity(const std::filesystem::path& directory) {
    using kadoka::training::CheckpointCompatibility;
    using kadoka::training::load_checkpoint;
    using kadoka::training::save_checkpoint;

    ResumeProgress reference = make_initial_progress();
    for (unsigned index = 0; index < 6; ++index)
        advance_training(reference);

    ResumeProgress interrupted = make_initial_progress();
    for (unsigned index = 0; index < 3; ++index)
        advance_training(interrupted);
    const std::filesystem::path checkpoint_path = directory / "resume-step-3.ckpt";
    save_checkpoint(checkpoint_path, to_checkpoint(interrupted));
    const auto loaded = load_checkpoint(
        checkpoint_path, CheckpointCompatibility{"sha256:resume-continuity-config", "dataset-resume-continuity"});
    if (loaded.step != 3)
        throw std::runtime_error("resume checkpoint step was not restored");

    ResumeProgress resumed = from_checkpoint(loaded);
    for (unsigned index = 0; index < 3; ++index)
        advance_training(resumed);

    if (resumed.step != reference.step || resumed.cursor != reference.cursor ||
        resumed.learning_rate != reference.learning_rate || resumed.weights != reference.weights ||
        resumed.momentum != reference.momentum)
        throw std::runtime_error("resumed training state diverged from the uninterrupted run");
    if (resumed.rng() != reference.rng())
        throw std::runtime_error("resumed random generator diverged from the uninterrupted run");
}

// {
//   責務: [verify_every_damage_rejected: 1byteの改変・途中切れ・末尾追加をすべて拒否することを検証する（Issue #9）],
//   処理: [1: 全byte位置を1つずつ反転して読込を試す] [2: 全ての長さへの切り詰めを試す] [3: 末尾に1byte足して試す],
//   引数: [source_path: 正常なcheckpoint] [directory: 作業directory],
//   戻り値: [],
//   エラー: [破損したcheckpointを受理した場合はruntime_error]
// }
void verify_every_damage_rejected(const std::filesystem::path& source_path, const std::filesystem::path& directory) {
    std::ifstream input(source_path, std::ios::binary);
    const std::string original((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (original.empty())
        throw std::runtime_error("could not read the damage test source");
    const std::filesystem::path damaged_path = directory / "damaged.ckpt";

    // {
    //   責務: [expect_rejected: 指定内容のcheckpointが読込で拒否されることを確認する],
    //   引数: [content: 書き込む破損内容],
    //   戻り値: [],
    //   エラー: [書込み失敗、または受理された場合はruntime_error]
    // }
    const auto expect_rejected = [&damaged_path](const std::string& content) {
        {
            std::ofstream output(damaged_path, std::ios::binary | std::ios::trunc);
            output << content;
            if (!output)
                throw std::runtime_error("could not write the damage test fixture");
        }
        try {
            (void)kadoka::training::load_checkpoint(damaged_path);
        } catch (const std::runtime_error&) {
            return;
        }
        throw std::runtime_error("damaged checkpoint was accepted");
    };
    for (std::size_t index = 0; index < original.size(); ++index) {
        std::string flipped = original;
        flipped[index] = static_cast<char>(flipped[index] ^ 0x80);
        expect_rejected(flipped);
        expect_rejected(original.substr(0, index));
    }
    expect_rejected(original + '\0');
}

} // namespace

// {
//   責務: [main: checkpoint保存・復元・互換性・破損検出・再開連続性の契約を検証する],
//   処理: [1: 全学習状態をround-tripする] [2: 既存targetと互換性不一致を拒否する]
//         [3: checksum破損と不正入力を検出する] [4: 保存・再開後の学習連続性を検証する],
//   引数: [],
//   戻り値: [int: 成功なら0、検証失敗なら1]
// }
int main() {
    using kadoka::training::CheckpointCompatibility;
    using kadoka::training::CheckpointState;
    using kadoka::training::load_checkpoint;
    using kadoka::training::save_checkpoint;

    const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
    std::filesystem::path directory;
    try {
        for (unsigned attempt = 0; attempt < 32; ++attempt) {
            const auto candidate = std::filesystem::temp_directory_path() /
                                   ("kadoka-checkpoint-test-" + std::to_string(unique) + "-" + std::to_string(attempt));
            std::error_code error;
            if (std::filesystem::create_directory(candidate, error)) {
                directory = candidate;
                break;
            }
            if (error)
                throw std::filesystem::filesystem_error("could not create checkpoint test directory", candidate, error);
        }
        if (directory.empty())
            throw std::runtime_error("could not reserve a unique checkpoint test directory");
        const std::filesystem::path checkpoint_path = directory / "epoch-12-step-340.ckpt";
        const std::filesystem::path corrupt_path = directory / "corrupt.ckpt";

        CheckpointState source;
        source.epoch = 12;
        source.step = 340;
        source.weights = {0, 1, 2, 255};
        source.optimizer_state = {3, 4, 5};
        source.scheduler_state = {6, 7};
        source.rng_state = {8, 9, 10};
        source.dataset_cursor = {11, 12};
        source.training_config_hash = "sha256:training-config-v1";
        source.dataset_version = "dataset-2026-10";
        source.metrics = {{"loss", 0.125}, {"validation_accuracy", 0.875}};

        save_checkpoint(checkpoint_path, source);
        const CheckpointState restored = load_checkpoint(
            checkpoint_path, CheckpointCompatibility{source.training_config_hash, source.dataset_version});
        if (restored.epoch != source.epoch || restored.step != source.step || restored.weights != source.weights ||
            restored.optimizer_state != source.optimizer_state || restored.scheduler_state != source.scheduler_state ||
            restored.rng_state != source.rng_state || restored.dataset_cursor != source.dataset_cursor ||
            restored.training_config_hash != source.training_config_hash ||
            restored.dataset_version != source.dataset_version || restored.metrics != source.metrics)
            throw std::runtime_error("checkpoint round-trip changed saved training state");

        CheckpointState different = source;
        different.weights = {99, 98, 97};
        different.metrics = {{"loss", 0.999}};
        bool rejected = false;
        try {
            save_checkpoint(checkpoint_path, different);
        } catch (const std::filesystem::filesystem_error&) {
            rejected = true;
        }
        const CheckpointState after_rejection = load_checkpoint(checkpoint_path);
        if (!rejected || after_rejection.epoch != source.epoch || after_rejection.step != source.step ||
            after_rejection.weights != source.weights || after_rejection.optimizer_state != source.optimizer_state ||
            after_rejection.scheduler_state != source.scheduler_state ||
            after_rejection.rng_state != source.rng_state || after_rejection.dataset_cursor != source.dataset_cursor ||
            after_rejection.training_config_hash != source.training_config_hash ||
            after_rejection.dataset_version != source.dataset_version || after_rejection.metrics != source.metrics)
            throw std::runtime_error("saving over an existing checkpoint did not fail safely");

        rejected = false;
        try {
            (void)load_checkpoint(checkpoint_path, CheckpointCompatibility{"sha256:other-config", {}});
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        if (!rejected)
            throw std::runtime_error("incompatible training config was accepted");

        rejected = false;
        try {
            (void)load_checkpoint(checkpoint_path, CheckpointCompatibility{{}, "dataset-other"});
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        if (!rejected)
            throw std::runtime_error("incompatible dataset version was accepted");

        std::filesystem::copy_file(checkpoint_path, corrupt_path);
        {
            std::fstream corrupt(corrupt_path, std::ios::binary | std::ios::in | std::ios::out);
            corrupt.seekg(12);
            char byte = 0;
            corrupt.read(&byte, 1);
            if (corrupt.gcount() != 1 || !corrupt)
                throw std::runtime_error("could not read the corruption test byte");
            byte ^= 0x01;
            corrupt.seekp(12);
            corrupt.write(&byte, 1);
            corrupt.close();
            if (!corrupt)
                throw std::runtime_error("could not prepare the corruption test fixture");
        }
        rejected = false;
        try {
            (void)load_checkpoint(corrupt_path);
        } catch (const std::runtime_error& error) {
            rejected = std::string(error.what()).find("checksum mismatch") != std::string::npos;
        }
        if (!rejected)
            throw std::runtime_error("corrupted checkpoint did not fail checksum validation");

        const std::filesystem::path future_path = directory / "future.ckpt";
        std::filesystem::copy_file(checkpoint_path, future_path);
        {
            std::fstream future(future_path, std::ios::binary | std::ios::in | std::ios::out);
            future.seekp(8);
            const char next_version = 2;
            future.write(&next_version, 1);
            future.close();
            if (!future)
                throw std::runtime_error("could not prepare the future version fixture");
        }
        rejected = false;
        try {
            (void)load_checkpoint(future_path);
        } catch (const std::runtime_error& error) {
            rejected = std::string(error.what()).find("format version is unsupported") != std::string::npos;
        }
        if (!rejected)
            throw std::runtime_error("future checkpoint version was not identified");

        const std::filesystem::path truncated_path = directory / "truncated.ckpt";
        std::filesystem::copy_file(checkpoint_path, truncated_path);
        std::filesystem::resize_file(truncated_path, 15);
        rejected = false;
        try {
            (void)load_checkpoint(truncated_path);
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        if (!rejected)
            throw std::runtime_error("truncated checkpoint was accepted");

        CheckpointState invalid = source;
        invalid.weights.clear();
        rejected = false;
        try {
            save_checkpoint(directory / "invalid.ckpt", invalid);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        if (!rejected || std::filesystem::exists(directory / "invalid.ckpt"))
            throw std::runtime_error("checkpoint with missing weights was not rejected before writing");

        verify_every_damage_rejected(checkpoint_path, directory);
        verify_resume_continuity(directory);

        std::filesystem::remove_all(directory);
        std::cout << "checkpoint_store_test passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::error_code ignored;
        if (!directory.empty())
            std::filesystem::remove_all(directory, ignored);
        std::cerr << error.what() << '\n';
        return 1;
    }
}
