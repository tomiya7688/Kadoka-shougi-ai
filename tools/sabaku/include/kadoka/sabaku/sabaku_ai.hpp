#pragma once

#include "kadoka/best/manifest.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/training/checkpoint_manager.hpp"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::sabaku {

// {
//   責務: [SabakuBaseline: 砂漠のおてんば姫の baseline 構成（model・search・training・時間制御）を保持する]
//   フィールド: [package_version: 構成 package の版 / model_id・model_version: baseline model 参照 /
//   search・training・time_control: 設定値の map（string 値）]
//   補足: [初期値はすべて仮値（#304）。実測後に定義し直す]
// }
struct SabakuBaseline {
    std::string package_version;
    std::string model_id;
    std::string model_version;
    std::map<std::string, std::string> search;
    std::map<std::string, std::string> training;
    std::map<std::string, std::string> time_control;
};

// {
//   責務: [SabakuBenchmarkPlan: benchmark の相手集合・同一 compute 条件・比較指標を保持する]
//   フィールド: [opponents: 相手の種類名の一覧 / compute: 同一 compute 条件の設定 / metrics: 保持する指標名]
// }
struct SabakuBenchmarkPlan {
    std::vector<std::string> opponents;
    std::map<std::string, std::string> compute;
    std::vector<std::string> metrics;
};

// {
//   責務: [make_sabaku_baseline: 砂漠のおてんば姫の既定 baseline 構成を作る]
//   戻り値: [仮値を含む baseline 構成（#304）]
//   処理: [1: 6 要素（guided search・self-play・game-theoretic・population・uncertainty・distillation）の設定を並べる]
//   引数: [なし]
// }
[[nodiscard]] SabakuBaseline make_sabaku_baseline();

// {
//   責務: [build_sabaku_manifest: baseline から kadoka.best_manifest.v1 の公式 AI manifest を作る]
//   引数: [baseline: 構成の入力]
//   戻り値: [layer が full、config_hash 計算済みの manifest]
//   処理: [1: search・evaluation・orchestrator の component を置く 2: config を統合して hash を更新する 3: 検証する]
// }
[[nodiscard]] kadoka::best::KadokaBestManifest build_sabaku_manifest(const SabakuBaseline& baseline);

// {
//   責務: [build_sabaku_participant: manifest から AI Pool 登録用の個体を作る]
//   引数: [manifest: 検証済みの公式 AI manifest] [baseline: model 参照の入力]
//   戻り値: [ID 付きの個体（kind は experimental、#304 の承認待ち）]
//   処理: [1: model・設定 hash を写す 2: 個体 ID を計算する]
// }
[[nodiscard]] kadoka::best::Participant build_sabaku_participant(const kadoka::best::KadokaBestManifest& manifest,
                                                                 const SabakuBaseline& baseline);

// {
//   責務: [build_sabaku_benchmark: 砂漠のおてんば姫の benchmark 定義を作る]
//   戻り値: [旧世代・古典・random・specialist・他の公式 AI を相手にする計画]
//   処理: [1: 相手の種類を並べる 2: 同一 compute 条件と比較指標（matchup matrix 等）を設定する]
//   引数: [なし]
// }
[[nodiscard]] SabakuBenchmarkPlan build_sabaku_benchmark();

// {
//   責務: [validate_sabaku_benchmark: benchmark 定義が #304 の条件を満たすかを検査する]
//   引数: [plan: 検査する計画]
//   戻り値: [問題がなければ空、それ以外は人間向けエラー一覧]
//   処理: [1: 必須の相手種類がすべてあるか見る 2: 同一 compute 条件の必須 key を見る 3: matchup matrix と exploitability 系指標を見る]
// }
[[nodiscard]] std::vector<std::string> validate_sabaku_benchmark(const SabakuBenchmarkPlan& plan);

// {
//   責務: [register_sabaku_participant: 検証済みの個体を AI Pool の Registry へ登録する]
//   引数: [registry: 登録先] [baseline: 構成の入力]
//   戻り値: [登録した個体の ID]
//   処理: [1: manifest を作り検証する 2: 個体を作り検証して登録する]
// }
kadoka::best::ParticipantId register_sabaku_participant(kadoka::best::ParticipantRegistry& registry,
                                                        const SabakuBaseline& baseline);

// {
//   責務: [SabakuCheckpointResult: 1回の checkpoint 保存の結果を保持する]
//   フィールド: [latest: 保存した latest checkpoint / periodic: 保存した periodic checkpoint（未保存なら空） /
//   best_updated: best を更新したかどうか]
// }
struct SabakuCheckpointResult {
    std::filesystem::path latest;
    std::optional<std::filesystem::path> periodic;
    bool best_updated = false;
};

// {
//   責務: [save_sabaku_checkpoint: 学習状態を manifest の config_hash に紐づけて checkpoint pipeline へ保存する]
//   引数: [manager: 保存先の CheckpointManager] [state: 学習状態（training_config_hash が manifest と一致すること）]
//   [manifest: 検証済みの公式 AI manifest] [save_periodic: true なら periodic も保存する]
//   [metric_name: best 判定に使う指標名（空なら best 判定をしない）] [metric_value: 指標値]
//   [lower_is_better: 指標の改善方向]
//   戻り値: [保存した path と best 更新の有無]
//   処理: [1: hash の一致を検査する 2: latest を保存する 3: 指定時に periodic と best を更新する]
//   エラー: [hash が一致しない場合は invalid_argument、保存失敗は CheckpointManager の例外]
// }
[[nodiscard]] SabakuCheckpointResult save_sabaku_checkpoint(kadoka::training::CheckpointManager& manager,
                                                            const kadoka::training::CheckpointState& state,
                                                            const kadoka::best::KadokaBestManifest& manifest,
                                                            bool save_periodic, const std::string& metric_name,
                                                            double metric_value, bool lower_is_better);

} // namespace kadoka::sabaku
