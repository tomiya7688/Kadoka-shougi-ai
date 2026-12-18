#include "kadoka/sabaku/sabaku_otenba.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/training/checkpoint_store.hpp"
#include "kadoka/movegen.hpp"

#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::sabaku {

namespace {

// {
//   責務: [validate_config: 探索予算が実行可能な範囲にあるかを検査する],
//   処理: [1: 深さ・ノード数を確認する] [2: 時間上限が指定されていれば確認する],
//   引数: [config: 検査する設定],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [範囲外ならinvalid_argument]
// }
void validate_config(const SabakuOtenbaConfig& config) {
    if (config.max_depth < 1)
        throw std::invalid_argument("sabaku_otenba: max_depth must be 1 or more");
    if (config.node_limit < 1)
        throw std::invalid_argument("sabaku_otenba: node_limit must be 1 or more");
    if (config.time_limit_ms.has_value() && *config.time_limit_ms < 1)
        throw std::invalid_argument("sabaku_otenba: time_limit_ms must be 1 or more when set");
}

} // namespace

// {
//   責務: [stop_reason_name: 停止理由をtrace用の文字列へ変換する],
//   引数: [reason: 変換する停止理由],
//   戻り値: [固定の停止理由名],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string stop_reason_name(const StopReason reason) {
    switch (reason) {
    case StopReason::depth_completed:
        return "depth_completed";
    case StopReason::budget_exhausted:
        return "budget_exhausted";
    case StopReason::no_legal_move:
        return "no_legal_move";
    }
    return "no_legal_move";
}

// {
//   責務: [choose_move: 砂漠のおてんば姫の探索で局面の着手を選ぶ],
//   処理: [1: 設定を検査する] [2: KingSafetyEvaluatorでαβ反復深化探索する] [3: 停止理由とtraceを組み立てる],
//   引数: [position: 探索する局面（変更しない）] [config: 探索予算とseed],
//   戻り値: [着手・trace],
//   副作用: [なし],
//   エラー: [設定が範囲外ならinvalid_argument]
// }
SabakuOtenbaDecision choose_move(const shogi::Position& position, const SabakuOtenbaConfig& config) {
    validate_config(config);

    const kadoka::alpha_beta::KingSafetyEvaluator evaluator;
    const kadoka::alpha_beta::AlphaBetaSearch search(evaluator);

    kadoka::alpha_beta::SearchOptions options;
    options.max_depth = config.max_depth;
    options.node_limit = config.node_limit;
    options.time_limit_ms = config.time_limit_ms;

    const kadoka::alpha_beta::SearchResult result = search.search(position, options);

    SabakuOtenbaDecision decision;
    decision.move = result.best_move;
    decision.trace.depth_reached = result.depth_reached;
    decision.trace.nodes = result.nodes;
    decision.trace.score = result.score;
    decision.trace.seed = config.seed;

    // {
    //   処理: [1: 合法手が無ければno_legal_move] [2: 目標深さまで完了していればdepth_completed] [3: それ以外は予算切れ（move は空のことがある）]
    // }
    if (kadoka::shogi::generate_legal_moves(position).empty())
        decision.trace.stop_reason = StopReason::no_legal_move;
    else if (result.depth_reached >= config.max_depth)
        decision.trace.stop_reason = StopReason::depth_completed;
    else
        decision.trace.stop_reason = StopReason::budget_exhausted;

    return decision;
}

// {
//   責務: [build_manifest: 砂漠のおてんば姫の構成をKadoka Best manifest（raw層）にする],
//   処理: [1: 探索と評価の構成要素を登録する] [2: 探索予算を設定に書く] [3: config_hashを計算して検証する],
//   引数: [config: 記録する探索予算],
//   戻り値: [validate_manifestを通過したmanifest],
//   副作用: [なし],
//   エラー: [構成が検証を通らない場合はinvalid_argument]
// }
kadoka::best::KadokaBestManifest build_manifest(const SabakuOtenbaConfig& config) {
    validate_config(config);

    kadoka::best::KadokaBestManifest manifest;
    manifest.layer = kadoka::best::LayerType::raw;
    // 学習重みは無いので、modelには評価関数の識別子を置く（raw層はmodel参照が必須。学習後の重みへの差し替えは #304 の後続の区切り）
    manifest.model = kadoka::best::ArtifactReference{"king_safety_v1_1", kSabakuOtenbaVersion};
    manifest.package_version = std::string(kSabakuOtenbaName) + "-" + kSabakuOtenbaVersion;

    manifest.components.push_back(kadoka::best::ComponentReference{
        kadoka::best::ComponentRole::search, "alpha_beta_iterative_deepening", kSabakuOtenbaVersion});
    manifest.components.push_back(kadoka::best::ComponentReference{
        kadoka::best::ComponentRole::evaluation, "king_safety_v1_1", kSabakuOtenbaVersion});

    manifest.config["max_depth"] = std::to_string(config.max_depth);
    manifest.config["node_limit"] = std::to_string(config.node_limit);
    manifest.config["time_limit_ms"] = config.time_limit_ms.has_value() ? std::to_string(*config.time_limit_ms) : "none";

    kadoka::best::refresh_config_hash(manifest);

    const std::vector<std::string> problems = kadoka::best::validate_manifest(manifest);
    if (!problems.empty())
        throw std::invalid_argument("sabaku_otenba manifest: " + problems.front());
    return manifest;
}

// {
//   責務: [save_sabaku_checkpoint: 砂漠のおてんば姫の重みをlatest checkpointとして保存する（区切り2、#304）],
//   処理: [1: 探索予算からtraining_config_hashを求める] [2: CheckpointStateに重みとdataset_versionを入れる] [3: save_latestで保存する],
//   引数: [manager: 保存先のCheckpointManager] [config: 構成の設定（hashの元）] [weights: 重みのバイト列] [step: 学習step] [dataset_version: 学習データの版],
//   戻り値: [保存したcheckpointのpath],
//   副作用: [checkpointファイルとlatest pointerを書く],
//   エラー: [保存に失敗するとfilesystem_error、設定が範囲外ならinvalid_argument]
// }
std::filesystem::path save_sabaku_checkpoint(kadoka::training::CheckpointManager& manager,
                                             const SabakuOtenbaConfig& config,
                                             const std::vector<std::uint8_t>& weights, const std::uint64_t step,
                                             const std::string& dataset_version) {
    kadoka::training::CheckpointState state;
    state.step = step;
    state.weights = weights;
    state.training_config_hash = build_manifest(config).config_hash;
    state.dataset_version = dataset_version;
    return manager.save_latest(state);
}

// {
//   責務: [load_sabaku_weights: checkpointから重みを読み込み、構成hashと学習データの版が一致するか検査する（区切り2、#304）],
//   処理: [1: training_config_hashを求める] [2: load_checkpointで互換性を確かめて読む] [3: 重みを返す],
//   引数: [checkpoint: 読み込むcheckpointのpath] [config: 照合する構成の設定] [dataset_version: 照合する学習データの版],
//   戻り値: [重みのバイト列],
//   副作用: [ファイルを読む],
//   エラー: [形式不正・hash不一致・版不一致はruntime_error、設定が範囲外ならinvalid_argument]
// }
std::vector<std::uint8_t> load_sabaku_weights(const std::filesystem::path& checkpoint,
                                              const SabakuOtenbaConfig& config,
                                              const std::string& dataset_version) {
    kadoka::training::CheckpointCompatibility expected;
    expected.training_config_hash = build_manifest(config).config_hash;
    expected.dataset_version = dataset_version;
    return kadoka::training::load_checkpoint(checkpoint, expected).weights;
}

} // namespace kadoka::sabaku
