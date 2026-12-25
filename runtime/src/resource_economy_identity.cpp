#include "kadoka/runtime/resource_economy_identity.hpp"

#include "kadoka/best/manifest.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace kadoka::shogi::runtime {

namespace {

/*
{
  "責務": "実数を、同じ値なら同じ文字列になる形に変換する",
  "処理": "%.17g で書式化する。処理系と値が同じなら常に同じ文字列を返す",
  "引数": {"value": "変換する実数"},
  "戻り値": "書式化した文字列"
}
*/
std::string real_text(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return buffer;
}

/*
{
  "責務": "省略可能な整数や実時間を、未設定なら none として文字列にする",
  "処理": "時間はミリ秒の数値、整数はそのままの 10 進数にする",
  "引数": {"value": "変換する値"},
  "戻り値": "10 進数の文字列、または none"
}
*/
template <typename T> std::string optional_text(const std::optional<T>& value) {
    if (!value.has_value()) {
        return "none";
    }
    if constexpr (std::is_same_v<T, std::chrono::milliseconds>) {
        return std::to_string(value->count());
    } else {
        return std::to_string(*value);
    }
}

/*
{
  "責務": "空文字の版や profile を拒否する",
  "引数": {
    "name": "項目名（エラー文に使う）",
    "value": "検査する文字列"
  },
  "戻り値": "なし",
  "エラー": "value が空文字の場合は std::invalid_argument"
}
*/
void require_non_empty(const std::string& name, const std::string& value) {
    if (value.empty()) {
        throw std::invalid_argument(name + " は空文字にできません");
    }
}

} // namespace

std::string_view time_control_name(EconomyTimeControl control) noexcept {
    switch (control) {
    case EconomyTimeControl::SuddenDeath:
        return "sudden_death";
    case EconomyTimeControl::Increment:
        return "increment";
    case EconomyTimeControl::Byoyomi:
        return "byoyomi";
    case EconomyTimeControl::Unlimited:
        return "unlimited";
    }
    return "unknown";
}

std::string skill_loadout_hash(const SkillRegistry& registry) {
    std::map<std::string, std::string> config;
    for (std::size_t index = 0; index < kSkillCount; ++index) {
        const auto id = static_cast<SkillId>(index);
        const SkillDefinition* def = registry.find(id);
        std::string key(to_string(id));
        if (def == nullptr) {
            config[key] = "unregistered";
            continue;
        }
        // 版・MP・各上限・発動の目安・全 MP 消費の有無を固定順に並べる
        config[key] = def->version + ";" + real_text(def->cost.mp) + ";" + optional_text(def->cost.node_cap) + ";" +
                      optional_text(def->cost.time_cap) + ";" + optional_text(def->cost.model_call_cap) + ";" +
                      std::to_string(static_cast<int>(def->trigger)) + ";" + (def->consumes_all_mp ? "1" : "0");
    }
    return best::compute_config_hash(config);
}

std::string reserve_policy_hash(const EconomyConfig& config) {
    std::map<std::string, std::string> values;
    values["mp_max"] = real_text(config.mp_max);
    values["ms_per_mp"] = real_text(config.ms_per_mp);
    values["safety_margin_ms"] = std::to_string(config.safety_margin.count());
    values["expected_total_plies"] = std::to_string(config.expected_total_plies);
    values["reserve_start_fraction"] = real_text(config.reserve_start_fraction);
    values["reserve_floor_fraction"] = real_text(config.reserve_floor_fraction);
    values["reserve_decay_per_ply"] = real_text(config.reserve_decay_per_ply);
    return best::compute_config_hash(values);
}

std::string participant_identity_hash(const SkillRegistry& registry, const EconomyConfig& config,
                                      const ParticipantIdentityInput& input) {
    require_non_empty("hp_model_version", input.hp_model_version);
    require_non_empty("mp_conversion_version", input.mp_conversion_version);
    require_non_empty("skill_policy_version", input.skill_policy_version);
    require_non_empty("hardware_profile", input.hardware_profile);

    std::map<std::string, std::string> identity;
    identity["skill_loadout_hash"] = skill_loadout_hash(registry);
    identity["skill_policy_version"] = input.skill_policy_version;
    identity["mp_conversion_version"] = input.mp_conversion_version;
    identity["reserve_policy_hash"] = reserve_policy_hash(config);
    identity["hp_model_version"] = input.hp_model_version;
    identity["hardware_profile"] = input.hardware_profile;
    identity["time_control"] = std::string(time_control_name(input.time_control));
    return best::compute_config_hash(identity);
}

} // namespace kadoka::shogi::runtime
