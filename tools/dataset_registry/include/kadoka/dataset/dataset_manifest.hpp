#ifndef KADOKA_DATASET_DATASET_MANIFEST_HPP
#define KADOKA_DATASET_DATASET_MANIFEST_HPP

#include "kadoka/dataset/dataset_registry.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::dataset {

// {
//   責務: [DatasetShard: データ本体の1ファイルをhashで固定する],
//   フィールド: [name: data directory直下のfile名] [sha256: 内容の小文字64桁SHA-256] [byte_size: byte数]
// }
struct DatasetShard {
    std::string name;
    std::string sha256;
    std::uint64_t byte_size = 0;
};

// {
//   責務: [DatasetGame: 漏洩検査と出所quotaの単位になる1対局を表す],
//   フィールド: [game_id: 対局ID] [series_id: 連戦のID。連戦がなければ生成側がgame_idを入れる]
//     [content_sha256: game_content_sha256の値] [source: 元の出所。self_play・imported・externalのいずれか]
// }
struct DatasetGame {
    std::string game_id;
    std::string series_id;
    std::string content_sha256;
    std::string source;
};

// {
//   責務: [DatasetManifest: 公開後に変えないDatasetの内容と系譜を表す],
//   フィールド: [metadata: v1の出自情報。parent_dataset_idは空にする] [parent_ids: 直接の親。複数可]
//     [shards: データ本体] [games: 含まれる対局] [content_sha256: publishが計算する内容hash]
// }
struct DatasetManifest {
    DatasetMetadata metadata;
    std::vector<std::string> parent_ids;
    std::vector<DatasetShard> shards;
    std::vector<DatasetGame> games;
    std::string content_sha256;
};

// {
//   責務: [SourceQuota: 1つの出所が占めてよい対局数の上限を表す],
//   フィールド: [source: 出所] [max_permille: 上限（千分率、0から1000）]
// }
struct SourceQuota {
    std::string source;
    std::uint32_t max_permille = 1000;
};

// {
//   責務: [PublishStage: 公開の中断試験で通知する段階],
//   値: [temp_written: 同期前] [temp_synced: rename前] [renamed: rename後・directory同期前]
// }
enum class PublishStage : std::uint8_t { temp_written, temp_synced, renamed };

// {
//   責務: [game_content_sha256: 開始局面と手順から対局IDに依存しない内容hashを作る],
//   引数: [start_position: 開始局面の表記。生成側で"startpos"かSFENに揃える] [moves: USI表記の手順],
//   戻り値: [hash: 小文字64桁SHA-256],
//   エラー: [空欄、空白や改行を含む手ならstd::invalid_argument]
// }
[[nodiscard]] std::string game_content_sha256(const std::string& start_position, const std::vector<std::string>& moves);

// {
//   責務: [ManifestRegistry: 内容manifestを漏洩検査と排他の下で公開する],
//   フィールド: [directory_: v1 Registryと共有する保存先] [hook_: 公開の中断試験用の通知]
// }
class ManifestRegistry {
  public:
    // {
    //   責務: [ManifestRegistry: 保存先を準備する],
    //   引数: [directory: 保存先] [hook: 中断試験用の通知。通常は空],
    //   戻り値: [registry: 使用可能なregistry]
    // }
    explicit ManifestRegistry(std::filesystem::path directory, std::function<void(PublishStage)> hook = {});

    // {
    //   責務: [publish: shardを照合し、系譜と漏洩を検査して1ファイルで公開する],
    //   引数: [manifest: content_sha256以外を埋めた内容] [data_directory: shardの置き場所],
    //   戻り値: [published: 新規公開ならtrue、同じIDのmanifestがあればfalse（上書きしない）],
    //   エラー: [形式・shard・系譜・重複内容・漏洩の違反でstd::invalid_argument]
    // }
    [[nodiscard]] bool publish(const DatasetManifest& manifest, const std::filesystem::path& data_directory);

    // {
    //   責務: [get: manifestを読みrecord hashと系譜を照合する],
    //   引数: [dataset_id: 対象ID],
    //   戻り値: [manifest: 存在する場合の内容]
    // }
    [[nodiscard]] std::optional<DatasetManifest> get(const std::string& dataset_id) const;

    // {
    //   責務: [list: 全manifestをID順に返す],
    //   戻り値: [manifests: 公開済みmanifest]
    // }
    [[nodiscard]] std::vector<DatasetManifest> list() const;

    // {
    //   責務: [verify_shards: 公開後のデータ本体が変わっていないことを確認する],
    //   引数: [dataset_id: 対象ID] [data_directory: shardの置き場所],
    //   戻り値: [],
    //   エラー: [manifestがない、shardの欠落・size・hashの不一致でstd::invalid_argument]
    // }
    void verify_shards(const std::string& dataset_id, const std::filesystem::path& data_directory) const;

    // {
    //   責務: [verify_separation: 学習と評価に使うDatasetが分離していることを確認する],
    //   引数: [training_ids: 学習に使うID] [evaluation_ids: 検証・評価に使うID],
    //   戻り値: [],
    //   エラー: [manifestがないID、用途違い、系譜の用途混在、shard・対局・連戦の重複でstd::invalid_argument]
    // }
    void verify_separation(const std::vector<std::string>& training_ids,
                           const std::vector<std::string>& evaluation_ids) const;

    // {
    //   責務: [verify_source_quota: 指定Datasetの重複を除いた対局で出所ごとの上限を確認する],
    //   引数: [dataset_ids: 一緒に使うID] [quotas: 呼び出し側が決める上限],
    //   戻り値: [],
    //   エラー: [manifestがないID、不正なquota、上限超過でstd::invalid_argument]
    // }
    void verify_source_quota(const std::vector<std::string>& dataset_ids, const std::vector<SourceQuota>& quotas) const;

  private:
    std::filesystem::path directory_;
    std::function<void(PublishStage)> hook_;
};

} // namespace kadoka::dataset

#endif // KADOKA_DATASET_DATASET_MANIFEST_HPP
