#pragma once

// {
//   責務: [木の探索ログ（根の訪問分布・根の価値・確信度・停止理由）を作り、JSON Lines で書き出し、Dataset Registry と Recipe の参照へ接続する],
//   依存: [kadoka_shogi_tree_training の TreeTrainingBaseModel と source_stats、kadoka_shogi_dataset_registry、kadoka_shogi_training_recipe]
// }

#include "kadoka/dataset/dataset_registry.hpp"
#include "kadoka/training/training_recipe.hpp"
#include "kadoka/tree_training/source_stats.hpp"
#include "kadoka/tree_training/tree_training_base.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace kadoka::tree_training {

// {
//   責務: [kSearchLogFormat: 探索ログの形式名と版を与える],
//   補足: [各行に format と version を書く]
// }
inline constexpr std::string_view kSearchLogFormat = "kadoka.search_log";
inline constexpr int kSearchLogVersion = 1;

// {
//   責務: [SearchLogChild: 根の1手について、訪問回数・訪問割合・平均価値を保持する],
//   フィールド: [move_usi: USI形式の指し手] [visits: 生の訪問回数] [visit_share: 根の訪問に占める割合（0以上1以下）] [mean_value: 重みつき平均価値（辺を指す側の視点）]
// }
struct SearchLogChild {
    std::string move_usi{};
    std::uint64_t visits{0};
    double visit_share{0.0};
    double mean_value{0.0};
};

// {
//   責務: [SearchLogEntry: 1局面の探索ログ（根の訪問分布・根の価値・確信度・停止理由）を保持する],
//   フィールド: [position_sfen: 局面のSFEN] [visit_budget: 訪問予算（停止判定に使う）] [root_visits: 根の子の訪問合計] [children: 根の手ごとの統計] [root_value: 訪問で重みつけた根の平均価値] [confidence: 最多訪問手の訪問割合] [stop_reason: 停止理由]
//   補足: [stop_reason は budget_exhausted（訪問合計が予算以上）、tree_exhausted（予算に届かず木の子が尽きた）、no_children（木に子が無い）のいずれか]
// }
struct SearchLogEntry {
    std::string position_sfen{};
    std::uint64_t visit_budget{0};
    std::uint64_t root_visits{0};
    std::vector<SearchLogChild> children{};
    double root_value{0.0};
    double confidence{0.0};
    std::string stop_reason{};
};

// {
//   責務: [build_search_log_entry: 局面について、木の統計から探索ログを作る],
//   処理: [1: 局面の子辺の重みつき統計を読む] [2: 訪問合計と訪問割合を作る] [3: 訪問で重みつけた根の価値と最多訪問手の割合を作る] [4: 予算と子の有無から停止理由を決める],
//   引数: [model: 統計を持つ木] [position_sfen: 局面のSFEN] [weights: データ源の重み] [visit_budget: 訪問予算],
//   戻り値: [entry: 探索ログ],
//   副作用: [なし],
//   エラー: [重みが不正なら invalid_argument]
// }
[[nodiscard]] SearchLogEntry build_search_log_entry(const TreeTrainingBaseModel& model, std::string_view position_sfen,
                                                    const SourceWeights& weights, std::uint64_t visit_budget);

// {
//   責務: [collect_search_logs: 対局列の各局面について探索ログを作る（局面の順・対局の順で、上限まで）],
//   処理: [1: 各対局を平手から指し手どおりに進める] [2: 指す前の局面ごとに build_search_log_entry を呼ぶ] [3: 上限に達したら止める],
//   引数: [model: 統計を持つ木] [games: 対局の列] [weights: データ源の重み] [visit_budget: 訪問予算] [max_entries: 作るログの上限],
//   戻り値: [entries: 探索ログの列],
//   副作用: [なし],
//   エラー: [指し手が不正・非合法なら invalid_argument]
// }
[[nodiscard]] std::vector<SearchLogEntry> collect_search_logs(const TreeTrainingBaseModel& model,
                                                              const std::vector<GameRecord>& games,
                                                              const SourceWeights& weights, std::uint64_t visit_budget,
                                                              std::size_t max_entries);

// {
//   責務: [search_log_entry_to_json: 探索ログ1件を、形式名と版つきの1行の JSON にする],
//   処理: [1: 形式名と版を先頭に書く] [2: 局面・予算・根の統計・子の統計を固定の順で書く],
//   引数: [entry: 探索ログ],
//   戻り値: [line: JSON 1行（改行なし）],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string search_log_entry_to_json(const SearchLogEntry& entry);

// {
//   責務: [write_search_logs: 探索ログの列を JSON Lines のファイルへ書く],
//   処理: [1: 親ディレクトリを作る] [2: 1件ずつ1行で書く],
//   引数: [file: 出力先ファイル] [entries: 探索ログの列],
//   戻り値: [なし],
//   副作用: [ファイルを作る・上書きする],
//   エラー: [入出力に失敗したら runtime_error]
// }
void write_search_logs(const std::filesystem::path& file, const std::vector<SearchLogEntry>& entries);

// {
//   責務: [SearchLogDatasetSpec: 探索ログを Dataset Registry に登録するための情報を保持する],
//   フィールド: [dataset_id: 登録する dataset_id] [generator_model_version: 生成した木の版] [search_config_hash: 探索設定のハッシュ] [training_config_hash: 学習設定のハッシュ] [created_at: 作成日時（UTC の ISO 8601 形式）] [license: ライセンス]
// }
struct SearchLogDatasetSpec {
    std::string dataset_id{};
    std::string generator_model_version{};
    std::string search_config_hash{};
    std::string training_config_hash{};
    std::string created_at{};
    std::string license{};
};

// {
//   責務: [register_search_log_dataset: 探索ログの由来（生成した木・設定ハッシュ）を Dataset Registry に登録する],
//   処理: [1: 生成元を願いの大樹の model_id にする] [2: source_type を self_play にする（Dataset Registry が許す種類のうち自己対局由来）] [3: 学習用の role で登録する],
//   引数: [registry: 登録先の Dataset Registry] [spec: 登録情報],
//   戻り値: [なし],
//   副作用: [Registry にメタデータを1件追加する],
//   エラー: [登録が拒否されたら invalid_argument（重複や不正な項目）]
// }
void register_search_log_dataset(kadoka::dataset::DatasetRegistry& registry, const SearchLogDatasetSpec& spec);

// {
//   責務: [check_recipe_dataset_references: Recipe の全 dataset 参照が Dataset Registry に存在するかを検査する],
//   処理: [1: 各 dataset_id を Registry で引く] [2: 無いものがあれば報告する],
//   引数: [recipe: 検査する Recipe] [registry: 参照先の Dataset Registry],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [未登録の dataset_id があれば invalid_argument（dataset_id を含む）]
// }
void check_recipe_dataset_references(const kadoka::shogi::training::OfficialTrainingRecipe& recipe,
                                     const kadoka::dataset::DatasetRegistry& registry);

} // namespace kadoka::tree_training
