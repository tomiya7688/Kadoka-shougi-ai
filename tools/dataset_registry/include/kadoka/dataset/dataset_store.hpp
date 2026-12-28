#ifndef KADOKA_DATASET_DATASET_STORE_HPP
#define KADOKA_DATASET_DATASET_STORE_HPP

#include "kadoka/dataset/dataset_publish.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::dataset {

// {
//   責務: [ImportOutcome: v1 の1件を V2 へ移した結果を表す],
//   フィールド: [dataset_id: v1 のID] [result: 公開判定。内容が得られない、または親が移っていない場合は nullopt]
// }
struct ImportOutcome {
    std::string dataset_id;
    std::optional<PublishResult> result;
};

// {
//   責務: [ManifestProvider: v1 の Dataset に対応する内容マニフェストを返す。実データを読む側が実装する接続口（Issue #547）],
//   引数: [metadata: v1 の Dataset],
//   戻り値: [manifest: 内容。得られなければ nullopt]
// }
using ManifestProvider = std::function<std::optional<ContentManifest>(const DatasetMetadata&)>;

// {
//   責務: [node_from_v1: v1 のメタデータと内容から V2 の系譜ノードを作る],
//   処理: [1: v1 のメタデータを検証する] [2: 単一親を0件か1件の親一覧にする] [3: 内容ID・件数・対局・系列を内容から求める],
//   引数: [metadata: v1 の Dataset] [content: その内容],
//   戻り値: [node: V2 の系譜ノード],
//   エラー: [形式違反は std::invalid_argument],
//   副作用: [なし]
// }
[[nodiscard]] LineageNode node_from_v1(const DatasetMetadata& metadata, const ContentManifest& content);

// {
//   責務: [DatasetStore: 不変の内容マニフェストとレコードを、複数 writer の排他と中断からの復旧つきで保存する],
//   フィールド: [directory_: V2 専用の保存先（v1 の保存先とは分ける）] [source_limits_: source 別の件数上限（呼び出し側の方針）],
//   補足: [排他は OS のファイルロックで、プロセスが終了すれば自動で解放される。ローカルのファイルシステムを対象とする]
// }
class DatasetStore {
  public:
    // {
    //   責務: [DatasetStore: 保存先を作り、作成した名前を永続化する],
    //   引数: [directory: V2 専用の保存先] [source_limits: source 別の件数上限。指定のない種類は検査しない],
    //   戻り値: [store: 使用可能な保存先],
    //   エラー: [空の指定は std::invalid_argument、作成や永続化の失敗は std::runtime_error]
    // }
    explicit DatasetStore(std::filesystem::path directory, std::map<std::string, std::uint64_t> source_limits = {});

    // {
    //   責務: [publish: 排他の中で判定し、公開できる場合だけ永続化して見えるようにする],
    //   処理: [1: ロックを取る] [2: 中断の残りを除く] [3: 公開済みを読み decide_publish で判定する]
    //        [4: マニフェスト、レコードの順に一時ファイル・fsync・上書きしない名前変更で書く],
    //   引数: [candidate: 公開する Dataset] [content: その内容],
    //   戻り値: [result: 判定。published か already_published なら永続化済み],
    //   エラー: [形式違反は std::invalid_argument、既存レコードの破損や入出力の失敗は std::runtime_error],
    //   副作用: [保存先を変更する]
    // }
    [[nodiscard]] PublishResult publish(const LineageNode& candidate, const ContentManifest& content);

    // {
    //   責務: [list: 公開済みの全 Dataset を ID順に返す],
    //   処理: [1: ロックを取る] [2: 中断の残りを除く] [3: 全レコードとマニフェストを照合して読む],
    //   戻り値: [nodes: 公開済みの Dataset],
    //   エラー: [破損があれば読み飛ばさず std::runtime_error],
    //   副作用: [中断の残りを削除する]
    // }
    [[nodiscard]] std::vector<LineageNode> list() const;

    // {
    //   責務: [import_v1: v1 の registry を変更せずに V2 へ移す],
    //   処理: [1: 世代順に並べて親を先にする] [2: 内容を受け取りノードを作る] [3: publish と同じ判定で公開する],
    //   引数: [source: v1 の registry] [provider: 内容を返す接続口],
    //   戻り値: [outcomes: 1件ごとの結果。再実行すると移行済みは already_published],
    //   エラー: [publish と同じ],
    //   副作用: [保存先を変更する]
    // }
    [[nodiscard]] std::vector<ImportOutcome> import_v1(const DatasetRegistry& source, const ManifestProvider& provider);

  private:
    std::filesystem::path directory_;
    std::map<std::string, std::uint64_t> source_limits_;
};

} // namespace kadoka::dataset

#endif // KADOKA_DATASET_DATASET_STORE_HPP
