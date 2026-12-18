#pragma once

// {
//   責務: [願いの大樹の学習サイクルを提供する。自己対局を契機（終局ごと・N局ごと）で取り込み、学習前後を同条件で比べ、悪化した更新を採用しない。時間上限と記録を持つ],
//   依存: [kadoka_shogi_tree_training の TreeTrainingBaseModel・自己対局・同条件比較・配布形式の識別子]
// }

#include "kadoka/tree_training/tree_search_compare.hpp"
#include "kadoka/tree_training/tree_training_base.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::tree_training {

// {
//   責務: [LearningTrigger: 学習の契機（終局ごと・N局ごと）を表す。リアルタイムは後続（#428）],
//   処理: [1: 終局ごと（1局ごとに学習と比較）と N 局ごと の2種を固定する]
// }
enum class LearningTrigger : std::uint8_t {
    PerGame = 0,
    EveryNGames = 1,
};

// {
//   責務: [kDefaultLearningWallClockMs: 1サイクルの既定の時間上限（ミリ秒）を与える],
//   補足: [仮の値。Issue #428 の計算資源の上限で決める。上限は学習イベントの境界で判定する]
// }
inline constexpr std::uint64_t kDefaultLearningWallClockMs = 600000; // 仮の値: #428

// {
//   責務: [kDefaultMinScoreRate: 採用に必要な得点率の下限（学習後が学習前に対して）を与える],
//   補足: [仮の値。Issue #428 の採用条件で決める。採用は得点率が下限を超えた時だけ（同点は棄却。改善した更新だけを採用する #428）]
// }
inline constexpr double kDefaultMinScoreRate = 0.5; // 仮の値: #428

// {
//   責務: [LearningCyclePlan: 1サイクルの条件（自己対局の生成・契機・比較・採用の下限・時間上限）を保持する],
//   フィールド: [seed・games・max_plies・dataset_id・game_id_prefix: 自己対局の条件] [trigger・every_n_games: 学習の契機（EveryNGames のときだけ every_n_games を使う）] [compare: 学習前後の同条件比較の条件] [side: 比較に使う探索方式と重み（学習後と学習前で同じ）] [min_score_rate: 採用に必要な得点率の下限] [max_wall_clock_ms: 時間上限（ミリ秒。0 は不可）]
// }
struct LearningCyclePlan {
    std::uint64_t seed{0};
    std::uint32_t games{0};
    std::uint32_t max_plies{kDefaultSelfPlayMaxPlies};
    std::string dataset_id{};
    std::string game_id_prefix{};
    LearningTrigger trigger{LearningTrigger::PerGame};
    std::uint32_t every_n_games{0};
    ComparePlan compare{};
    CompareSide side{};
    double min_score_rate{kDefaultMinScoreRate};
    std::uint64_t max_wall_clock_ms{kDefaultLearningWallClockMs};
};

// {
//   責務: [LearningEvent: 1回の学習イベント（学習後と学習前の比較と採用の結果）を保持する],
//   フィールド: [first_game_index・last_game_index: 取り込んだ自己対局の範囲（0始まり、last は含まない）] [comparison: 学習後を第1側、学習前を第2側とした同条件比較] [accepted: 採用したら真]
// }
struct LearningEvent {
    std::uint64_t first_game_index{0};
    std::uint64_t last_game_index{0};
    ComparisonResult comparison{};
    bool accepted{false};
};

// {
//   責務: [LearningCycleReport: 1サイクルの記録（前後の木の識別子・データセット・契機ごとの比較・停止理由）を保持する],
//   フィールド: [champion_before・champion_after: 学習前後の木の識別子（model_identity）] [self_play_config_hash: 自己対局の設定ハッシュ] [dataset_ids: 使用した dataset の一覧] [generated_games: 生成した局数] [learned_games: 採用して木に残った局数] [rejected_games: 棄却された局数] [events: 学習イベントの列] [stop_reason: completed または time_budget_exhausted]
// }
struct LearningCycleReport {
    std::string champion_before{};
    std::string champion_after{};
    std::string self_play_config_hash{};
    std::vector<std::string> dataset_ids{};
    std::uint64_t generated_games{0};
    std::uint64_t learned_games{0};
    std::uint64_t rejected_games{0};
    std::vector<LearningEvent> events{};
    std::string stop_reason{};
};

// {
//   責務: [LearningCycleOutcome: サイクルの結果（採用後の木と記録）を保持する],
//   フィールド: [champion: 採用後の木（採用が無ければ学習前と同じ木）] [report: 記録]
// }
struct LearningCycleOutcome {
    TreeTrainingBaseModel champion{};
    LearningCycleReport report{};
};

// {
//   責務: [model_identity: 木の内容から識別子（FNV-1a 64bit の16進）を作る。チェックポイントの同一性の確認に使う],
//   処理: [1: 木の Pure Tree 表現と統計の保存形式を連結する] [2: FNV-1a 64bit で畳み込む] [3: 16桁の16進と接頭辞 fnv1a64: を付ける],
//   引数: [model: 識別子を作る木],
//   戻り値: [identity: 識別子の文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string model_identity(const TreeTrainingBaseModel& model);

// {
//   責務: [run_learning_cycle: 自己対局を契機ごとに取り込み、各イベントで学習後と学習前を同条件で比べ、得点率が下限を超える更新だけを採用する],
//   処理: [1: 計画を検証する] [2: seed から自己対局を生成する] [3: 契機ごとの区間に分ける] [4: 区間ごとに、採用中の木の複製へ取り込み、採用中の木と同条件比較する] [5: 得点率が下限を超えたら採用し、それ以外は棄却する] [6: 時間上限を超えたら残りを打ち切り、停止理由を書く],
//   引数: [champion: 学習前の木] [plan: サイクルの条件],
//   戻り値: [outcome: 採用後の木と記録],
//   副作用: [なし（引数の木は変えない）],
//   エラー: [局数0・手数上限0・時間上限0・終局ごとでない N=0・非有限の下限・不正な識別子は invalid_argument]
//   補足: [時間上限は利用の時間で判定するため、上限に達した場合の結果は再現しない。それ以外は seed から再現できる。リアルタイム取り込みは未実装（#428）]
// }
[[nodiscard]] LearningCycleOutcome run_learning_cycle(const TreeTrainingBaseModel& champion,
                                                      const LearningCyclePlan& plan);

// {
//   責務: [learning_cycle_to_json: サイクルの記録を、再現と確認に使う JSON 文字列にする],
//   処理: [1: 条件・識別子・局数・停止理由を固定の順で書く] [2: イベントごとに区間・勝敗・得点率・採用の有無を書く],
//   引数: [report: サイクルの記録],
//   戻り値: [json: JSON 文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] std::string learning_cycle_to_json(const LearningCycleReport& report);

} // namespace kadoka::tree_training
