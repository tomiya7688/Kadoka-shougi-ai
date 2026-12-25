#include "kadoka/best/yuki_participant.hpp"

#include <stdexcept>
#include <string>

namespace {

// {
//   責務: [expect: 失敗した契約検証を位置と共にテスト失敗へ変換する]
//   引数: [condition: 成立を期待する条件] [message: 失敗理由]
//   処理: [1: 条件が偽なら例外を送出する]
//   戻り値: [なし]
// }
void expect(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_entry: 合成値の登録記録を作る（仮の値（#517）。実重みの値は重みを作った後に入れる）]
//   引数: [なし]
//   戻り値: [検証に通る登録記録]
//   処理: [1: 合成の重みhashと設定hashを設定する]
// }
kadoka::best::YukiPoolEntry make_entry() {
    kadoka::best::YukiPoolEntry entry;
    // 仮の値（#517）: 合成の重みhash。実重みのsha256ではない。
    entry.weight_sha256 = "sha256:" + std::string(64, 'a');
    entry.search_config_hash = kadoka::best::compute_config_hash({{"depth", "8"}});
    entry.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "usi"}});
    entry.time_control_config_hash = kadoka::best::compute_config_hash({{"byoyomi_ms", "1000"}});
    return entry;
}

} // namespace

// {
//   責務: [main: 登録記録から個体を作る受け口の契約（系統、model_version、ID再現、重複拒否、保存復元）を検証する]
//   戻り値: [全検証成功時0]
//   処理: [1: 個体の系統と model_version を確かめる 2: ID の再現と変更分離を確かめる 3: 不正な登録記録の拒否を確かめる 4: Registry への登録・重複拒否・保存復元を確かめる]
//   引数: [なし]
// }
int main() {
    using kadoka::best::ParticipantKind;
    using kadoka::best::ParticipantRegistry;

    const auto entry = make_entry();
    const auto participant = kadoka::best::make_yuki_participant(entry);
    expect(participant.kind == ParticipantKind::experimental, "yuki participant must be experimental");
    expect(participant.family == "yuki", "yuki participant family must be yuki");
    expect(participant.model_id == "official.yuki", "yuki participant model_id must be official.yuki");
    expect(participant.model_version == "sha256-" + std::string(64, 'a'),
           "model_version must be derived from the weight hash with ':' replaced by '-'");
    expect(participant.id == kadoka::best::participant_id(participant), "ID must be produced by participant_id");

    const auto same = kadoka::best::make_yuki_participant(entry);
    expect(same.id == participant.id, "same entry must produce the same ID");

    auto changed_weight = entry;
    changed_weight.weight_sha256 = "sha256:" + std::string(64, 'b');
    expect(kadoka::best::make_yuki_participant(changed_weight).id != participant.id,
           "a weight change must produce another ID");

    auto uppercase = entry;
    uppercase.weight_sha256 = "sha256:" + std::string(64, 'A');
    expect(!kadoka::best::validate_yuki_pool_entry(uppercase).empty(), "uppercase weight hash must be rejected");

    auto no_prefix = entry;
    no_prefix.weight_sha256 = std::string(64, 'a');
    expect(!kadoka::best::validate_yuki_pool_entry(no_prefix).empty(), "weight hash without prefix must be rejected");

    auto bad_config = entry;
    bad_config.search_config_hash = "not-a-hash";
    expect(!kadoka::best::validate_yuki_pool_entry(bad_config).empty(), "invalid config hash must be rejected");
    bool threw = false;
    try {
        (void)kadoka::best::make_yuki_participant(bad_config);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "make_yuki_participant must throw invalid_argument for an invalid entry");

    ParticipantRegistry registry;
    const auto id = kadoka::best::register_yuki_participant(registry, entry);
    expect(id == participant.id, "registered ID must match the made participant");
    expect(registry.find(id) != nullptr, "registered participant must be found");

    threw = false;
    try {
        (void)kadoka::best::register_yuki_participant(registry, entry);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "duplicate registration must be rejected");

    const std::string serialized = kadoka::best::serialize_registry(registry);
    const auto restored = kadoka::best::deserialize_registry(serialized);
    expect(kadoka::best::serialize_registry(restored) == serialized, "save and restore must be byte-identical");
    expect(restored.find(id) != nullptr, "restored registry must keep the yuki participant");
    return 0;
}
