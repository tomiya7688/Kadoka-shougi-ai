#pragma once

// {
//   責務: [木の統計を使う探索方式（UCT と PUCT）を、同じ局面・同じ先後入れ替えの組で対局させて比べる同条件比較を提供する。学習前後の木を並べて比べる口も持つ],
//   依存: [kadoka_shogi_tree_training の TreeTrainingBaseModel と source_stats、kadoka_shogi_tree_strategy の UCT・PUCT、kadoka_shogi_core]
// }

#include "kadoka/tree/pure_tree.hpp"
#include "kadoka/tree_strategy/tree_search_strategy.hpp"
#include "kadoka/tree_training/source_stats.hpp"
#include "kadoka/tree_training/tree_training_base.hpp"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::tree_training {

// {
//   責務: [kCompareOpeningPlies: 同条件比較の開始局面を作る無作為手数を与える],
//   補足: [仮の値。Issue #197 の比較条件で決める。同じ組の2局は同じ開始局面を使う]
// }
inline constexpr std::uint32_t kCompareOpeningPlies = 4; // 仮の値: #197

// {
//   責務: [kDefaultCompareSimulations: 1手あたりの再探索回数の既定値を与える],
//   補足: [仮の値。Issue #197 の探索予算で決める。0 は再探索しない（子辺の統計による1手選択）]
// }
inline constexpr std::uint32_t kDefaultCompareSimulations = 16; // 仮の値: #197

// {
//   責務: [CompareSide: 比較の片側（名前・探索方式・データ源の重み）を保持する],
//   フィールド: [name: 表示名（識別子の規則に従う）] [strategy: 探索方式（呼び出し側が所有し、null は不可）] [weights: この側が見るデータ源の重み]
// }
struct CompareSide {
    std::string name{};
    const kadoka::tree_strategy::TreeSearchStrategy* strategy{nullptr};
    SourceWeights weights{all_sources_weight()};
};

// {
//   責務: [ComparePlan: 同条件比較の条件（seed・組の数・手数上限・開始局面の手数・再探索回数）を保持する],
//   フィールド: [seed: 開始局面の乱数の種] [pairs: 先後を入れ替えた組の数（1組で2局）] [max_plies: 手数上限。超えた局は引き分け] [opening_plies: 開始局面を作る無作為手数] [simulations: 1手あたりの再探索回数（0なら再探索しない）] [adjudicate_repetition: 真なら Core の千日手の裁定（同一局面4回の引き分け・連続王手の反則負け）を使う。偽なら裁定しない（手数上限までの旧挙動）]
// }
struct ComparePlan {
    std::uint64_t seed{0};
    std::uint32_t pairs{0};
    std::uint32_t max_plies{kDefaultSelfPlayMaxPlies};
    std::uint32_t opening_plies{kCompareOpeningPlies};
    std::uint32_t simulations{kDefaultCompareSimulations};
    bool adjudicate_repetition{true};
};

// {
//   責務: [GameEndReason: 1局が終わった理由を表す],
//   処理: [1: Checkmate は詰み（勝敗あり）] [2: NoLegalMovesWin は合法手なしで勝敗が付いた終局] [3: TerminalDraw は局面判定が勝者なしの終局] [4: PlyLimit は手数上限] [5: NoLegalMovesUnadjudicated は終局判定が進行中なのに合法手が無い場合] [6: Repetition は千日手（同一局面4回、Core の adjudicate_repetition による引き分け）] [7: PerpetualCheckLoss は連続王手の千日手による反則負け]
// }
enum class GameEndReason : std::uint8_t {
    Checkmate,
    NoLegalMovesWin,
    TerminalDraw,
    PlyLimit,
    NoLegalMovesUnadjudicated,
    Repetition,
    PerpetualCheckLoss,
};

// {
//   責務: [game_end_reason_name: 終局理由を JSON に書く名前（例: "ply_limit"）にする],
//   引数: [reason: 終局理由],
//   戻り値: [name: 固定の名前]
// }
[[nodiscard]] const char* game_end_reason_name(GameEndReason reason) noexcept;

// {
//   責務: [GameRecord 相当の1局の記録: 第1側から見た結果・終局理由・手数・先後を保持する],
//   フィールド: [outcome: 0 は第1側の勝ち、1 は第2側の勝ち、2 は引き分け] [reason: 終局理由] [plies: 指した手数] [first_is_black: 第1側が先手か] [max_position_count: 同一局面（盤・持ち駒・手番。手数は無視）の最大出現回数] [distinct_positions: 出現した異なる局面の数] [start_sfen: 開始局面（棋譜の識別）]
// }
struct CompareGameRecord {
    std::uint8_t outcome{2};
    GameEndReason reason{GameEndReason::PlyLimit};
    std::uint32_t plies{0};
    bool first_is_black{true};
    std::uint32_t max_position_count{0};
    std::uint32_t distinct_positions{0};
    std::string start_sfen{};
};

// {
//   責務: [ComparisonResult: 同条件比較の結果（第1側から見た勝敗分け）を保持する],
//   フィールド: [first_name・second_name: 比較した両側の名前] [games: 局数] [first_wins・second_wins・draws: 第1側から見た勝ち・負け・引き分け] [records: 1局ごとの記録（終局理由つき。対局順）]
// }
struct ComparisonResult {
    std::string first_name{};
    std::string second_name{};
    std::uint64_t games{0};
    std::uint64_t first_wins{0};
    std::uint64_t second_wins{0};
    std::uint64_t draws{0};
    std::vector<CompareGameRecord> records{};

    // {
    //   責務: [first_score_rate: 第1側の得点率（勝ち1・引き分け0.5）を返す],
    //   処理: [1: 局数が0なら0を返す] [2: (勝ち + 引き分け/2) を局数で割る],
    //   引数: [なし],
    //   戻り値: [rate: 0以上1以下の得点率],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] double first_score_rate() const noexcept;
};

// {
//   責務: [compare_tree_models: 2つの木（それぞれの探索方式と重み）を、同じ開始局面と先後入れ替えの組で対局させ、第1側の勝敗を数える。学習前後の木を比べる口],
//   処理: [1: 計画と両側を検証する] [2: seed から組ごとの開始局面を作る] [3: 同じ開始局面で先後を入れ替えて2局指す] [4: 各手は手番側の木で、再探索（選択・葉の評価・backup）を simulations 回行い、訪問の多い手を選ぶ] [5: 手数上限・合法手なしは引き分け],
//   引数: [first_model: 第1側の木] [first: 第1側] [second_model: 第2側の木] [second: 第2側] [plan: 比較条件],
//   戻り値: [result: 第1側から見た勝敗],
//   副作用: [なし（両方の木は変えない）],
//   エラー: [手数上限0、探索方式が null、名前が識別子でない、重みが不正なら invalid_argument]
//   補足: [葉の評価は木の経験価値（子辺の訪問重みつき平均）、終局葉は確定結果。learned value と heuristic は未実装（#197）]
// }
[[nodiscard]] ComparisonResult compare_tree_models(const TreeTrainingBaseModel& first_model, const CompareSide& first,
                                                   const TreeTrainingBaseModel& second_model, const CompareSide& second,
                                                   const ComparePlan& plan);

// {
//   責務: [compare_tree_sides: 同じ木を両側で使う同条件比較を行う（compare_tree_models の既定の形）],
//   処理: [1: model を両側の木として compare_tree_models に渡す],
//   引数: [model: 統計を持つ木] [first: 第1側] [second: 第2側] [plan: 比較条件],
//   戻り値: [result: 第1側から見た勝敗],
//   副作用: [なし（木は変えない）],
//   エラー: [compare_tree_models と同じ]
// }
[[nodiscard]] ComparisonResult compare_tree_sides(const TreeTrainingBaseModel& model, const CompareSide& first,
                                                  const CompareSide& second, const ComparePlan& plan);

// {
//   責務: [comparison_to_json: 同条件比較の条件と結果を、再現用の JSON 文字列にする],
//   処理: [1: 名前・条件・勝敗を固定の順で JSON にする] [2: 得点率を添える],
//   引数: [result: 比較結果] [plan: 比較条件],
//   戻り値: [json: JSON 文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string comparison_to_json(const ComparisonResult& result, const ComparePlan& plan);

// {
//   責務: [TreeSelfPlayConfig: 木自身が指す自己対局（学習▶対局▶再学習の「対局」）の条件を保持する],
//   フィールド: [seed: 乱数の種] [games: 局数] [max_plies: 手数上限] [opening_plies: 局ごとに変える無作為の開始手数（棋譜の多様化）] [simulations: 1手あたりの再探索回数] [dataset_id・game_id_prefix: 棋譜の由来と識別子の接頭辞] [adjudicate_repetition: 千日手を Core の規則で裁定するか] [stop: 非 null で真になったら、次の局を始めずに打ち切る（GUI からの停止用。所有しない）]
// }
struct TreeSelfPlayConfig {
    std::uint64_t seed{0};
    std::uint32_t games{0};
    std::uint32_t max_plies{kDefaultSelfPlayMaxPlies};
    std::uint32_t opening_plies{kCompareOpeningPlies};
    std::uint32_t simulations{kDefaultCompareSimulations};
    std::string dataset_id{};
    std::string game_id_prefix{};
    bool adjudicate_repetition{true};
    const std::atomic<bool>* stop{nullptr};
};

// {
//   責務: [TreeSelfPlayResult: 木自身の自己対局の棋譜と、局ごとの終局理由を保持する],
//   フィールド: [games: 棋譜（moves_usi は無作為の開始手も含む全手順）] [reasons: games と同じ順の終局理由]
// }
struct TreeSelfPlayResult {
    std::vector<GameRecord> games{};
    std::vector<GameEndReason> reasons{};
};

// {
//   責務: [generate_tree_self_play_games: 現在の木で両側を指す自己対局を生成し、学習に取り込める棋譜と終局理由を返す],
//   処理: [1: 局ごとに平手から無作為手を指して開始局面を変える] [2: 以降は木の再探索（選択・葉の評価・backup）で両側の手を選ぶ] [3: 詰み・合法手なし・手数上限・千日手（Core の adjudicate_repetition）で終える] [4: 勝敗と終局理由を棋譜に付ける],
//   引数: [model: 指す木（変えない）] [side: 探索方式と重み] [config: 条件],
//   戻り値: [result: 棋譜と終局理由],
//   副作用: [なし],
//   エラー: [局数0・手数上限0・識別子でない dataset_id と接頭辞・探索方式が null は invalid_argument]
// }
[[nodiscard]] TreeSelfPlayResult generate_tree_self_play_games(const TreeTrainingBaseModel& model,
                                                               const CompareSide& side,
                                                               const TreeSelfPlayConfig& config);

} // namespace kadoka::tree_training
