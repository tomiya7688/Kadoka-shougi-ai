#include "kadoka/best/yuki_participant.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

namespace {

/* {
  "責務": "[expect: 失敗した契約検証を位置と共にテスト失敗へ変換する]",
  "引数": "[condition: 成立を期待する条件] [message: 失敗理由]",
  "処理": "[1: 条件が偽なら例外を送出する]",
  "戻り値": "[なし]"
} */
void expect(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "[make_entry: 検証を通る合成の登録記録を作る（#517 の実重みが無いため、テスト用の合成値）]",
  "引数": "[weight_digit: 重み hash の64桁を埋める1文字]",
  "戻り値": "[登録記録]",
  "処理": "[1: 重み hash と各設定 hash を合成値で作る]"
} */
kadoka::best::YukiPoolEntry make_entry(char weight_digit) {
    kadoka::best::YukiPoolEntry entry;
    entry.weight_sha256 = "sha256:" + std::string(64, weight_digit);
    entry.search_config_hash = kadoka::best::compute_config_hash({{"depth", "8"}});
    entry.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "usi"}});
    entry.time_control_config_hash = kadoka::best::compute_config_hash({{"byoyomi_ms", "1000"}});
    return entry;
}

} // namespace

/* {
  "責務": "[main: ユキムラ登録の検証、ID再現性、Registry登録、重複拒否、保存復元を確認する]",
  "戻り値": "[全検証成功時0]",
  "処理": "[1: 登録記録から個体を作る 2: ID・不正値・登録・保存復元の契約を検証する]",
  "引数": "[なし]"
} */
int main() {
    using kadoka::best::ParticipantKind;
    using kadoka::best::ParticipantRegistry;

    const auto entry = make_entry('a');
    expect(kadoka::best::validate_yuki_pool_entry(entry).empty(), "a valid entry must pass validation");

    const auto participant = kadoka::best::make_yuki_participant(entry);
    expect(participant.kind == ParticipantKind::experimental, "yuki must be registered as experimental");
    expect(participant.family == "yuki", "family must be yuki");
    expect(participant.layer == kadoka::best::LayerType::full, "yuki must be registered as the full layer");
    expect(participant.model_id == "official.yuki", "model_id must be official.yuki");
    expect(participant.model_version == "sha256-" + std::string(64, 'a'),
           "model_version must be derived from the weight hash");
    expect(participant.id == kadoka::best::participant_id(participant), "the ID must be generated from the fields");
    expect(kadoka::best::make_yuki_participant(entry).id == participant.id, "same entry must give the same ID");

    auto other_weight = entry;
    other_weight.weight_sha256 = "sha256:" + std::string(64, 'b');
    expect(kadoka::best::make_yuki_participant(other_weight).id != participant.id,
           "a weight change must produce another ID");

    auto other_search = entry;
    other_search.search_config_hash = kadoka::best::compute_config_hash({{"depth", "9"}});
    expect(kadoka::best::make_yuki_participant(other_search).id != participant.id,
           "a search config change must produce another ID");

    // 大文字や接頭辞違いの重み hash は登録できない。
    auto upper = entry;
    upper.weight_sha256 = "sha256:" + std::string(63, 'a') + "A";
    expect(!kadoka::best::validate_yuki_pool_entry(upper).empty(), "uppercase weight hash must be rejected");
    auto no_prefix = entry;
    no_prefix.weight_sha256 = std::string(64, 'a');
    expect(!kadoka::best::validate_yuki_pool_entry(no_prefix).empty(), "weight hash without prefix must be rejected");

    // 重みと設定が同時に不正な場合も、派生エラーを重複させず全項目を返す。
    auto all_invalid = entry;
    all_invalid.weight_sha256 = "invalid";
    all_invalid.search_config_hash = "invalid";
    all_invalid.orchestrator_config_hash = "invalid";
    all_invalid.time_control_config_hash = "invalid";
    const auto errors = kadoka::best::validate_yuki_pool_entry(all_invalid);
    const auto has_error = [&errors](const std::string& message) {
        return std::find(errors.begin(), errors.end(), message) != errors.end();
    };
    expect(errors.size() == 4, "all invalid fields must be reported without derived errors");
    expect(has_error("weight_sha256 must be a lowercase sha256:<hex> hash"), "weight error must be reported");
    expect(has_error("search_config_hash must be a lowercase SHA-256 config hash"), "search error must be reported");
    expect(has_error("orchestrator_config_hash must be a lowercase SHA-256 config hash"),
           "orchestrator error must be reported");
    expect(has_error("time_control_config_hash must be a lowercase SHA-256 config hash"),
           "time error must be reported");
    // 設定 hash が不正なら個体化の検証で拒否される。
    auto bad_config = entry;
    bad_config.time_control_config_hash = "not-a-hash";
    expect(!kadoka::best::validate_yuki_pool_entry(bad_config).empty(), "invalid config hash must be rejected");

    bool threw = false;
    try {
        (void)kadoka::best::make_yuki_participant(upper);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "make_yuki_participant must reject an invalid entry");

    threw = false;
    try {
        (void)kadoka::best::yuki_model_version("md5:0");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "yuki_model_version must reject a non-sha256 hash");

    // Registry への登録と重複拒否。
    ParticipantRegistry registry;
    const auto id = kadoka::best::register_yuki_participant(registry, entry);
    expect(id == participant.id, "registration must return the participant ID");
    const auto* found = registry.find(id);
    expect(found != nullptr && found->family == "yuki", "the registered yuki participant must be found");

    threw = false;
    try {
        (void)kadoka::best::register_yuki_participant(registry, entry);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "a duplicate yuki participant must be rejected");
    expect(registry.participants().size() == 1, "a rejected duplicate must not change the registry");

    // 登録内容を保存して復元し、同じ個体として読めることを確かめる。
    kadoka::best::register_yuki_participant(registry, other_weight);
    const auto serialized = kadoka::best::serialize_registry(registry);
    const auto restored = kadoka::best::deserialize_registry(serialized);
    expect(kadoka::best::serialize_registry(restored) == serialized,
           "the saved registry must round-trip byte for byte");
    const auto* restored_found = restored.find(id);
    expect(restored_found != nullptr, "the restored registry must contain the yuki participant");
    expect(restored_found->model_version == found->model_version, "the restored model_version must match");
    expect(restored_found->search_config_hash == found->search_config_hash, "the restored search hash must match");
    expect(restored.participants().size() == 2, "both yuki entries must be restored");

    return 0;
}
