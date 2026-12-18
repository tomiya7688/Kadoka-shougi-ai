#pragma once

// {
//   責務: [TreeTrainingBaseModel: 空の木から、自己対局と他データ源の対局を統計として取り込む学習用ベースモデルを提供する],
//   依存: [kadoka_shogi_core（合法手・終局判定）, kadoka_shogi_pure_tree（木の保存形式）, kadoka_shogi_tree_training の source_stats]
// }

#include "kadoka/tree/pure_tree.hpp"
#include "kadoka/tree_training/source_stats.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::tree_training {

// {
//   責務: [GameResult: 対局の結果（先手勝ち・後手勝ち・引き分け）を表す],
//   処理: [1: 先手勝ち・後手勝ち・引き分けの3種を固定する]
// }
enum class GameResult : std::uint8_t {
    BlackWin = 0,
    WhiteWin = 1,
    Draw = 2,
};

// {
//   責務: [GameRecord: 木へ取り込む1局（指し手列・結果・データ源・由来識別子）を保持する],
//   フィールド: [dataset_id: 由来のデータセット識別子] [game_id: 対局識別子（dataset_id と組で二重加算を防ぐ）] [source: データ源] [moves_usi: 開始局面からのUSI指し手列] [result: 対局結果]
// }
struct GameRecord {
    std::string dataset_id{};
    std::string game_id{};
    DataSource source{DataSource::Self};
    std::vector<std::string> moves_usi{};
    GameResult result{GameResult::Draw};
};

// {
//   責務: [SelfPlayConfig: 自己対局の生成条件（seed・局数・手数上限・由来）を保持する],
//   フィールド: [seed: 乱数の種] [games: 生成する局数] [max_plies: 手数上限。超えたら引き分け] [dataset_id: 生成した対局の由来] [game_id_prefix: 対局識別子の接頭辞]
// }
struct SelfPlayConfig {
    std::uint64_t seed{0};
    std::uint32_t games{0};
    std::uint32_t max_plies{0};
    std::string dataset_id{};
    std::string game_id_prefix{};
};

// {
//   責務: [kDefaultSelfPlayMaxPlies: 自己対局の既定の手数上限を与える],
//   補足: [仮の値。Issue #197 の探索予算と合わせて決める。上限で終わった局は引き分けとして数える]
// }
inline constexpr std::uint32_t kDefaultSelfPlayMaxPlies = 256; // 仮の値: #197

// {
//   責務: [self_play_policy_name: 自己対局の着手方針の識別名を返す（設定ハッシュに入れる）],
//   処理: [1: 一様ランダムな合法手の方針名を返す],
//   引数: [なし],
//   戻り値: [name: 方針名],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string_view self_play_policy_name() noexcept;

// {
//   責務: [training_config_hash: 自己対局の設定から再現用のハッシュ（FNV-1a 64bit、16進）を作る],
//   処理: [1: 設定を固定の順で正準文字列にする] [2: FNV-1a 64bit で畳み込み16進で返す],
//   引数: [config: 自己対局の設定],
//   戻り値: [hash: 16桁の16進文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string training_config_hash(const SelfPlayConfig& config);

// {
//   責務: [generate_self_play_games: 空の木から始める自己対局を、seed から再現可能に生成する],
//   処理: [1: 設定を検証する] [2: 開始局面から各手で一様ランダムに合法手を選ぶ] [3: 終局判定か手数上限で局を終える] [4: 勝敗を GameRecord にする],
//   引数: [config: 自己対局の設定],
//   戻り値: [games: 生成した対局の列（同じ設定なら同じ列）],
//   副作用: [なし],
//   エラー: [手数上限0、または dataset_id・game_id_prefix が不正な識別子なら invalid_argument]
// }
[[nodiscard]] std::vector<GameRecord> generate_self_play_games(const SelfPlayConfig& config);

// {
//   責務: [EdgeView: 局面の1つの子辺について、指し手と重みつきの見え方（探索の入力）を保持する],
//   フィールド: [move_usi: USI形式の指し手] [visits: 生の訪問回数（重みをかけない）] [mean_value: データ源の重みつき平均価値（辺を指す側の視点）]
// }
struct EdgeView {
    std::string move_usi{};
    std::uint64_t visits{0};
    double mean_value{0.0};
};

// {
//   責務: [TreeTrainingBaseModel: 木の構造（Pure Tree 形式）とデータ源別統計を持ち、対局の取り込みと書き出しを行う],
//   処理: [1: 空の木から始める] [2: 対局の指し手を辿り、局面ごとのノードと手ごとの辺を作る] [3: 各ノードと辺へ勝敗をデータ源つきで加える] [4: 同じ dataset_id と game_id は一度だけ取り込む],
//   フィールド: [nodes_: ノード一覧（局面と経路の識別子を持つ）] [edges_: 辺一覧（親・手・子）] [edge_index_: 親ノードと手から辺を引く索引] [stats_: データ源別統計と適用済み記録]
//   補足: [公式の強さの主張はしない。統計を作るデータ生成器として扱う]
// }
class TreeTrainingBaseModel {
  public:
    // {
    //   責務: [TreeTrainingBaseModel: 空の木を持つモデルを作る],
    //   処理: [1: ノードも辺も統計も無い状態にする],
    //   引数: [なし],
    //   戻り値: [model: 空のモデル],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    TreeTrainingBaseModel() = default;

    // {
    //   責務: [learn_game: 1局を木へ取り込み、各ノードと辺の統計を更新する],
    //   処理: [1: 指し手列を開始局面から合法手として検証する] [2: dataset_id と game_id の組が適用済みなら何もしない] [3: 初回なら、局面ごとのノードと手ごとの辺を作りながら、通過した各ノードと辺へ勝敗を加える],
    //   引数: [game: 取り込む対局],
    //   戻り値: [applied: 今回取り込んだら真。二重取り込みなら偽],
    //   副作用: [木と統計が変わる（二重取り込みでは変わらない）],
    //   エラー: [指し手が不正・非合法、または識別子が不正なら invalid_argument。その場合は何も変えない]
    // }
    [[nodiscard]] bool learn_game(const GameRecord& game);

    // {
    //   責務: [learn_games: 対局の列を順に取り込み、実際に取り込んだ局数を返す],
    //   処理: [1: 各対局を learn_game で取り込む] [2: 取り込めた数を数える],
    //   引数: [games: 取り込む対局の列],
    //   戻り値: [applied_count: 今回取り込んだ局数],
    //   副作用: [木と統計が変わる],
    //   エラー: [learn_game と同じ]
    // }
    [[nodiscard]] std::size_t learn_games(const std::vector<GameRecord>& games);

    // {
    //   責務: [node_count: ノード数を返す],
    //   処理: [1: ノード一覧の件数を返す],
    //   引数: [なし],
    //   戻り値: [count: ノード数（空の木なら0）],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::size_t node_count() const noexcept;

    // {
    //   責務: [edge_count: 辺数を返す],
    //   処理: [1: 辺一覧の件数を返す],
    //   引数: [なし],
    //   戻り値: [count: 辺数],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::size_t edge_count() const noexcept;

    // {
    //   責務: [stats: データ源別統計と適用済み記録への参照を返す],
    //   処理: [1: 内部の統計表を読み取り専用で返す],
    //   引数: [なし],
    //   戻り値: [table: 統計表],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] const SourceStatsTable& stats() const noexcept;

    // {
    //   責務: [child_views: 局面の子辺について、重みつきの訪問と平均価値を返す（探索の入力用）。生統計は変えない],
    //   処理: [1: SFEN が一致するノードを探し、複数あれば訪問数が最大のものを使う] [2: そのノードの辺ごとに重みつきの見え方を作る] [3: 辺の作成順に返す],
    //   引数: [position_sfen: 局面のSFEN] [weights: データ源の重み（0以上の有限値）],
    //   戻り値: [views: 辺ごとの指し手・生の訪問数・重み平均価値。局面が木に無ければ空],
    //   副作用: [なし],
    //   エラー: [重みが負または非有限なら invalid_argument]
    // }
    [[nodiscard]] std::vector<EdgeView> child_views(std::string_view position_sfen, const SourceWeights& weights) const;

    // {
    //   責務: [dataset_ids: 取り込んだ対局の dataset_id を重複なく昇順で返す],
    //   処理: [1: 適用済み記録から dataset_id を集める],
    //   引数: [なし],
    //   戻り値: [ids: dataset_id の一覧],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::vector<std::string> dataset_ids() const;

    // {
    //   責務: [export_pure_tree: 木を、全データ源を合算した Pure Tree（KADOKA_PURE_TREE 1）として書き出す],
    //   処理: [1: 空の木なら空の PureTree を返す] [2: 各ノード・辺の全データ源の合計を訪問・勝敗・平均にして詰める] [3: ルートと辺を登録する],
    //   引数: [なし],
    //   戻り値: [tree: 書き出した Pure Tree],
    //   副作用: [なし],
    //   エラー: [Pure Tree の検証に失敗した場合は invalid_argument]
    // }
    [[nodiscard]] kadoka::shogi::tree::PureTree export_pure_tree() const;

    // {
    //   責務: [restore: Pure Tree と統計表から、保存した状態のモデルを復元する（checkpoint/resume）],
    //   処理: [1: ノードと辺を Pure Tree から読む] [2: 辺の索引を作る] [3: 統計表を取り込む],
    //   引数: [tree: 保存された Pure Tree] [stats: 保存された統計表],
    //   戻り値: [model: 復元したモデル],
    //   副作用: [なし],
    //   エラー: [木が空でないのに統計と食い違うなどの不整合は invalid_argument]
    // }
    [[nodiscard]] static TreeTrainingBaseModel restore(const kadoka::shogi::tree::PureTree& tree,
                                                       SourceStatsTable stats);

  private:
    struct NodeRecord {
        std::string id{};
        std::string position_identity{};
        std::string path_identity{};
    };

    struct EdgeRecord {
        std::string id{};
        std::string parent_node_id{};
        std::string child_node_id{};
        std::string move_usi{};
    };

    // {
    //   責務: [find_or_create_edge: 親ノードと手から辺を探し、無ければ子ノードと辺を作る],
    //   処理: [1: 索引で辺を探す] [2: 無ければ子ノードを作り、辺を追加する],
    //   引数: [parent_index: 親ノードの添字] [move_usi: 正準化したUSI指し手] [child_position: 子局面のSFEN] [child_path: 子の経路識別子],
    //   戻り値: [child_index: 子ノードの添字],
    //   副作用: [ノードと辺と索引が増えることがある],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::size_t find_or_create_child(std::size_t parent_index, const std::string& move_usi,
                                                   const std::string& child_position, const std::string& child_path);

    std::vector<NodeRecord> nodes_{};
    std::vector<EdgeRecord> edges_{};
    std::map<std::pair<std::string, std::string>, std::size_t> edge_index_{};
    SourceStatsTable stats_{};
};

} // namespace kadoka::tree_training
