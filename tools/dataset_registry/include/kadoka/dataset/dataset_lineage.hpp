#ifndef KADOKA_DATASET_DATASET_LINEAGE_HPP
#define KADOKA_DATASET_DATASET_LINEAGE_HPP

#include "kadoka/dataset/dataset_registry.hpp"

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::dataset {

// {
//   責務: [LineageNode: 複数親DAGの1Datasetと、漏洩検査に使う内容の要約を保持する],
//   フィールド: [dataset_id: 安定ID] [parent_ids: 親のID（空なら根）] [role: 用途]
//     [source_type: 生成元の種類] [content_id: 内容ハッシュ] [record_count: レコード数]
//     [game_ids: 対局ID] [series_ids: 対局系列ID]
// }
struct LineageNode {
    std::string dataset_id;
    std::vector<std::string> parent_ids;
    DatasetRole role = DatasetRole::training;
    std::string source_type;
    std::string content_id;
    std::uint64_t record_count = 0;
    std::vector<std::string> game_ids;
    std::vector<std::string> series_ids;
};

// {
//   責務: [LeakFinding: 異なる用途の2Datasetの間で見つかった漏洩の1件を表す],
//   フィールド: [kind: game_overlap・series_overlap・content_duplicate・lineage_pathのいずれか]
//     [dataset_a: 辞書順で小さいID] [dataset_b: 辞書順で大きいID] [detail: 重複した値、または派生の向き]
// }
struct LeakFinding {
    std::string kind;
    std::string dataset_a;
    std::string dataset_b;
    std::string detail;
};

// {
//   責務: [QuotaViolation: source別の件数上限を超えた事実を表す],
//   フィールド: [source_type: 生成元の種類] [limit: 指定された上限] [actual: 合計件数]
// }
struct QuotaViolation {
    std::string source_type;
    std::uint64_t limit = 0;
    std::uint64_t actual = 0;
};

// {
//   責務: [is_valid_token: 保存形式の区切りを含まない対局IDや系列IDの形式を判定する],
//   処理: [1: 空でなく128文字以下かを見る] [2: 英数字・_・-だけかを見る],
//   引数: [token: 判定する文字列],
//   戻り値: [valid: 使える形式ならtrue],
//   副作用: [なし]
// }
[[nodiscard]] bool is_valid_token(std::string_view token) noexcept;

// {
//   責務: [is_valid_registry_id: DatasetRegistry v1 と同じ規則で安定IDが使えるかを判定する（小文字英数字_-、Windows予約名を除く）],
//   処理: [1: 空でなく128文字以下かを見る] [2: 小文字英数字と_と-だけかを見る] [3: Windows予約名でないかを見る],
//   引数: [id: 判定するID],
//   戻り値: [valid: 使える形式ならtrue],
//   副作用: [なし]
// }
[[nodiscard]] bool is_valid_registry_id(std::string_view id) noexcept;

// {
//   責務: [is_valid_content_id: 内容IDが sha256: と小文字16進64桁の形式かを判定する],
//   処理: [1: 接頭辞を確認する] [2: 残りが小文字16進64桁かを確認する],
//   引数: [content_id: 判定する内容ID],
//   戻り値: [valid: 形式が正しければtrue],
//   副作用: [なし]
// }
[[nodiscard]] bool is_valid_content_id(std::string_view content_id) noexcept;

// {
//   責務: [validate_lineage_nodes: DAGの識別子・親参照・循環を検査する],
//   処理: [1: 各IDの形式を検査する] [2: IDの重複を検査する] [3: 親が集合内に存在し、自分自身を親に持たないかを検査する]
//        [4: 同じ親を2回書いていないかを検査する] [5: 循環がないかを検査する],
//   引数: [nodes: 検査するノード集合],
//   戻り値: [],
//   エラー: [違反があればstd::invalid_argument]
// }
void validate_lineage_nodes(std::span<const LineageNode> nodes);

// {
//   責務: [resolve_generations: 複数親の世代を計算する],
//   処理: [1: validate_lineage_nodesで検査する] [2: 親を持たないノードの世代を0にする] [3: 親が全て確定したノードの世代を親の最大値+1にする],
//   引数: [nodes: 検査済みのノード集合],
//   戻り値: [generations: IDから世代への対応（ID順）],
//   エラー: [検査違反はstd::invalid_argument]
// }
[[nodiscard]] std::map<std::string, std::uint32_t> resolve_generations(std::span<const LineageNode> nodes);

// {
//   責務: [ancestors_of: 指定Datasetの全祖先をID順に列挙する],
//   処理: [1: 親を辿る幅優先探索で全祖先を集める] [2: 自分自身を除いてID順に並べる],
//   引数: [nodes: 検査済みのノード集合] [dataset_id: 起点のID],
//   戻り値: [ancestors: 重複のない祖先ID],
//   エラー: [起点が集合にない場合はstd::invalid_argument]
// }
[[nodiscard]] std::vector<std::string> ancestors_of(std::span<const LineageNode> nodes, const std::string& dataset_id);

// {
//   責務: [find_leak_findings: 用途が異なる2Datasetの間の重複と派生関係を列挙する],
//   処理: [1: 検査済みか確認する] [2: 用途の異なる全ペアを辞書順に作る] [3: 対局ID・系列ID・内容IDの重複を調べる]
//        [4: 一方がもう一方の祖先なら派生の経路として記録する] [5: 種類・IDの順に並べる],
//   引数: [nodes: 検査するノード集合],
//   戻り値: [findings: 見つかった漏洩（空なら漏洩なし）],
//   エラー: [検査違反はstd::invalid_argument]
// }
[[nodiscard]] std::vector<LeakFinding> find_leak_findings(std::span<const LineageNode> nodes);

// {
//   責務: [check_source_quota: source別の合計件数が上限を超えていないかを検査する],
//   処理: [1: source_typeごとにrecord_countを合計する] [2: 上限が指定されたsource_typeだけ比べる] [3: source_type順に並べる],
//   引数: [nodes: 検査するノード集合] [limits: source_typeから件数上限への対応（上限を指定しない種類は検査しない）],
//   戻り値: [violations: 超過した種類の一覧],
//   副作用: [なし]
// }
[[nodiscard]] std::vector<QuotaViolation> check_source_quota(std::span<const LineageNode> nodes,
                                                             const std::map<std::string, std::uint64_t>& limits);

// {
//   責務: [role_name: 用途を保存形式の英小文字の名前にする],
//   処理: [1: training・validation・benchmark・league_evalのいずれかを返す],
//   引数: [role: 用途],
//   戻り値: [name: 保存形式の名前],
//   副作用: [なし]
// }
[[nodiscard]] std::string_view role_name(DatasetRole role) noexcept;

} // namespace kadoka::dataset

#endif // KADOKA_DATASET_DATASET_LINEAGE_HPP
