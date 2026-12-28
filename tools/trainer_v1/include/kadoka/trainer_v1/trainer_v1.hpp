#pragma once

#include "kadoka/training/checkpoint_manager.hpp"
#include "kadoka/training_sample/training_sample.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace kadoka::trainer_v1 {

// {
//   責務: [KeyMode: 統計のkeyに経路（着手列）を含めるかを表す],
//   処理: [history_aware は position_sfen と moves_usi を両方使い、position_only は position_sfen だけを使う]
// }
enum class KeyMode {
    history_aware,
    position_only,
};

// {
//   責務: [KeyStatistics: 1つのkeyに対する件数・結果の合計・chosen_move件数を保持する],
//   フィールド: [count: 取り込んだsampleの件数] [result_sum: 手番視点のresultの合計（整数）]
//              [chosen_counts: chosen_moveごとの件数（move_usiの昇順）]
// }
struct KeyStatistics {
    std::uint64_t count{0};
    std::int64_t result_sum{0};
    std::map<std::string, std::uint64_t> chosen_counts{};

    // {
    //   責務: [mean_result: 手番視点のresultの平均を返す],
    //   引数: [],
    //   戻り値: [double: result_sum / count。件数が0なら0.0],
    //   副作用: [なし]
    // }
    [[nodiscard]] double mean_result() const;

    friend bool operator==(const KeyStatistics& lhs, const KeyStatistics& rhs) = default;
};

// {
//   責務: [TrainerV1: path-aware sampleを読み、keyごとの統計へ集計する最小の学習器],
//   フィールド: [mode: keyの作り方] [accepted: 取り込んだsampleの総数] [stats: keyごとの統計（keyの昇順）]
//   補足: [統計は整数の和と件数だけで持つため、取り込み順に依らず同じ結果になる]
// }
class TrainerV1 {
  public:
    // {
    //   責務: [TrainerV1: 指定したkeyの作り方で空の統計を作る],
    //   引数: [mode: keyの作り方],
    //   戻り値: [],
    //   副作用: [なし]
    // }
    explicit TrainerV1(KeyMode mode = KeyMode::history_aware);

    // {
    //   責務: [make_key: sampleから統計のkeyの正準表現を作る],
    //   処理: [history_aware は position_sfen と moves_usi を長さ付きで並べる] [position_only は position_sfen だけを使う],
    //   引数: [mode: keyの作り方] [sample: keyを作る元のsample（validate済みであること）],
    //   戻り値: [string: 同じ内容なら同じ、異なる内容なら異なる正準文字列],
    //   副作用: [なし]
    // }
    [[nodiscard]] static std::string make_key(KeyMode mode, const kadoka::training_sample::TrainingSample& sample);

    // {
    //   責務: [add: 検査済みsampleを1件取り込み、対応するkeyの統計を更新する],
    //   処理: [validate で検査する] [key を作る] [件数・result の合計・chosen_move の件数を加算する],
    //   引数: [sample: 取り込むsample],
    //   戻り値: [],
    //   副作用: [成功時のみ統計と取り込み件数を更新する],
    //   エラー: [std::invalid_argument: sampleが不正な場合。統計は変えない]
    // }
    void add(const kadoka::training_sample::TrainingSample& sample);

    // {
    //   責務: [mode: keyの作り方を返す],
    //   引数: [],
    //   戻り値: [KeyMode: 現在のkeyの作り方],
    //   副作用: [なし]
    // }
    [[nodiscard]] KeyMode mode() const noexcept;

    // {
    //   責務: [accepted_count: 取り込んだsampleの総数を返す],
    //   引数: [],
    //   戻り値: [uint64_t: 取り込んだ件数],
    //   副作用: [なし]
    // }
    [[nodiscard]] std::uint64_t accepted_count() const noexcept;

    // {
    //   責務: [stats: keyごとの統計を返す],
    //   引数: [],
    //   戻り値: [map: key から統計への対応（keyの昇順）],
    //   副作用: [なし]
    // }
    [[nodiscard]] const std::map<std::string, KeyStatistics>& stats() const noexcept;

    // {
    //   責務: [serialize_stats: 統計と取り込み件数を決定的なバイト列へ符号化する],
    //   処理: [magic・版・keyの作り方・総数・keyごとの統計を8バイトの big-endian で並べる],
    //   引数: [],
    //   戻り値: [vector<uint8_t>: 符号化されたバイト列],
    //   副作用: [なし]
    // }
    [[nodiscard]] std::vector<std::uint8_t> serialize_stats() const;

    // {
    //   責務: [deserialize_stats: serialize_stats の出力から学習器を復元する],
    //   処理: [magic・版・keyの作り方を検査する] [長さと件数を境界内で読む] [総数と件数の和が一致するか確かめる] [余分なバイトを拒否する],
    //   引数: [mode: 期待するkeyの作り方] [bytes: serialize_stats の出力],
    //   戻り値: [TrainerV1: 復元した学習器],
    //   エラー: [std::runtime_error: 形式・版・keyの作り方・整合性のいずれかが不正な場合]
    // }
    [[nodiscard]] static TrainerV1 deserialize_stats(KeyMode mode, const std::vector<std::uint8_t>& bytes);

    friend bool operator==(const TrainerV1& lhs, const TrainerV1& rhs) = default;

  private:
    KeyMode mode_{KeyMode::history_aware};
    std::uint64_t accepted_{0};
    std::map<std::string, KeyStatistics> stats_{};
};

// {
//   責務: [add_json_lines: JSON Lines のsampleファイルを読み、学習器へ順に取り込む],
//   処理: [load_json_lines で全件を検査付きで読む（不正なら何も取り込まない）] [読めた sample を順に add する],
//   引数: [trainer: 取り込み先の学習器] [path: 読み込むJSON Linesファイル],
//   戻り値: [size_t: 取り込んだ件数],
//   副作用: [trainer の統計を更新する]
//   エラー: [std::invalid_argument: 行の内容が不正な場合（統計は変えない）] [std::runtime_error: ファイルを開けない場合]
// }
std::size_t add_json_lines(TrainerV1& trainer, const std::filesystem::path& path);

// {
//   責務: [training_config_hash: keyの作り方に対応する training_config_hash を返す],
//   処理: [trainer_v1/key= の接頭辞と keyの作り方の識別名を連結する],
//   引数: [mode: keyの作り方],
//   戻り値: [string: checkpoint と照合する学習設定の識別子（Preset checkpoint の config_hash にも使う）],
//   副作用: [なし]
// }
std::string training_config_hash(KeyMode mode);

// {
//   責務: [build_trainer_checkpoint_state: 学習器の統計から checkpoint の学習状態を作る],
//   処理: [統計を weights に入れ、keyの作り方に応じた training_config_hash を付ける] [件数・key数を metrics に入れる],
//   引数: [trainer: 符号化する学習器] [dataset_version: 学習に使ったdataset版（空不可）],
//   戻り値: [CheckpointState: save_latest または PresetCheckpointStore::save に渡せる学習状態],
//   副作用: [なし]
//   エラー: [std::invalid_argument: dataset_version が空の場合]
// }
kadoka::training::CheckpointState build_trainer_checkpoint_state(const TrainerV1& trainer,
                                                                 const std::string& dataset_version);

// {
//   責務: [save_trainer_checkpoint: 学習器の統計をcheckpointとして latest に保存する],
//   処理: [統計を weights に入れ、keyの作り方に応じた training_config_hash を付ける] [CheckpointManager::save_latest で保存する],
//   引数: [manager: 保存先のCheckpointManager] [trainer: 保存する学習器] [dataset_version: 学習に使ったdataset版（空不可）],
//   戻り値: [path: 作成したcheckpoint]
//   副作用: [latest pointer を更新する]
//   エラー: [std::invalid_argument: dataset_version が空の場合]
// }
std::filesystem::path save_trainer_checkpoint(kadoka::training::CheckpointManager& manager, const TrainerV1& trainer,
                                              const std::string& dataset_version);

// {
//   責務: [load_trainer_checkpoint: checkpointから学習器を復元する],
//   処理: [load_checkpoint で形式・破損・training_config_hash・dataset_version を照合する] [weights を TrainerV1 として復元する],
//   引数: [path: 読み込むcheckpoint] [mode: 期待するkeyの作り方] [dataset_version: 期待するdataset版（空不可）],
//   戻り値: [TrainerV1: 復元した学習器]
//   エラー: [std::runtime_error: 破損・非対応・設定やdatasetの不一致・統計の不正] [std::filesystem::filesystem_error: ファイルを読めない場合]
// }
TrainerV1 load_trainer_checkpoint(const std::filesystem::path& path, KeyMode mode, const std::string& dataset_version);

} // namespace kadoka::trainer_v1
