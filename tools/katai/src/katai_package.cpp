#include "kadoka/katai/katai_package.hpp"

#include "kadoka/best/manifest.hpp"

#include <map>
#include <string>

namespace kadoka::katai {

namespace {

// {
//   責務: [config_map: 設定を config hash の入力にする固定の対応表を作る],
//   処理: [1: 値を文字列にして名前と組にする] [2: 順序は map の順（キー順）で固定される],
//   引数: [config: かたいやつの設定] [evaluator_name: 評価器の名前],
//   戻り値: [entries: 名前と値の対応表],
//   副作用: [なし],
//   エラー: [なし]
// }
std::map<std::string, std::string> config_map(const KataiConfig& config, const std::string& evaluator_name) {
    return {
        {"evaluator", evaluator_name},
        {"risk_mode", risk_mode_name(config.risk_mode)},
        {"cvar_alpha", std::to_string(config.cvar_alpha)},
        {"unsafe_threshold", std::to_string(config.unsafe_threshold)},
        {"weight_badness", std::to_string(config.weight_badness)},
        {"weight_risk", std::to_string(config.weight_risk)},
        {"weight_collapse", std::to_string(config.weight_collapse)},
        {"weight_search", std::to_string(config.weight_search)},
        {"pipeline", "legal>bad_move>risk_search>fusion>safest_or_least_bad"},
    };
}

} // namespace

std::string katai_manifest_json(const KataiConfig& config, const std::string& evaluator_name) {
    // キーの順序を固定して、同じ設定なら同じ文字列になるようにする。
    std::string json = "{\n";
    json += "  \"id\": \"katai\",\n";
    json += "  \"display_name\": \"かたいやつ\",\n";
    json += "  \"author\": \"Tomiya\",\n";
    json += "  \"kind\": \"deterministic\",\n";
    json += "  \"pipeline\": [\"legal\", \"bad_move\", \"risk_search\", \"fusion\", \"safest_or_least_bad\"],\n";
    json += "  \"evaluator\": \"" + evaluator_name + "\",\n";
    json += "  \"risk_mode\": \"" + risk_mode_name(config.risk_mode) + "\",\n";
    json += "  \"cvar_alpha\": " + std::to_string(config.cvar_alpha) + ",\n";
    json += "  \"unsafe_threshold\": " + std::to_string(config.unsafe_threshold) + ",\n";
    json += "  \"weights\": {\"badness\": " + std::to_string(config.weight_badness) +
            ", \"risk\": " + std::to_string(config.weight_risk) +
            ", \"collapse\": " + std::to_string(config.weight_collapse) +
            ", \"search\": " + std::to_string(config.weight_search) + "},\n";
    json += "  \"random_seed\": null,\n";
    json += "  \"notes\": \"閾値と重みは仮値です（#200）。実測後に定義します。\"\n";
    json += "}\n";
    return json;
}

kadoka::best::Participant make_katai_participant(const KataiConfig& config, const std::string& evaluator_name) {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = "katai";
    participant.layer = kadoka::best::LayerType::full;
    participant.model_id = "katai.deterministic";
    participant.model_version = "1.0.0";
    participant.search_config_hash = kadoka::best::compute_config_hash(config_map(config, evaluator_name));
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "usi"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"time_control", "none"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::katai
