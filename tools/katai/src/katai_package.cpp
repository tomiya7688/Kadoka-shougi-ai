#include "kadoka/katai/katai_package.hpp"

#include "kadoka/ai_package/manifest_permissions.hpp"

namespace kadoka::katai {

// {
//   責務: [build_katai_participant: league 個体を作る],
//   処理: [1: 各設定 hash を入れる] [2: ID を付ける],
//   引数: [config: 設定] [package_version: 版],
//   戻り値: [participant: 個体],
//   エラー: [不正な入力は std::invalid_argument]
// }
best::Participant build_katai_participant(const FullEngineConfig& config, const std::string& package_version) {
    const best::KadokaBestManifest manifest = build_full_engine_manifest(config, package_version);
    const auto map = to_config_map(config);

    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = "katai_yatsu";
    participant.layer = best::LayerType::full;
    participant.model_id = "kadoka.shogi.katai_yatsu";
    participant.model_version = package_version;
    participant.search_config_hash =
        best::compute_config_hash({{"risk_strategy", map.at("risk_strategy")}, {"cvar_alpha", map.at("cvar_alpha")}});
    participant.orchestrator_config_hash = manifest.config_hash;
    // 持ち時間は秒読み1秒を基準にする。league の条件が決まるまでの仮値（#200）。
    participant.time_control_config_hash = best::compute_config_hash({{"mode", "byoyomi"}, {"byoyomi_ms", "1000"}});
    participant.id = best::participant_id(participant);
    return participant;
}

// {
//   責務: [build_katai_package: AI Package のファイルを作る],
//   処理: [1: manifest を直列化する] [2: 権限なし・資源の宣言を作る] [3: metadata と個体登録を作る],
//   引数: [config: 設定] [package_version: 版],
//   戻り値: [files: ファイル名と内容],
//   エラー: [不正な入力は std::invalid_argument]
// }
std::map<std::string, std::string> build_katai_package(const FullEngineConfig& config,
                                                       const std::string& package_version) {
    namespace package = shogi::ai_package;

    best::ParticipantRegistry registry;
    registry.register_participant(build_katai_participant(config, package_version));

    package::ManifestPermissions permissions;
    permissions.resources = {
        {package::ResourceKind::cpu_cores, 1, "", "1手の応手探索を単一スレッドで行う"},
        {package::ResourceKind::ram_mb, 256, "", "局面と合法手の一覧を保持する上限の仮値（#200）"},
    };

    // 値は検査済みの版と固定の ASCII・日本語だけなので、そのまま埋め込む。
    const std::string metadata = "{\n"
                                 "  \"format\": \"kadoka.ai_metadata.v1\",\n"
                                 "  \"model_id\": \"kadoka.shogi.katai_yatsu\",\n"
                                 "  \"model_name\": \"かたいやつ\",\n"
                                 "  \"model_version\": \"" +
                                 package_version +
                                 "\",\n"
                                 "  \"architecture\": \"bad_move_filter_reply_search\",\n"
                                 "  \"game\": \"shogi\",\n"
                                 "  \"variant\": \"character\",\n"
                                 "  \"runtime_requirements\": {\"runtime\": \"kadoka_usi_engine\", "
                                 "\"arguments\": [\"--ai\", \"katai\"], \"gpu_required\": false},\n"
                                 "  \"determinism\": {\"seed_supported\": false, \"mode\": \"deterministic\"},\n"
                                 "  \"distribution\": {\"kind\": \"bundled\"},\n"
                                 "  \"license\": {\"technical\": \"official/LICENSE.md\", "
                                 "\"character\": \"CHARACTER_LICENSE.md\"}\n"
                                 "}\n";

    return {
        {"ai_metadata.json", metadata},
        {"manifest.json", best::serialize_manifest(build_full_engine_manifest(config, package_version)) + "\n"},
        {"participants.tsv", best::serialize_registry(registry)},
        {"permissions.json", package::serialize_manifest_permissions(permissions) + "\n"},
    };
}

} // namespace kadoka::katai
