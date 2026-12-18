#include "kadoka/sabaku/sabaku_ai.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::sabaku {

namespace {

// {
//   責務: [join_errors: 検査の失敗一覧を1つの例外メッセージにする]
//   引数: [prefix: 先頭の説明] [errors: 失敗一覧]
//   戻り値: [改行区切りの文字列]
//   処理: [1: 先頭と各失敗を改行で連結する]
// }
std::string join_errors(const std::string& prefix, const std::vector<std::string>& errors) {
    std::string message = prefix;
    for (const auto& error : errors) {
        message += "\n  - " + error;
    }
    return message;
}

// {
//   責務: [add_prefixed: 設定 map の key に接頭辞を付けて統合先へ写す]
//   引数: [target: 統合先] [prefix: 接頭辞] [source: 写す設定]
//   戻り値: [なし]
//   処理: [1: 各 key を prefix + key として登録する]
// }
void add_prefixed(std::map<std::string, std::string>& target, const std::string& prefix,
                  const std::map<std::string, std::string>& source) {
    for (const auto& [key, value] : source) {
        target[prefix + key] = value;
    }
}

} // namespace

// {
//   責務: [make_sabaku_baseline: 砂漠のおてんば姫の既定 baseline 構成を作る]
//   戻り値: [仮値を含む baseline 構成（#304）]
//   処理: [1: 6 要素の設定を並べる 2: 値はすべて #304 の実測前の仮値として扱う]
//   引数: [なし]
// }
SabakuBaseline make_sabaku_baseline() {
    SabakuBaseline baseline;
    baseline.package_version = "1.0.0"; // #304 仮値: 初版の版番号
    baseline.model_id = "sabaku.baseline";
    baseline.model_version = "0.1.0"; // #304 仮値: 初期 model の版
    baseline.search = {
        {"guided_search", "true"},       // #304 完了条件 baseline: guided search の有効化
        {"information_set", "public"},   // #304 実装着手仕様 v2: 完全情報将棋では公開状態を使う
        {"search_budget_nodes", "2000"}, // #304 仮値: 探索ノード数（実測後に定義）
        {"history_aware", "true"},       // #217: 履歴付き SearchRequest を使う
    };
    baseline.training = {
        {"self_play", "true"},                    // #304 完了条件 baseline: 自己対局の有効化
        {"self_play_games_per_iteration", "256"}, // #304 仮値: 1 反復の自己対局数
        {"quota_self_play", "0.5"},               // #304 仮値: 自己対局の割合（別 quota）
        {"quota_old_generation", "0.2"},          // #304 仮値: 旧世代との対局の割合（別 quota）
        {"quota_heterogeneous", "0.3"},           // #304 仮値: 異種 AI との対局の割合（別 quota）
        {"distillation", "false"},                // #304 仮値: A/B で採否を決めるまで無効
        {"uncertainty_head", "false"},            // #304 仮値: A/B で採否を決めるまで無効
    };
    baseline.time_control = {
        {"byoyomi_ms", "1000"}, // #304 仮値: 持ち時間の基準（benchmark の同一 compute 条件）
    };
    return baseline;
}

// {
//   責務: [build_sabaku_manifest: baseline から kadoka.best_manifest.v1 の公式 AI manifest を作る]
//   引数: [baseline: 構成の入力]
//   戻り値: [layer が full、config_hash 計算済みの manifest]
//   処理: [1: component を3件置く 2: 設定を接頭辞付きで統合する 3: hash を更新し検証する]
// }
kadoka::best::KadokaBestManifest build_sabaku_manifest(const SabakuBaseline& baseline) {
    kadoka::best::KadokaBestManifest manifest;
    manifest.layer = kadoka::best::LayerType::full;
    manifest.package_version = baseline.package_version;
    manifest.model = kadoka::best::ArtifactReference{baseline.model_id, baseline.model_version};
    manifest.components = {
        {kadoka::best::ComponentRole::search, "sabaku.guided_search", "1.0.0"},      // #304 仮値: 探索部品の版
        {kadoka::best::ComponentRole::evaluation, "kadoka.eval", "1.2.0"},           // 既存の評価部品
        {kadoka::best::ComponentRole::orchestrator, "sabaku.orchestrator", "1.0.0"}, // #304 仮値: 構成部品の版
    };
    add_prefixed(manifest.config, "search.", baseline.search);
    add_prefixed(manifest.config, "training.", baseline.training);
    add_prefixed(manifest.config, "time_control.", baseline.time_control);
    manifest.config["deterministic"] = "true"; // #304 仮値: 同じ seed で同じ結果を得る
    manifest.config["seed"] = "17";            // #304 仮値: 再現用の seed
    kadoka::best::refresh_config_hash(manifest);
    const auto errors = kadoka::best::validate_manifest(manifest);
    if (!errors.empty()) {
        throw std::invalid_argument(join_errors("sabaku manifest is invalid", errors));
    }
    return manifest;
}

// {
//   責務: [build_sabaku_participant: manifest から AI Pool 登録用の個体を作る]
//   引数: [manifest: 検証済みの公式 AI manifest] [baseline: model 参照の入力]
//   戻り値: [ID 付きの個体（kind は experimental、#304 の承認待ち）]
//   処理: [1: model と設定 hash を写す 2: 個体 ID を計算する]
// }
kadoka::best::Participant build_sabaku_participant(const kadoka::best::KadokaBestManifest& manifest,
                                                   const SabakuBaseline& baseline) {
    kadoka::best::Participant participant;
    // 種別は承認待ち（#304）。公式 AI 用の種別が無いため、既定の安全側として experimental にする。
    participant.kind = kadoka::best::ParticipantKind::experimental;
    participant.family = "kadoka-official";
    participant.layer = manifest.layer;
    participant.model_id = baseline.model_id;
    participant.model_version = baseline.model_version;
    participant.search_config_hash = kadoka::best::compute_config_hash(baseline.search);
    participant.orchestrator_config_hash = manifest.config_hash;
    participant.time_control_config_hash = kadoka::best::compute_config_hash(baseline.time_control);
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

// {
//   責務: [build_sabaku_benchmark: 砂漠のおてんば姫の benchmark 定義を作る]
//   戻り値: [旧世代・古典・random・specialist・他の公式 AI を相手にする計画]
//   処理: [1: 相手の種類を並べる 2: 同一 compute 条件と比較指標を設定する]
//   引数: [なし]
// }
SabakuBenchmarkPlan build_sabaku_benchmark() {
    SabakuBenchmarkPlan plan;
    plan.opponents = {"old_generation", "classical", "random", "specialist", "other_official_ai"};
    plan.compute = {
        {"same_compute", "true"},       // #304 完了条件: 同一 compute 条件で比較する
        {"time_control", "byoyomi_ms"}, // #304 仮値: 比較の持ち時間は baseline の time_control に合わせる
    };
    // elo: 順位, matchup_matrix: 相手ごとの成績, robustness: 最悪相手層の成績,
    // approx_best_response_score: 近似 best response による測定（厳密な exploitability とは呼ばない、#304）
    plan.metrics = {"elo", "matchup_matrix", "robustness", "approx_best_response_score"};
    return plan;
}

// {
//   責務: [validate_sabaku_benchmark: benchmark 定義が #304 の条件を満たすかを検査する]
//   引数: [plan: 検査する計画]
//   戻り値: [問題がなければ空、それ以外は人間向けエラー一覧]
//   処理: [1: 必須の相手種類を見る 2: 同一 compute 条件を見る 3: 必須指標を見る]
// }
std::vector<std::string> validate_sabaku_benchmark(const SabakuBenchmarkPlan& plan) {
    std::vector<std::string> errors;
    const std::vector<std::string> required_opponents = {"old_generation", "classical", "random", "specialist",
                                                         "other_official_ai"};
    for (const auto& opponent : required_opponents) {
        if (std::find(plan.opponents.begin(), plan.opponents.end(), opponent) == plan.opponents.end()) {
            errors.push_back("opponent is missing: " + opponent);
        }
    }
    const auto compute = plan.compute.find("same_compute");
    if (compute == plan.compute.end() || compute->second != "true") {
        errors.emplace_back("same_compute must be true");
    }
    const std::vector<std::string> required_metrics = {"elo", "matchup_matrix", "robustness",
                                                       "approx_best_response_score"};
    for (const auto& metric : required_metrics) {
        if (std::find(plan.metrics.begin(), plan.metrics.end(), metric) == plan.metrics.end()) {
            errors.push_back("metric is missing: " + metric);
        }
    }
    return errors;
}

// {
//   責務: [register_sabaku_participant: 検証済みの個体を AI Pool の Registry へ登録する]
//   引数: [registry: 登録先] [baseline: 構成の入力]
//   戻り値: [登録した個体の ID]
//   処理: [1: manifest を作り検証する 2: 個体を作り検証して登録する]
// }
kadoka::best::ParticipantId register_sabaku_participant(kadoka::best::ParticipantRegistry& registry,
                                                        const SabakuBaseline& baseline) {
    const auto manifest = build_sabaku_manifest(baseline);
    auto participant = build_sabaku_participant(manifest, baseline);
    const auto errors = kadoka::best::validate_participant(participant);
    if (!errors.empty()) {
        throw std::invalid_argument(join_errors("sabaku participant is invalid", errors));
    }
    const auto id = participant.id;
    registry.register_participant(std::move(participant));
    return id;
}

// {
//   責務: [save_sabaku_checkpoint: 学習状態を manifest の config_hash に紐づけて checkpoint pipeline へ保存する]
//   引数: [manager: 保存先の CheckpointManager] [state: 学習状態] [manifest: 検証済みの公式 AI manifest]
//   [save_periodic: true なら periodic も保存する] [metric_name: best 判定の指標名] [metric_value: 指標値]
//   [lower_is_better: 指標の改善方向]
//   戻り値: [保存した path と best 更新の有無]
//   処理: [1: hash の一致を検査する 2: latest を保存する 3: 指定時に periodic と best を更新する]
// }
SabakuCheckpointResult save_sabaku_checkpoint(kadoka::training::CheckpointManager& manager,
                                              const kadoka::training::CheckpointState& state,
                                              const kadoka::best::KadokaBestManifest& manifest, bool save_periodic,
                                              const std::string& metric_name, double metric_value,
                                              bool lower_is_better) {
    if (state.training_config_hash != manifest.config_hash) {
        throw std::invalid_argument("checkpoint training_config_hash must match the sabaku manifest config_hash");
    }
    SabakuCheckpointResult result;
    result.latest = manager.save_latest(state);
    if (save_periodic) {
        result.periodic = manager.save_periodic(state);
    }
    if (!metric_name.empty()) {
        result.best_updated = manager.consider_best(state, metric_name, metric_value, lower_is_better);
    }
    return result;
}

} // namespace kadoka::sabaku
