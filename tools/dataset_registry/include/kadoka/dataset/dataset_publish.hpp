#ifndef KADOKA_DATASET_DATASET_PUBLISH_HPP
#define KADOKA_DATASET_DATASET_PUBLISH_HPP

#include "kadoka/dataset/dataset_lineage.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::dataset {

// {
//   責務: [ShardDigest: shard 1 個の内容hashと件数を表す],
//   フィールド: [shard_id: shard の安定ID] [sha256: shard のバイト列の SHA-256（小文字16進64桁）] [record_count: shard のレコード数]
// }
struct ShardDigest {
    std::string shard_id;
    std::string sha256;
    std::uint64_t record_count = 0;
};

// {
//   責務: [ContentManifest: Dataset の内容を集合として表し、内容IDの入力にする],
//   フィールド: [shards: shard の一覧（ID順に正規化する）] [game_ids: 対局ID（重複は除く）] [series_ids: 対局系列ID（重複は除く）]
// }
struct ContentManifest {
    std::vector<ShardDigest> shards;
    std::vector<std::string> game_ids;
    std::vector<std::string> series_ids;
};

// {
//   責務: [make_shard_digest: shard のバイト列から内容hashを計算して ShardDigest を作る],
//   処理: [1: shard_id の形式を検査する] [2: バイト列の SHA-256 を計算する] [3: 件数と合わせて返す],
//   引数: [shard_id: shard の安定ID] [bytes: shard のバイト列] [record_count: レコード数],
//   戻り値: [digest: 作成した ShardDigest],
//   エラー: [shard_id が不正なら std::invalid_argument],
//   副作用: [なし]
// }
[[nodiscard]] ShardDigest make_shard_digest(std::string_view shard_id, std::string_view bytes,
                                            std::uint64_t record_count);

// {
//   責務: [canonical_content_text: 内容を順序に依存しない正規化テキストにする],
//   処理: [1: shard・対局ID・系列IDを検査する] [2: shard を ID順に、対局IDと系列IDを重複なしの辞書順に並べる] [3: 版の見出しと行で書く],
//   引数: [manifest: 正規化する内容],
//   戻り値: [text: 改行区切りの正規化テキスト],
//   エラー: [形式が不正、shard_id の重複、sha256 の形式違反は std::invalid_argument],
//   副作用: [なし]
// }
[[nodiscard]] std::string canonical_content_text(const ContentManifest& manifest);

// {
//   責務: [compute_content_id: 同じ内容には同じ内容IDを与える],
//   処理: [1: canonical_content_text の結果を SHA-256 で要約する] [2: sha256: を付ける],
//   引数: [manifest: 内容],
//   戻り値: [content_id: sha256: と小文字16進64桁],
//   エラー: [canonical_content_text と同じ],
//   副作用: [なし]
// }
[[nodiscard]] std::string compute_content_id(const ContentManifest& manifest);

// {
//   責務: [PublishDecision: 公開要求の結果を表す],
//   値: [published: 新規に公開] [already_published: 同じ ID と同じ内容が既にあり何もしない]
//     [rejected_id_conflict: 同じ ID で内容が違う] [rejected_duplicate_content: 同じ内容が別 ID で既にある]
//     [rejected_leakage: 学習と評価の漏洩になる] [rejected_quota: 候補の source 種類が呼び出し側の件数上限を超える]
// }
enum class PublishDecision : std::uint8_t {
    published,
    already_published,
    rejected_id_conflict,
    rejected_duplicate_content,
    rejected_leakage,
    rejected_quota
};

// {
//   責務: [PublishResult: 判定と、拒否の理由になった相手を保持する],
//   フィールド: [decision: 判定] [detail: 拒否時の相手のID、または漏洩の種類と相手のID。公開時は空]
// }
struct PublishResult {
    PublishDecision decision = PublishDecision::published;
    std::string detail;
};

// {
//   責務: [decide_publish: 直列化された1回の公開要求を、既存の集合に照らして判定する],
//   処理: [1: 候補の形式と親の存在を検査する] [2: 候補の内容IDを内容マニフェストから再計算して照合し、対局・系列の集合も照合する]
//        [3: 同じIDなら同一内容かを比べる] [4: 同じ内容の別IDを拒否する]
//        [5: 候補を含めて漏洩検査し、候補に関係する漏洩を拒否する] [6: 問題がなければ公開可とする],
//   引数: [published: 公開済みの Dataset] [candidate: 公開しようとする Dataset] [candidate_content: candidate の内容（内容IDの再計算に使う）],
//   戻り値: [result: 判定と理由],
//   エラー: [候補や親の形式違反、内容IDや対局・系列の不一致は std::invalid_argument。拒否は例外ではなく判定で返す],
//   副作用: [なし。書き込みは呼び出し側が行う]
// }
[[nodiscard]] PublishResult decide_publish(std::span<const LineageNode> published, const LineageNode& candidate,
                                           const ContentManifest& candidate_content);

// {
//   責務: [decide_publish_with_quota: decide_publish に source 別件数上限の検査を加える接続の口],
//   処理: [1: decide_publish と同じ順に判定する] [2: 漏洩の検査の後で、候補と公開済みを合わせて source 別件数を検査する]
//        [3: 候補の source_type が上限を超えていれば rejected_quota にする],
//   引数: [published: 公開済みの Dataset] [candidate: 公開しようとする Dataset] [candidate_content: candidate の内容]
//        [source_limits: source_type から件数上限への対応。空なら件数の検査をしない（既定値は持たない）],
//   戻り値: [result: 判定と理由（rejected_quota の detail は source_type）],
//   エラー: [decide_publish と同じ],
//   副作用: [なし]
// }
[[nodiscard]] PublishResult decide_publish_with_quota(std::span<const LineageNode> published,
                                                      const LineageNode& candidate,
                                                      const ContentManifest& candidate_content,
                                                      const std::map<std::string, std::uint64_t>& source_limits);

// {
//   責務: [serialize_record: Dataset の1レコードを改行区切りの保存形式にする],
//   処理: [1: source_type と ID の形式を検査する] [2: 親・対局ID・系列IDを辞書順に並べる] [3: 行ごとに書き、末尾に end を置く],
//   引数: [node: 保存する Dataset],
//   戻り値: [text: 保存形式の文字列],
//   エラー: [形式違反は std::invalid_argument],
//   副作用: [なし]
// }
[[nodiscard]] std::string serialize_record(const LineageNode& node);

// {
//   責務: [parse_record: 保存形式を読み、途中で壊れていれば拒否する],
//   処理: [1: 版の見出しと行の順序を確かめる] [2: 件数を読む] [3: 値の形式を検査する（親は dataset_id と同じ規則）] [4: end で終わり、余りがないか確かめる],
//   引数: [text: 保存形式の文字列],
//   戻り値: [node: 読めた Dataset。壊れていれば nullopt],
//   副作用: [なし]
// }
[[nodiscard]] std::optional<LineageNode> parse_record(std::string_view text);

// {
//   責務: [PublishStepKind: 公開手順の1操作の種類を表す],
//   値: [create_file: 一時ファイルを書く] [sync_file: ファイルの内容を永続化する] [rename_file: 名前を最終名へ変える]
// }
enum class PublishStepKind : std::uint8_t { create_file, sync_file, rename_file };

// {
//   責務: [PublishStep: 公開手順の1操作を表す],
//   フィールド: [kind: 操作の種類] [name: 対象の名前] [target: rename の変更先] [content: create の内容]
// }
struct PublishStep {
    PublishStepKind kind = PublishStepKind::create_file;
    std::string name;
    std::string target;
    std::string content;
};

// {
//   責務: [build_publish_steps: 1レコードの公開手順を作る],
//   処理: [1: レコードの保存形式を作る] [2: 一時名へ書く] [3: sync_before_rename が真なら永続化してから最終名へ変える。偽なら逆順にする],
//   引数: [node: 公開する Dataset] [sync_before_rename: 名前変更の前に内容を永続化するか],
//   戻り値: [steps: 順に実行する操作],
//   エラー: [serialize_record と同じ],
//   副作用: [なし]
// }
[[nodiscard]] std::vector<PublishStep> build_publish_steps(const LineageNode& node, bool sync_before_rename);

// {
//   責務: [DiskModel: 電源断の模擬に使う簡易ディスク。通常の見え方と永続化済みの内容を分けて持つ],
//   フィールド: [live: 実行中に見える名前と内容] [synced: 永続化済みの内容]
// }
struct DiskModel {
    std::map<std::string, std::string> live;
    std::map<std::string, std::string> synced;
};

// {
//   責務: [apply_step: 1操作をディスクモデルへ反映する],
//   処理: [1: create は内容を書き永続化済みを消す] [2: sync は見えている内容を永続化する] [3: rename は名前と永続化済みを移す。変更先が既にあれば上書きせず失敗する],
//   引数: [disk: 反映先] [step: 操作],
//   戻り値: [],
//   エラー: [rename の変更先が既にあれば std::runtime_error],
//   副作用: [disk を変更する]
// }
void apply_step(DiskModel& disk, const PublishStep& step);

// {
//   責務: [RecoveryReport: 電源断後の再起動で見えた結果を表す],
//   フィールド: [visible: 有効な公開済みレコード] [corrupt_count: 壊れたレコードや不明なファイルの数]
//     [removed_temporary: 破棄した一時ファイルの数]
// }
struct RecoveryReport {
    std::vector<LineageNode> visible;
    std::size_t corrupt_count = 0;
    std::size_t removed_temporary = 0;
};

// {
//   責務: [simulate_crash_after: 手順の先頭から指定数だけ実行して電源断し、再起動後の見え方を返す],
//   処理: [1: 先頭から crash_after 個の操作を適用する] [2: 永続化済みの内容だけを残し、名前は残す（最悪条件）]
//        [3: 一時ファイルを破棄し、最終名のレコードを検査する],
//   引数: [steps: 公開手順] [crash_after: 電源断前に実行する操作数],
//   戻り値: [report: 再起動後の結果],
//   エラー: [変更先が既にある rename を含む場合は std::runtime_error],
//   副作用: [なし（モデル内だけで完結する）]
// }
[[nodiscard]] RecoveryReport simulate_crash_after(std::span<const PublishStep> steps, std::size_t crash_after);

} // namespace kadoka::dataset

#endif // KADOKA_DATASET_DATASET_PUBLISH_HPP
