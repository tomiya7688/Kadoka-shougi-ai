#include "kadoka/best/yuki_participant.hpp"

#include "kadoka/json/json_document.hpp"

#include <set>
#include <stdexcept>
#include <string>
#include <string_view>

namespace kadoka::best {
namespace {

/* {
  "責務": "[is_weight_hash: 重み hash が sha256:<64桁小文字hex> の形式か調べる]",
  "引数": "[value: 調べる文字列]",
  "戻り値": "[形式が正しければ true]",
  "処理": "[1: 長さと接頭辞を調べる 2: 残りが小文字hexだけか調べる]"
} */
bool is_weight_hash(std::string_view value) {
    if (value.size() != 71 || value.substr(0, 7) != "sha256:")
        return false;
    for (const char character : value.substr(7)) {
        if (!((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f')))
            return false;
    }
    return true;
}

/* {
  "責務": "[required_text: pool_registry のエントリから必須の文字列を取り出す]",
  "引数": "[entry: JSON のエントリ] [key: 取り出すキー]",
  "戻り値": "[文字列の値]",
  "処理": "[1: キーを探し、文字列でなければ例外にする]",
  "エラー": "[欠落または文字列以外は std::invalid_argument]"
} */
std::string required_text(const shogi::json::Node& entry, std::string_view key) {
    const auto* value = entry.find(key);
    if (value == nullptr || value->kind != shogi::json::Kind::String)
        throw std::invalid_argument("pool registry entry requires a string " + std::string(key));
    return value->text;
}

} // namespace

std::vector<YukiPoolEntry> parse_yuki_pool_registry(std::string_view document) {
    shogi::json::Node root;
    try {
        root = shogi::json::parse(document);
    } catch (const std::exception& error) {
        throw std::invalid_argument(std::string("invalid pool registry JSON: ") + error.what());
    }
    const auto* version = root.find("schema_version");
    const auto* entries = root.find("entries");
    if (version == nullptr || version->kind != shogi::json::Kind::Number || version->text != "1" ||
        entries == nullptr || entries->kind != shogi::json::Kind::Array)
        throw std::invalid_argument("unsupported pool registry schema");

    std::vector<YukiPoolEntry> result;
    std::set<std::string> versions;
    for (const auto& node : entries->values) {
        const YukiPoolEntry entry{required_text(node, "weight_sha256"), required_text(node, "search_config_hash"),
                                  required_text(node, "orchestrator_config_hash"),
                                  required_text(node, "time_control_config_hash")};
        const auto errors = validate_yuki_pool_entry(entry);
        if (!errors.empty())
            throw std::invalid_argument("invalid pool registry entry: " + errors.front());
        const auto model_version = required_text(node, "model_version");
        if (model_version != yuki_model_version(entry.weight_sha256) || !versions.insert(model_version).second)
            throw std::invalid_argument("pool registry model_version is inconsistent or duplicated");
        result.push_back(entry);
    }
    return result;
}

std::string yuki_model_version(const std::string& weight_sha256) {
    if (!is_weight_hash(weight_sha256))
        throw std::invalid_argument("weight_sha256 must be a lowercase sha256:<hex> hash");
    std::string version = weight_sha256;
    version[6] = '-';
    return version;
}

std::vector<std::string> validate_yuki_pool_entry(const YukiPoolEntry& entry) {
    std::vector<std::string> errors;
    const bool weight_ok = is_weight_hash(entry.weight_sha256);
    if (!weight_ok)
        errors.emplace_back("weight_sha256 must be a lowercase sha256:<hex> hash");

    Participant participant;
    participant.kind = ParticipantKind::experimental;
    participant.family = "yuki";
    participant.layer = LayerType::full;
    participant.model_id = "official.yuki";
    // 重み hash が不正な場合は model_version を作れないため空のままにし、その欠落は上の weight_sha256 のエラーで報告する。
    // 個体化（participant_id）は行わないため、ここでは設定 hash を含めた検査だけを続ける。
    if (weight_ok)
        participant.model_version = yuki_model_version(entry.weight_sha256);
    participant.search_config_hash = entry.search_config_hash;
    participant.orchestrator_config_hash = entry.orchestrator_config_hash;
    participant.time_control_config_hash = entry.time_control_config_hash;
    for (const auto& error : validate_participant(participant)) {
        if (!weight_ok && error.rfind("model_version", 0) == 0)
            continue;
        errors.push_back(error);
    }
    return errors;
}

Participant make_yuki_participant(const YukiPoolEntry& entry) {
    const auto errors = validate_yuki_pool_entry(entry);
    if (!errors.empty())
        throw std::invalid_argument("invalid yuki pool entry: " + errors.front());

    Participant participant;
    participant.kind = ParticipantKind::experimental;
    participant.family = "yuki";
    participant.layer = LayerType::full;
    participant.model_id = "official.yuki";
    participant.model_version = yuki_model_version(entry.weight_sha256);
    participant.search_config_hash = entry.search_config_hash;
    participant.orchestrator_config_hash = entry.orchestrator_config_hash;
    participant.time_control_config_hash = entry.time_control_config_hash;
    participant.id = participant_id(participant);
    return participant;
}

ParticipantId register_yuki_participant(ParticipantRegistry& registry, const YukiPoolEntry& entry) {
    const Participant participant = make_yuki_participant(entry);
    const ParticipantId id = participant.id;
    registry.register_participant(participant);
    return id;
}

} // namespace kadoka::best
