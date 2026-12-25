#include "kadoka/best/yuki_participant.hpp"

#include <stdexcept>
#include <string>
#include <string_view>

namespace kadoka::best {
namespace {

// {
//   責務: [is_weight_hash: 重みhashがsha256:<64桁小文字hex>の形式か調べる]
//   引数: [value: 調べる文字列]
//   戻り値: [形式が正しければtrue]
//   処理: [1: 長さと接頭辞を調べる 2: 残りが小文字hexだけか調べる]
// }
bool is_weight_hash(std::string_view value) {
    if (value.size() != 71 || value.substr(0, 7) != "sha256:")
        return false;
    for (const char character : value.substr(7)) {
        if (!((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f')))
            return false;
    }
    return true;
}

// {
//   責務: [make_identity_participant: 系統と重み由来のmodel_versionを設定した個体の骨組みを作る（IDは含まない）]
//   引数: [entry: 登録記録。重みhashの形式は呼出し側が検査済みであること]
//   戻り値: [ID未設定の個体]
//   処理: [1: 固定の系統情報を設定する 2: 設定hashを登録記録から写す]
// }
Participant make_identity_participant(const YukiPoolEntry& entry) {
    Participant participant;
    participant.kind = ParticipantKind::experimental;
    participant.family = "yuki";
    participant.layer = LayerType::full;
    participant.model_id = "official.yuki";
    participant.model_version = yuki_model_version(entry.weight_sha256);
    participant.search_config_hash = entry.search_config_hash;
    participant.orchestrator_config_hash = entry.orchestrator_config_hash;
    participant.time_control_config_hash = entry.time_control_config_hash;
    return participant;
}

} // namespace

std::string yuki_model_version(const std::string& weight_sha256) {
    if (!is_weight_hash(weight_sha256))
        throw std::invalid_argument("weight_sha256 must be a lowercase sha256:<hex> hash");
    std::string version = weight_sha256;
    version[6] = '-';
    return version;
}

std::vector<std::string> validate_yuki_pool_entry(const YukiPoolEntry& entry) {
    std::vector<std::string> errors;
    if (!is_weight_hash(entry.weight_sha256))
        errors.emplace_back("weight_sha256 must be a lowercase sha256:<hex> hash");

    // 重みhashが不正な場合はmodel_versionを作れないため、個体の検証は形式が正しい時だけ行う。
    if (!errors.empty())
        return errors;
    return validate_participant(make_identity_participant(entry));
}

Participant make_yuki_participant(const YukiPoolEntry& entry) {
    const auto errors = validate_yuki_pool_entry(entry);
    if (!errors.empty())
        throw std::invalid_argument("invalid yuki pool entry: " + errors.front());

    Participant participant = make_identity_participant(entry);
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
