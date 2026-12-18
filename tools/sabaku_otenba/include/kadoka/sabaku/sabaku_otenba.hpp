#pragma once

// {
//   責務: [砂漠のおてんば姫（#304）の完了条件1として、manifestと最小の実行可能AIの境界を提供する],
//   依存: [kadoka_shogi_core（局面と合法手）] [kadoka_shogi_alpha_beta（反復深化αβ探索・玉安全度評価）] [kadoka_shogi_best_manifest（構成manifest）],
//   補足: [学習・自己対局・checkpoint・benchmark・継続改善loopは後続の区切り。依存: 共通部分（時間切れ、駒損と玉の安全度）は本区切りの範囲外]
// }

#include "kadoka/best/manifest.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/training/checkpoint_manager.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::sabaku {

// 砂漠のおてんば姫の固定名（manifestの package_version と components の識別子に使う）。
inline constexpr const char* kSabakuOtenbaName = "sabaku_otenba";
inline constexpr const char* kSabakuOtenbaVersion = "v1";

// {
//   責務: [SabakuOtenbaConfig: 砂漠のおてんば姫の探索予算と乱数seedを保持する],
//   フィールド: [max_depth: 反復深化の最大深さ（1以上、既定3）] [node_limit: 探索ノード数の上限（1以上、既定1000000）]
//   [time_limit_ms: 時間上限（ミリ秒、1以上。空なら時間制限なし。既定は空）] [seed: 記録用の乱数seed（既定0）。探索は決定的なため結果に影響しない]
// }
struct SabakuOtenbaConfig {
    int max_depth = 3;
    std::int64_t node_limit = 1000000;
    std::optional<std::int64_t> time_limit_ms{};
    std::uint64_t seed = 0;
};

// {
//   責務: [StopReason: 着手を決めた理由を識別する]
//   処理: [1: 合法手が無ければno_legal_move] [2: 目標深さまで完了すればdepth_completed] [3: それ以外は予算切れでbudget_exhausted]
// }
enum class StopReason { depth_completed, budget_exhausted, no_legal_move };

// {
//   責務: [SabakuOtenbaTrace: 着手の固有traceを保持する]
//   フィールド: [depth_reached: 完了した最大深さ] [nodes: 探索ノード数] [score: 最善手の評価値（手番側視点）] [seed: 使った乱数seed] [stop_reason: 停止理由]
// }
struct SabakuOtenbaTrace {
    int depth_reached = 0;
    std::uint64_t nodes = 0;
    int score = 0;
    std::uint64_t seed = 0;
    StopReason stop_reason = StopReason::no_legal_move;
};

// {
//   責務: [SabakuOtenbaDecision: 着手・停止理由・traceをまとめた結果を保持する]
//   フィールド: [move: 選んだ手（合法手が無ければ空）] [trace: 固有trace]
// }
struct SabakuOtenbaDecision {
    std::optional<shogi::Move> move{};
    SabakuOtenbaTrace trace{};
};

// {
//   責務: [stop_reason_name: 停止理由をtrace用の文字列へ変換する]
//   引数: [reason: 変換する停止理由]
//   戻り値: [depth_completed / budget_exhausted / no_legal_move のいずれか]
//   処理: [1: 各enum値を固定名へ対応付ける]
// }
[[nodiscard]] std::string stop_reason_name(StopReason reason);

// {
//   責務: [choose_move: 砂漠のおてんば姫の探索で局面の着手を選ぶ（最小の実行可能AI）]
//   処理: [1: 設定を検査する] [2: KingSafetyEvaluatorでαβ反復深化探索する] [3: 停止理由とtraceを組み立てる]
//   引数: [position: 探索する局面（変更しない）] [config: 探索予算とseed]
//   戻り値: [着手・trace。合法手が無ければmoveは空でno_legal_move。予算切れで深さ1が完了しなければmoveは空でbudget_exhausted]
//   副作用: [なし]
//   エラー: [max_depth・node_limit・time_limit_msが1未満ならinvalid_argument]
// }
[[nodiscard]] SabakuOtenbaDecision choose_move(const shogi::Position& position, const SabakuOtenbaConfig& config);

// {
//   責務: [build_manifest: 砂漠のおてんば姫の構成をKadoka Best manifest（raw層）にする]
//   処理: [1: 探索と評価の構成要素を登録する] [2: 探索予算を設定に書く] [3: config_hashを計算して検証する]
//   引数: [config: 記録する探索予算]
//   戻り値: [validate_manifestを通過したmanifest]
//   副作用: [なし]
//   エラー: [構成が検証を通らない場合はinvalid_argument]
// }
[[nodiscard]] kadoka::best::KadokaBestManifest build_manifest(const SabakuOtenbaConfig& config);

// {
//   責務: [save_sabaku_checkpoint: 砂漠のおてんば姫の重みをlatest checkpointとして保存する（区切り2、#304）],
//   処理: [1: 探索予算からtraining_config_hashを求める] [2: CheckpointStateに重みとdataset_versionを入れる] [3: save_latestで保存する],
//   引数: [manager: 保存先のCheckpointManager] [config: 構成の設定（hashの元）] [weights: 重みのバイト列] [step: 学習step] [dataset_version: 学習データの版],
//   戻り値: [保存したcheckpointのpath],
//   副作用: [checkpointファイルとlatest pointerを書く],
//   エラー: [保存に失敗するとfilesystem_error、設定が範囲外ならinvalid_argument]
// }
[[nodiscard]] std::filesystem::path save_sabaku_checkpoint(kadoka::training::CheckpointManager& manager,
                                                           const SabakuOtenbaConfig& config,
                                                           const std::vector<std::uint8_t>& weights, std::uint64_t step,
                                                           const std::string& dataset_version);

// {
//   責務: [load_sabaku_weights: checkpointから重みを読み込み、構成hashと学習データの版が一致するか検査する（区切り2、#304）],
//   処理: [1: training_config_hashを求める] [2: load_checkpointで互換性を確かめて読む] [3: 重みを返す],
//   引数: [checkpoint: 読み込むcheckpointのpath] [config: 照合する構成の設定] [dataset_version: 照合する学習データの版],
//   戻り値: [重みのバイト列],
//   副作用: [ファイルを読む],
//   エラー: [形式不正・hash不一致・版不一致はruntime_error、設定が範囲外ならinvalid_argument]
// }
[[nodiscard]] std::vector<std::uint8_t> load_sabaku_weights(const std::filesystem::path& checkpoint,
                                                            const SabakuOtenbaConfig& config,
                                                            const std::string& dataset_version);

// {
//   責務: [build_participant: 砂漠のおてんば姫をAI Pool（ParticipantRegistry）の個体にする（区切り3、#304）],
//   処理: [1: 構成manifestからfamilyとmodelを取る] [2: 探索・orchestrator・時間制御のconfig hashを作る] [3: validate_participantで検査する],
//   引数: [config: 登録する探索予算],
//   戻り値: [検証を通った個体],
//   副作用: [なし],
//   エラー: [個体が検証を通らない場合はinvalid_argument]
// }
[[nodiscard]] kadoka::best::Participant build_participant(const SabakuOtenbaConfig& config);

// {
//   責務: [register_sabaku_otenba: 砂漠のおてんば姫の個体をAI Poolに登録する（区切り3、#304）],
//   処理: [1: build_participantで個体を作る] [2: registryへ登録する],
//   引数: [registry: 登録先のParticipantRegistry] [config: 登録する探索予算],
//   戻り値: [登録した個体のID],
//   副作用: [registryに個体を追加する],
//   エラー: [個体が不正ならinvalid_argument]
// }
kadoka::best::ParticipantId register_sabaku_otenba(kadoka::best::ParticipantRegistry& registry,
                                                   const SabakuOtenbaConfig& config);

// {
//   責務: [BenchmarkConfig: 固定条件の対局ベンチマークの条件を保持する（区切り4、#304）],
//   フィールド: [games: 対局数（1以上、先後を交互に入れる）] [max_plies: 手数の上限（1以上、超えたら引き分け）]
//   [sabaku: 砂漠のおてんば姫の探索予算] [baseline_depth: 比較相手（駒の価値のみの評価、MaterialEvaluator）の探索深さ（1以上）]
//   補足: [時間制限は使わない（固定条件）。リーグの時間切れ処理は依存: リーグ対局の時間切れ（番号未確認）]
// }
struct BenchmarkConfig {
    int games = 2;
    int max_plies = 200;
    SabakuOtenbaConfig sabaku{};
    int baseline_depth = 3;
};

// {
//   責務: [BenchmarkResult: 固定条件の対局結果を保持する（区切り4、#304）],
//   フィールド: [games: 対局数] [sabaku_wins・baseline_wins・draws: 勝敗数] [score: 砂漠のおてんば姫の得点率（勝1・引分0.5・負0）]
//   [game_records: 対局ごとの記録文字列（手数と結果）]
// }
struct BenchmarkResult {
    int games = 0;
    int sabaku_wins = 0;
    int baseline_wins = 0;
    int draws = 0;
    double score = 0.0;
    std::vector<std::string> game_records{};
};

// {
//   責務: [run_fixed_benchmark: 砂漠のおてんば姫と比較相手を固定条件で対局させ結果を集計する（区切り4、#304）],
//   処理: [1: 条件を検査する] [2: 各対局で先後を交互にし、合法手が無くなるまで両者に手を選ばせる] [3: 手数上限は引き分け] [4: 勝敗と得点率を集計する],
//   引数: [config: 対局条件],
//   戻り値: [集計結果],
//   副作用: [なし],
//   エラー: [条件が範囲外・探索が着手を返さない場合はinvalid_argumentまたはruntime_error]
// }
[[nodiscard]] BenchmarkResult run_fixed_benchmark(const BenchmarkConfig& config);

} // namespace kadoka::sabaku
