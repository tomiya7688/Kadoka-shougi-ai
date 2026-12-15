#pragma once

#include "kadoka/ai_package/preset_manifest.hpp"
#include "kadoka/training/checkpoint_manager.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>

namespace kadoka::shogi::preset_checkpoint {

// {
//   責務: [kPresetRecordFilename: checkpointと同じdirectoryに置くPreset記録のファイル名を保持する],
//   補足: [schema名は kadoka.preset_record、版は 1 のみを受け付ける]
// }
inline constexpr const char* kPresetRecordFilename = "preset_record.json";

// {
//   責務: [PresetOrigin: checkpointの出自を表す],
//   処理: [official（公式AI）、official_reference（公式AIの設定から書き出した参考Preset）、user（利用者のPreset）を区別する]
// }
enum class PresetOrigin {
    official,
    official_reference,
    user,
};

// {
//   責務: [PresetRecord: checkpointに付随するPreset固有の情報を保持する],
//   フィールド: [preset_id: Technique ID] [preset_version: Presetの版] [config_hash: 学習設定のhash]
//              [origin: 出自] [lineage: 系統番号（1以上）]
// }
struct PresetRecord {
    std::string preset_id{};
    std::string preset_version{};
    std::string config_hash{};
    PresetOrigin origin{PresetOrigin::user};
    std::uint64_t lineage{1};

    friend bool operator==(const PresetRecord&, const PresetRecord&) = default;
};

// {
//   責務: [PresetCheckpointErrorCode: Preset checkpoint操作の拒否理由の種類を表す],
//   処理: [引数不正、学習規則による拒否、未学習のsave、名前空間違反、記録の不一致・破損を区別する]
// }
enum class PresetCheckpointErrorCode {
    invalid_argument,
    learning_disabled,
    untrained_save,
    namespace_violation,
    record_mismatch,
    invalid_record,
};

// {
//   責務: [PresetCheckpointError: Preset checkpoint操作の拒否を理由つきで通知する],
//   フィールド: [code: 拒否理由の種類]
// }
class PresetCheckpointError : public std::runtime_error {
  public:
    // {
    //   責務: [PresetCheckpointError: 理由の種類とメッセージから例外を作る],
    //   引数: [code: 拒否理由の種類] [message: 人が読むための日本語の説明],
    //   戻り値: [],
    //   副作用: [なし]
    // }
    PresetCheckpointError(PresetCheckpointErrorCode code, const std::string& message)
        : std::runtime_error(message), code_(code) {}

    // {
    //   責務: [code: 拒否理由の種類を返す],
    //   引数: [],
    //   戻り値: [PresetCheckpointErrorCode: 拒否理由の種類]
    // }
    [[nodiscard]] PresetCheckpointErrorCode code() const noexcept {
        return code_;
    }

  private:
    PresetCheckpointErrorCode code_;
};

// {
//   責務: [PresetCheckpointStore: Presetのcheckpointを名前空間・系統・learning規則つきで保存、読込、リセットする],
//   フィールド: [root: checkpoint置き場の根] [identity: 現在の系統のPreset記録] [learning: Presetの学習規則]
//              [manager: 現在の系統のCheckpointManager]
// }
class PresetCheckpointStore {
  public:
    // {
    //   責務: [PresetCheckpointStore: manifestと出自から保存先を決め、系統のdirectoryを準備する],
    //   処理: [1: manifestとconfig_hashと出自の組合せを検査する] [2: 名前空間に従ってdirectoryを決める]
    //         [3: 系統のCheckpointManagerを作る],
    //   引数: [root: checkpoint置き場の根] [manifest: 検証済みのPreset manifest] [config_hash: 学習設定のhash]
    //         [origin: 出自] [ai_id: 公式AIのID（officialの時だけ必須、それ以外は空）] [lineage: 系統番号（1以上）],
    //   戻り値: [],
    //   エラー: [引数不正・出自とai_idの組合せ不正はPresetCheckpointError]
    //           [manifestが不正な場合はPresetCheckpointError（invalid_argument）]
    // }
    PresetCheckpointStore(std::filesystem::path root, const kadoka::shogi::ai_package::PresetManifest& manifest,
                          std::string config_hash, PresetOrigin origin, std::string ai_id, std::uint64_t lineage = 1);

    // {
    //   責務: [save: 学習が1回以上進んだcheckpointと、付随するPreset記録を保存する],
    //   処理: [1: learningがtrainableか検査する] [2: trained_stepsが1以上か検査する]
    //         [3: state.training_config_hashが記録のconfig_hashと一致するか検査する]
    //         [4: Preset記録を書く] [5: CheckpointManager::save_latestでcheckpointを保存する],
    //   引数: [state: 保存する学習状態] [trained_steps: これまでに学習が進んだステップ数],
    //   戻り値: [path: 作成したcheckpoint]
    //   エラー: [learningがnone・fixedならlearning_disabled] [trained_steps=0ならuntrained_save]
    //           [config_hash不一致はinvalid_argument]
    // }
    std::filesystem::path save(const kadoka::training::CheckpointState& state, std::uint64_t trained_steps);

    // {
    //   責務: [load: 現在の系統の最新checkpointを、Preset記録と照合して返す],
    //   処理: [1: 最新checkpointが無ければ空を返す] [2: Preset記録を読み preset_id・preset_version・config_hash・originを照合する]
    //         [3: 一致すれば最新checkpointのpathを返す],
    //   引数: [],
    //   戻り値: [optional<path>: 最新checkpoint、未保存なら空]
    //   エラー: [記録が不一致・破損・欠落している場合はPresetCheckpointError]
    // }
    [[nodiscard]] std::optional<std::filesystem::path> load() const;

    // {
    //   責務: [reset: 現在の系統を残したまま、lineageを1増やした新しい系統を始める],
    //   処理: [1: learningがtrainableか検査する] [2: lineageを1増やし、新しいdirectoryで新しいCheckpointManagerを作る],
    //   引数: [],
    //   戻り値: [],
    //   エラー: [learningがnone・fixedならlearning_disabled]
    //   副作用: [新しい系統のdirectoryを作る。古い系統のfileは変更しない]
    // }
    void reset();

    // {
    //   責務: [lineage: 現在の系統番号を返す],
    //   引数: [],
    //   戻り値: [uint64_t: 系統番号]
    // }
    [[nodiscard]] std::uint64_t lineage() const noexcept {
        return identity_.lineage;
    }

    // {
    //   責務: [directory: 現在の系統のcheckpoint directoryを返す],
    //   引数: [],
    //   戻り値: [path: directoryのpath]
    // }
    [[nodiscard]] const std::filesystem::path& directory() const noexcept {
        return directory_;
    }

  private:
    // {
    //   責務: [ensure_namespace: 出自に応じた名前空間の外へ書かないか検査する],
    //   引数: [directory: 保存先directory]
    //   戻り値: [],
    //   エラー: [userやreference出自がofficial配下を指す場合はPresetCheckpointError（namespace_violation）]
    // }
    void ensure_namespace(const std::filesystem::path& directory) const;

    // {
    //   責務: [directory_for: 出自・ai_id・preset_id・系統から保存先directoryを求める],
    //   引数: [root: checkpoint置き場の根] [identity: Preset記録] [ai_id: 公式AIのID]
    //   戻り値: [path: 系統のdirectory]
    // }
    [[nodiscard]] static std::filesystem::path directory_for(const std::filesystem::path& root,
                                                             const PresetRecord& identity, const std::string& ai_id);

    // {
    //   責務: [open_lineage: 指定した系統のdirectoryを決め、名前空間を検査してCheckpointManagerを作り、現在の系統として採用する],
    //   引数: [identity: 採用する系統を含むPreset記録（lineageが系統番号）],
    //   戻り値: [],
    //   エラー: [名前空間違反はnamespace_violation]
    //   副作用: [失敗時は現在の系統を変えない]
    // }
    void open_lineage(PresetRecord identity);

    std::filesystem::path root_;
    std::string ai_id_;
    PresetRecord identity_;
    kadoka::shogi::ai_package::LearningMode learning_;
    std::filesystem::path directory_;
    std::optional<kadoka::training::CheckpointManager> manager_;
};

} // namespace kadoka::shogi::preset_checkpoint
