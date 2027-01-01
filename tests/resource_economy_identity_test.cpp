#undef NDEBUG
#include "kadoka/runtime/resource_economy_identity.hpp"

#include <cassert>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi::runtime;

namespace {

// 例外 std::invalid_argument が送出されるかを調べる
template <typename F> bool throws_invalid_argument(F&& f) {
    try {
        f();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// 有効な identity 入力の見本を作る
ParticipantIdentityInput sample_input() {
    ParticipantIdentityInput input;
    input.hp_model_version = "hp_v0";
    input.mp_conversion_version = "mp_v0";
    input.skill_policy_version = "policy_v0";
    input.hardware_profile = "profile-a";
    input.time_control = EconomyTimeControl::Byoyomi;
    return input;
}

} // namespace

int main() {
    const EconomyConfig config{};
    const SkillRegistry registry = SkillRegistry::make_v0();
    const ParticipantIdentityInput input = sample_input();

    // 時間制御の固定名
    assert(time_control_name(EconomyTimeControl::SuddenDeath) == "sudden_death");
    assert(time_control_name(EconomyTimeControl::Increment) == "increment");
    assert(time_control_name(EconomyTimeControl::Byoyomi) == "byoyomi");
    assert(time_control_name(EconomyTimeControl::Unlimited) == "unlimited");

    // hash は sha256: 接頭辞と小文字 64 桁の 16 進数
    const std::string identity = participant_identity_hash(registry, config, input);
    assert(identity.rfind("sha256:", 0) == 0);
    assert(identity.size() == std::string("sha256:").size() + 64);
    for (std::size_t i = std::string("sha256:").size(); i < identity.size(); ++i) {
        const char c = identity[i];
        assert((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
    }

    // 同じ入力は同じ hash
    assert(participant_identity_hash(registry, config, input) == identity);

    // 登録の順番を変えても loadout hash は変わらない（Skill 名の順で固定する）
    const std::vector<SkillDefinition> defs = registry.list();
    SkillRegistry reversed;
    for (auto it = defs.rbegin(); it != defs.rend(); ++it) {
        reversed.add(*it);
    }
    assert(skill_loadout_hash(reversed) == skill_loadout_hash(registry));
    assert(participant_identity_hash(reversed, config, input) == identity);

    // Skill の版を一つ変えると loadout hash と identity が変わる
    SkillRegistry changed_version;
    for (SkillDefinition def : defs) {
        if (def.id == SkillId::DeepSearch) {
            def.version = "v1";
        }
        changed_version.add(def);
    }
    assert(skill_loadout_hash(changed_version) != skill_loadout_hash(registry));
    assert(participant_identity_hash(changed_version, config, input) != identity);

    // 未登録の Skill がある登録簿は、全部ある登録簿と別の hash になる
    SkillRegistry partial;
    partial.add(defs.front());
    assert(skill_loadout_hash(partial) != skill_loadout_hash(registry));

    // 時間制御が違えば別 identity
    ParticipantIdentityInput sudden = input;
    sudden.time_control = EconomyTimeControl::SuddenDeath;
    assert(participant_identity_hash(registry, config, sudden) != identity);

    // hardware_profile、各版を変えると identity が変わる
    ParticipantIdentityInput other_hardware = input;
    other_hardware.hardware_profile = "profile-b";
    assert(participant_identity_hash(registry, config, other_hardware) != identity);

    ParticipantIdentityInput other_hp = input;
    other_hp.hp_model_version = "hp_v1";
    assert(participant_identity_hash(registry, config, other_hp) != identity);

    ParticipantIdentityInput other_mp = input;
    other_mp.mp_conversion_version = "mp_v1";
    assert(participant_identity_hash(registry, config, other_mp) != identity);

    ParticipantIdentityInput other_policy = input;
    other_policy.skill_policy_version = "policy_v1";
    assert(participant_identity_hash(registry, config, other_policy) != identity);

    // 予約方針の設定を変えると reserve_policy_hash と identity が変わる
    EconomyConfig other_reserve = config;
    other_reserve.reserve_start_fraction = 0.7;
    assert(reserve_policy_hash(other_reserve) != reserve_policy_hash(config));
    assert(participant_identity_hash(registry, other_reserve, input) != identity);

    EconomyConfig other_ms = config;
    other_ms.ms_per_mp = 12.0;
    assert(reserve_policy_hash(other_ms) != reserve_policy_hash(config));

    // 空文字の版や profile は拒否する
    ParticipantIdentityInput empty_hardware = input;
    empty_hardware.hardware_profile = "";
    assert(throws_invalid_argument(
        [&] { static_cast<void>(participant_identity_hash(registry, config, empty_hardware)); }));

    ParticipantIdentityInput empty_policy = input;
    empty_policy.skill_policy_version = "";
    assert(
        throws_invalid_argument([&] { static_cast<void>(participant_identity_hash(registry, config, empty_policy)); }));

    ParticipantIdentityInput empty_hp = input;
    empty_hp.hp_model_version = "";
    assert(throws_invalid_argument([&] { static_cast<void>(participant_identity_hash(registry, config, empty_hp)); }));

    ParticipantIdentityInput empty_mp = input;
    empty_mp.mp_conversion_version = "";
    assert(throws_invalid_argument([&] { static_cast<void>(participant_identity_hash(registry, config, empty_mp)); }));

    return 0;
}
