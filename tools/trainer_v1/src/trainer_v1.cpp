#include "kadoka/trainer_v1/trainer_v1.hpp"

#include "kadoka/training_sample/training_sample.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace kadoka::trainer_v1 {

namespace {

// 統計バイト列の先頭に置く識別子と、その形式の版。
constexpr char kBlobMagic[4] = {'T', 'R', 'V', '1'};
constexpr std::uint64_t kBlobVersion = 1;

// checkpoint の training_config_hash の接頭辞。keyの作り方を含めて照合する。
constexpr const char* kConfigHashPrefix = "trainer_v1/key=";

// {
//   責務: [mode_code: KeyModeを符号化用の整数へ変換する],
//   処理: [history_aware を 0、position_only を 1 にする],
//   引数: [mode: 変換するKeyMode],
//   戻り値: [uint64_t: 符号化した値]
// }
std::uint64_t mode_code(KeyMode mode) {
    return mode == KeyMode::history_aware ? 0 : 1;
}

// {
//   責務: [mode_name: KeyModeの識別名を返す（checkpointの照合に使う）],
//   引数: [mode: 識別名を得るKeyMode],
//   戻り値: [string: history_aware または position_only]
// }
std::string mode_name(KeyMode mode) {
    return mode == KeyMode::history_aware ? "history_aware" : "position_only";
}

// {
//   責務: [config_hash: checkpointの training_config_hash を keyの作り方から作る],
//   引数: [mode: keyの作り方],
//   戻り値: [string: 学習設定の識別子]
// }
std::string config_hash(KeyMode mode) {
    return kConfigHashPrefix + mode_name(mode);
}

// {
//   責務: [append_field: 文字列を長さ付きで末尾へ追加する（区切りの曖昧さを無くす）],
//   処理: [「長さ:内容」の形で追加する],
//   引数: [out: 追加先] [text: 追加する文字列]
//   戻り値: []
//   副作用: [out を変更する]
// }
void append_field(std::string& out, const std::string& text) {
    out += std::to_string(text.size());
    out += ':';
    out += text;
}

// {
//   責務: [put_u64: 64bit整数を big-endian の8バイトで末尾へ追加する],
//   引数: [out: 追加先] [value: 追加する値]
//   戻り値: []
//   副作用: [out を変更する]
// }
void put_u64(std::vector<std::uint8_t>& out, std::uint64_t value) {
    for (int shift = 56; shift >= 0; shift -= 8)
        out.push_back(static_cast<std::uint8_t>((value >> shift) & 0xffU));
}

// {
//   責務: [put_string: 文字列を長さ（8バイト）付きで末尾へ追加する],
//   引数: [out: 追加先] [text: 追加する文字列]
//   戻り値: []
//   副作用: [out を変更する]
// }
void put_string(std::vector<std::uint8_t>& out, const std::string& text) {
    put_u64(out, text.size());
    out.insert(out.end(), text.begin(), text.end());
}

// {
//   責務: [get_u64: 位置から big-endian の64bit整数を読み、位置を進める],
//   処理: [残りが8バイト未満なら例外にする],
//   引数: [in: 読み込み元] [pos: 読み始め位置（読んだ後に進む）],
//   戻り値: [uint64_t: 読んだ値],
//   エラー: [std::runtime_error: 残りのバイトが足りない場合]
// }
std::uint64_t get_u64(const std::vector<std::uint8_t>& in, std::size_t& pos) {
    if (pos > in.size() || in.size() - pos < 8)
        throw std::runtime_error("trainer blob is truncated");
    std::uint64_t value = 0;
    for (int index = 0; index < 8; ++index)
        value = (value << 8) | in[pos + static_cast<std::size_t>(index)];
    pos += 8;
    return value;
}

// {
//   責務: [get_string: 位置から長さ付きの文字列を読み、位置を進める],
//   引数: [in: 読み込み元] [pos: 読み始め位置（読んだ後に進む）],
//   戻り値: [string: 読んだ文字列],
//   エラー: [std::runtime_error: 長さが残りのバイトを超える場合]
// }
std::string get_string(const std::vector<std::uint8_t>& in, std::size_t& pos) {
    const std::uint64_t length = get_u64(in, pos);
    if (length > in.size() - pos)
        throw std::runtime_error("trainer blob string is truncated");
    std::string text(in.begin() + static_cast<std::ptrdiff_t>(pos),
                     in.begin() + static_cast<std::ptrdiff_t>(pos + length));
    pos += static_cast<std::size_t>(length);
    return text;
}

} // namespace

// {
//   責務: [mean_result: 手番視点のresultの平均を返す],
//   処理: [result_sum を count で割る]
// }
double KeyStatistics::mean_result() const {
    if (count == 0)
        return 0.0;
    return static_cast<double>(result_sum) / static_cast<double>(count);
}

// {
//   責務: [TrainerV1: 指定したkeyの作り方で空の統計を作る]
// }
TrainerV1::TrainerV1(KeyMode mode) : mode_(mode) {}

// {
//   責務: [make_key: sampleから統計のkeyの正準表現を作る]
// }
std::string TrainerV1::make_key(KeyMode mode, const kadoka::training_sample::TrainingSample& sample) {
    if (mode == KeyMode::position_only) {
        std::string key = "p";
        append_field(key, sample.position_sfen);
        return key;
    }
    // 経路を含む形: 現在局面、着手数、各着手を長さ付きで並べる（着手列の順序も区別する）
    std::string key = "h";
    append_field(key, sample.position_sfen);
    key += std::to_string(sample.moves_usi.size());
    key += ':';
    for (const std::string& move : sample.moves_usi)
        append_field(key, move);
    return key;
}

// {
//   責務: [add: 検査済みsampleを1件取り込み、対応するkeyの統計を更新する]
// }
void TrainerV1::add(const kadoka::training_sample::TrainingSample& sample) {
    // 不正な sample は統計を変える前に拒否する
    kadoka::training_sample::validate(sample);

    KeyStatistics& statistics = stats_[make_key(mode_, sample)];
    statistics.count += 1;
    statistics.result_sum += sample.result;
    statistics.chosen_counts[sample.chosen_move] += 1;
    accepted_ += 1;
}

// {
//   責務: [mode: keyの作り方を返す]
// }
KeyMode TrainerV1::mode() const noexcept {
    return mode_;
}

// {
//   責務: [accepted_count: 取り込んだsampleの総数を返す]
// }
std::uint64_t TrainerV1::accepted_count() const noexcept {
    return accepted_;
}

// {
//   責務: [stats: keyごとの統計を返す]
// }
const std::map<std::string, KeyStatistics>& TrainerV1::stats() const noexcept {
    return stats_;
}

// {
//   責務: [serialize_stats: 統計と取り込み件数を決定的なバイト列へ符号化する]
// }
std::vector<std::uint8_t> TrainerV1::serialize_stats() const {
    std::vector<std::uint8_t> out(std::begin(kBlobMagic), std::end(kBlobMagic));
    put_u64(out, kBlobVersion);
    put_u64(out, mode_code(mode_));
    put_u64(out, accepted_);
    put_u64(out, stats_.size());
    for (const auto& [key, statistics] : stats_) {
        put_string(out, key);
        put_u64(out, statistics.count);
        put_u64(out, static_cast<std::uint64_t>(statistics.result_sum));
        put_u64(out, statistics.chosen_counts.size());
        for (const auto& [move, count] : statistics.chosen_counts) {
            put_string(out, move);
            put_u64(out, count);
        }
    }
    return out;
}

// {
//   責務: [deserialize_stats: serialize_stats の出力から学習器を復元する]
// }
TrainerV1 TrainerV1::deserialize_stats(KeyMode mode, const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() < sizeof(kBlobMagic) || !std::equal(std::begin(kBlobMagic), std::end(kBlobMagic), bytes.begin()))
        throw std::runtime_error("trainer blob magic is invalid");
    std::size_t pos = sizeof(kBlobMagic);
    if (get_u64(bytes, pos) != kBlobVersion)
        throw std::runtime_error("trainer blob version is unsupported");
    if (get_u64(bytes, pos) != mode_code(mode))
        throw std::runtime_error("trainer blob key mode does not match");

    TrainerV1 trainer(mode);
    trainer.accepted_ = get_u64(bytes, pos);
    const std::uint64_t key_count = get_u64(bytes, pos);
    std::uint64_t total = 0;
    for (std::uint64_t key_index = 0; key_index < key_count; ++key_index) {
        std::string key = get_string(bytes, pos);
        const char expected_prefix = mode == KeyMode::history_aware ? 'h' : 'p';
        if (key.empty() || key.front() != expected_prefix)
            throw std::runtime_error("trainer blob key is invalid");

        KeyStatistics statistics;
        statistics.count = get_u64(bytes, pos);
        statistics.result_sum = static_cast<std::int64_t>(get_u64(bytes, pos));
        if (statistics.count == 0)
            throw std::runtime_error("trainer blob count is invalid");
        // 結果は1・0・-1のみなので、合計の絶対値は件数を超えない
        const auto count_as_signed = static_cast<std::int64_t>(statistics.count);
        if (statistics.result_sum > count_as_signed || statistics.result_sum < -count_as_signed)
            throw std::runtime_error("trainer blob result sum is invalid");

        const std::uint64_t move_count = get_u64(bytes, pos);
        std::uint64_t chosen_total = 0;
        for (std::uint64_t move_index = 0; move_index < move_count; ++move_index) {
            std::string move = get_string(bytes, pos);
            const std::uint64_t chosen = get_u64(bytes, pos);
            if (move.empty() || chosen == 0)
                throw std::runtime_error("trainer blob chosen move is invalid");
            if (!statistics.chosen_counts.emplace(std::move(move), chosen).second)
                throw std::runtime_error("trainer blob chosen move is duplicated");
            chosen_total += chosen;
        }
        if (chosen_total != statistics.count)
            throw std::runtime_error("trainer blob chosen counts do not match");

        total += statistics.count;
        if (!trainer.stats_.emplace(std::move(key), std::move(statistics)).second)
            throw std::runtime_error("trainer blob key is duplicated");
    }
    if (total != trainer.accepted_)
        throw std::runtime_error("trainer blob accepted count does not match");
    if (pos != bytes.size())
        throw std::runtime_error("trainer blob contains trailing data");
    return trainer;
}

// {
//   責務: [add_json_lines: JSON Lines のsampleファイルを読み、学習器へ順に取り込む]
// }
std::size_t add_json_lines(TrainerV1& trainer, const std::filesystem::path& path) {
    // load_json_lines が全件を検査するため、不正な行があれば何も取り込まれない
    const auto samples = kadoka::training_sample::load_json_lines(path);
    for (const auto& sample : samples)
        trainer.add(sample);
    return samples.size();
}

// {
//   責務: [training_config_hash: keyの作り方に対応する training_config_hash を返す]
// }
std::string training_config_hash(KeyMode mode) {
    return config_hash(mode);
}

// {
//   責務: [build_trainer_checkpoint_state: 学習器の統計から checkpoint の学習状態を作る]
// }
kadoka::training::CheckpointState build_trainer_checkpoint_state(const TrainerV1& trainer,
                                                                 const std::string& dataset_version) {
    if (dataset_version.empty())
        throw std::invalid_argument("dataset version must not be empty");

    kadoka::training::CheckpointState state;
    state.epoch = 0;
    state.step = trainer.accepted_count();
    state.weights = trainer.serialize_stats();
    state.training_config_hash = config_hash(trainer.mode());
    state.dataset_version = dataset_version;
    state.metrics["samples"] = static_cast<double>(trainer.accepted_count());
    state.metrics["keys"] = static_cast<double>(trainer.stats().size());
    return state;
}

// {
//   責務: [save_trainer_checkpoint: 学習器の統計をcheckpointとして latest に保存する]
// }
std::filesystem::path save_trainer_checkpoint(kadoka::training::CheckpointManager& manager, const TrainerV1& trainer,
                                              const std::string& dataset_version) {
    return manager.save_latest(build_trainer_checkpoint_state(trainer, dataset_version));
}

// {
//   責務: [load_trainer_checkpoint: checkpointから学習器を復元する]
// }
TrainerV1 load_trainer_checkpoint(const std::filesystem::path& path, KeyMode mode, const std::string& dataset_version) {
    if (dataset_version.empty())
        throw std::invalid_argument("dataset version must not be empty");

    const kadoka::training::CheckpointCompatibility expected{config_hash(mode), dataset_version};
    const kadoka::training::CheckpointState state = kadoka::training::load_checkpoint(path, expected);
    TrainerV1 trainer = TrainerV1::deserialize_stats(mode, state.weights);
    if (trainer.accepted_count() != state.step)
        throw std::runtime_error("checkpoint step does not match the trainer statistics");
    return trainer;
}

} // namespace kadoka::trainer_v1
