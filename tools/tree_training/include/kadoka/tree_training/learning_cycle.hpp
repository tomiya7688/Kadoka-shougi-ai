#pragma once

// {
//   責務: [願いの大樹の学習サイクルを提供する。自己対局を契機（終局ごと・N局ごと）で取り込み、学習前後を同条件で比べ、悪化した更新を採用しない。時間上限と記録を持つ],
//   依存: [kadoka_shogi_tree_training の TreeTrainingBaseModel・自己対局・同条件比較・配布形式の識別子]
// }

#include "kadoka/tree_training/tree_search_compare.hpp"
#include "kadoka/tree_training/tree_training_base.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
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

// {
//   責務: [TrainingDataSource: 学習に使う棋譜の元を表す（D-57）],
//   処理: [1: LeagueAll はリーグ全体の棋譜] [2: OwnGames は自分の対局だけ] [3: Auto は規則で LeagueAll か OwnGames を選ぶ（自分の対局の累計が閾値未満でリーグの棋譜があれば LeagueAll、そうでなければ OwnGames）] [4: LeagueRandomMix は自分の対局に、リーグの棋譜から seed で無作為に取った一部を混ぜる]
// }
enum class TrainingDataSource : std::uint8_t {
    LeagueAll,
    OwnGames,
    Auto,
    LeagueRandomMix,
};

// {
//   責務: [training_data_source_name: 学習データの元の名前（league_all・own_games・auto・league_random_mix）を返す],
//   引数: [source: 元], 戻り値: [name: 固定の名前]
// }
[[nodiscard]] const char* training_data_source_name(TrainingDataSource source) noexcept;

// {
//   責務: [parse_training_data_source: 名前から学習データの元を得る],
//   引数: [name: 名前], 戻り値: [source: 元。未知の名前なら nullopt]
// }
[[nodiscard]] std::optional<TrainingDataSource> parse_training_data_source(const std::string& name);

// {
//   責務: [kDefaultLearnEveryNGames: ネガイの N（何局ごとに学習するか）の既定値],
//   補足: [仮の値（#197）。木への取り込みは軽く、同条件比較は1回に組の数×2局かかるため、比較の費用に見合う局数をまとめる]
// }
inline constexpr std::uint32_t kDefaultLearnEveryNGames = 8; // 仮の値: #197

// {
//   責務: [kDefaultMixRatio・kDefaultAutoOwnGamesThreshold: league_random_mix で混ぜる割合と、auto が自分の対局だけへ切り替える局数の既定値],
//   補足: [どちらも仮の値（#197）]
// }
inline constexpr double kDefaultMixRatio = 0.5;                    // 仮の値: #197
inline constexpr std::uint32_t kDefaultAutoOwnGamesThreshold = 32; // 仮の値: #197

// {
//   責務: [LeagueLoopPlan: 学習▶対局▶再学習のループの条件を保持する],
//   フィールド: [rounds: ラウンド数] [self_play: 1ラウンドの自己対局の条件（seed はラウンドごとに加算される）] [side: 自己対局と比較に使う探索方式と重み] [compare: 学習後と学習前の同条件比較の条件] [min_score_rate: 採用に必要な得点率の下限（これを超えた時だけ採用）] [learn_every_n_games: N。ラウンドの対局の N 局ごとに学習と判定を行う（0 ならラウンド単位。ラウンドの局数以下）] [data_source: 学習データの元] [mix_ratio: league_random_mix で混ぜる、自分の対局に対するリーグの棋譜の割合] [auto_own_games_threshold: auto が自分の対局だけへ切り替える、自分の対局の累計局数] [league_pool: リーグの棋譜（他の参加者の対局を含む。空なら league_all・league_random_mix は自分の対局だけになり、その旨を記録する）]
// }
struct LeagueLoopPlan {
    std::uint32_t rounds{0};
    TreeSelfPlayConfig self_play{};
    CompareSide side{};
    ComparePlan compare{};
    double min_score_rate{kDefaultMinScoreRate};
    std::uint32_t learn_every_n_games{0};
    TrainingDataSource data_source{TrainingDataSource::OwnGames};
    double mix_ratio{kDefaultMixRatio};
    std::uint32_t auto_own_games_threshold{kDefaultAutoOwnGamesThreshold};
    std::vector<GameRecord> league_pool{};
};

// {
//   責務: [LeagueRound: 1ラウンドの記録（棋譜の勝敗と終局理由の内訳・学習の結果・同条件比較・採用）を保持する],
//   フィールド: [round: ラウンド番号（0始まり）] [champion_before・champion_after: ラウンドの前後の木の識別子] [games・black_wins・white_wins・draws: 自己対局の勝敗] [end_reasons: 終局理由ごとの局数（名前と局数の組）] [learned_games: 木に取り込めた局数] [comparison: 候補を第1側、採用中の木を第2側とした比較（N 局ごとの学習では、ラウンド内の全イベントの合計）] [accepted: ラウンド内で1回でも採用したら真] [learn_every_n_games: 実際に使った N] [data_source: 要求された学習データの元] [effective_sources: 実際に使った元（イベントごとの一意な名前。リーグの棋譜が空の時は own_games:league_pool_empty に落ち、理由を残す（#323））] [learn_events: 学習と判定を行った回数] [accepted_events: 採用した回数]
// }
struct LeagueRound {
    std::uint32_t round{0};
    std::string champion_before{};
    std::string champion_after{};
    std::uint64_t games{0};
    std::uint64_t black_wins{0};
    std::uint64_t white_wins{0};
    std::uint64_t draws{0};
    std::vector<std::pair<std::string, std::uint64_t>> end_reasons{};
    std::uint64_t learned_games{0};
    ComparisonResult comparison{};
    bool accepted{false};
    std::uint32_t learn_every_n_games{0};
    std::string data_source{};
    std::vector<std::string> effective_sources{};
    std::uint32_t learn_events{0};
    std::uint32_t accepted_events{0};
};

// {
//   責務: [LeagueLoopOutcome: ループの結果（最終の木とラウンドごとの記録）を保持する],
//   フィールド: [champion: 最終の採用中の木] [rounds: 確定したラウンドの記録] [stopped: 停止の要求で途中で止まったら真]
// }
struct LeagueLoopOutcome {
    TreeTrainingBaseModel champion{};
    std::vector<LeagueRound> rounds{};
    bool stopped{false};
};

// {
//   責務: [LeagueLoopControl: ループを GUI などの外部から操作・観察するための口を保持する],
//   フィールド: [stop: 非 null で真になったら、現在の対局を打ち切り、そのラウンドは学習せずにループを止める（所有しない）] [on_round_start: ラウンド開始時に呼ぶ（ラウンド番号）] [on_round: ラウンドの記録が確定するたびに呼ぶ]
// }
struct LeagueLoopControl {
    const std::atomic<bool>* stop{nullptr};
    std::function<void(std::uint32_t)> on_round_start{};
    std::function<void(const LeagueRound&)> on_round{};
};

// {
//   責務: [run_league_loop: 学習▶対局▶再学習のループを回す。各ラウンドで、採用中の木が自分自身と対局して棋譜を作り、候補の木へ学習し、採用中の木と同条件で比べ、改善した時だけ採用する],
//   処理: [1: 計画を検証する] [2: 採用中の木で自己対局を生成する（再対局は、前のラウンドで採用された木で行う）] [3: 採用中の木の複製へ棋譜を取り込む] [4: 候補と採用中の木を同条件比較する] [5: 得点率が下限を超えたら採用する] [6: 勝敗・終局理由・比較・採用を記録して次のラウンドへ進む],
//   引数: [initial: 初期の木（空でもよい。初期データが要る場合は呼び出し側が軽量リーグの棋譜を先に取り込む）] [plan: ループの条件] [control: GUI などからの停止要求と進捗通知（null なら無し）],
//   戻り値: [outcome: 最終の木と記録],
//   副作用: [なし（引数の木は変えない）],
//   エラー: [ラウンド数0・自己対局の条件が不正・非有限の下限は invalid_argument]
//   補足: [強さの実測は、リーグが稼働してから行う（#197）。ここでは循環の構造と記録を確かめる]
// }
[[nodiscard]] LeagueLoopOutcome run_league_loop(const TreeTrainingBaseModel& initial, const LeagueLoopPlan& plan,
                                                const LeagueLoopControl* control = nullptr);

// {
//   責務: [league_loop_to_json: ループの記録を JSON 文字列にする],
//   引数: [outcome: ループの結果],
//   戻り値: [json: JSON 文字列（ラウンドごとの勝敗・終局理由・比較・採用）]
// }
[[nodiscard]] std::string league_loop_to_json(const LeagueLoopOutcome& outcome);

} // namespace kadoka::tree_training
