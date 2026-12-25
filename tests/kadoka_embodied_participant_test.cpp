#include "kadoka/best/participant_registry.hpp"
#include "kadoka/embodied/participant.hpp"
#include "kadoka/embodied/world_model.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka;

// {
//   責務: [require: 検査条件が偽なら失敗理由を報告する]
//   引数: [condition: 検査条件] [message: 失敗時の説明]
//   戻り値: [なし]
//   処理: [1: 条件が偽なら例外を送出する]
// }
void require(bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [expect_throw: 関数が invalid_argument を送出することを検査する]
//   引数: [action: 検査する処理] [message: 失敗時の説明]
//   戻り値: [なし]
//   処理: [1: 例外が出なければ、または別の型なら失敗とする]
// }
template <typename Action> void expect_throw(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// {
//   責務: [valid_config: 検査に使う標準の設定を作る]
//   引数: なし
//   戻り値: [寸法と行動数を入れた ModelConfig]
//   処理: [1: observation_dim と action_count を設定し、既定の profile を使う]
// }
kadoka::embodied::ModelConfig valid_config() {
    kadoka::embodied::ModelConfig config;
    config.observation_dim = 8;
    config.action_count = 4;
    return config;
}

// {
//   責務: [valid_spec: 検査に使う標準の spec を作る]
//   引数: なし
//   戻り値: [全項目を設定した EmbodiedParticipantSpec]
//   処理: [1: 系列・版・層と 2 つの hash を設定する（hash は sha256 の形式を満たす固定値）]
// }
kadoka::embodied::EmbodiedParticipantSpec valid_spec() {
    const std::string zero_hash = "sha256:" + std::string(64, '0');
    return {"embodied_muscle", "v1", best::LayerType::full, zero_hash, zero_hash};
}

// {
//   責務: [test_participant_is_valid_and_registrable: 作った個体が検証を通り Registry に登録でき、保存と復元で同じになることを検査する]
//   引数: なし
//   戻り値: [なし]
//   処理: [1: 検証の空を確認する 2: 登録して find で見つける 3: serialize と deserialize の往復で id が一致する]
// }
void test_participant_is_valid_and_registrable() {
    const auto participant = kadoka::embodied::make_embodied_participant(valid_config(), valid_spec());
    require(best::validate_participant(participant).empty(), "participant must pass validation");
    require(participant.id.value.rfind("sha256:", 0) == 0, "id must carry the sha256 prefix");
    require(participant.kind == best::ParticipantKind::experimental, "kind must be experimental");
    require(participant.model_id == "embodied_world_model_v1", "model_id must be the fixed v1 token");

    best::ParticipantRegistry registry;
    const auto id = participant.id;
    registry.register_participant(participant);
    require(registry.find(id) != nullptr, "registered participant must be found by id");

    const auto restored = best::deserialize_registry(best::serialize_registry(registry));
    require(restored.find(id) != nullptr, "round-trip must keep the participant id");
}

// {
//   責務: [test_identity_follows_config: 同じ設定は同じ id、設定や層が違えば別の id になることを検査する]
//   引数: なし
//   戻り値: [なし]
//   処理: [1: 同一入力の id を比較する 2: seed・profile・層を変えて id が変わることを確認する]
// }
void test_identity_follows_config() {
    const auto base = kadoka::embodied::make_embodied_participant(valid_config(), valid_spec());
    const auto again = kadoka::embodied::make_embodied_participant(valid_config(), valid_spec());
    require(base.id == again.id, "same config and spec must give the same id");

    auto seeded = valid_config();
    seeded.seed = 2;
    require(kadoka::embodied::make_embodied_participant(seeded, valid_spec()).id != base.id,
            "a different seed must give a different id");

    auto strong = valid_config();
    strong.profile = kadoka::embodied::strong_profile();
    require(kadoka::embodied::make_embodied_participant(strong, valid_spec()).id != base.id,
            "a different compute profile must give a different id");

    auto layered = valid_spec();
    layered.layer = best::LayerType::raw;
    require(kadoka::embodied::make_embodied_participant(valid_config(), layered).id != base.id,
            "a different layer must give a different id");
}

// {
//   責務: [test_invalid_inputs_are_rejected: 不正な寸法や spec を invalid_argument で拒否することを検査する]
//   引数: なし
//   戻り値: [なし]
//   処理: [1: 寸法 0 を拒否する 2: 空の family と不正な hash を拒否する]
// }
void test_invalid_inputs_are_rejected() {
    auto no_observation = valid_config();
    no_observation.observation_dim = 0;
    expect_throw([&] { static_cast<void>(kadoka::embodied::make_embodied_participant(no_observation, valid_spec())); },
                 "observation_dim 0 must be rejected");

    auto no_actions = valid_config();
    no_actions.action_count = 0;
    expect_throw([&] { static_cast<void>(kadoka::embodied::make_embodied_participant(no_actions, valid_spec())); },
                 "action_count 0 must be rejected");

    auto empty_family = valid_spec();
    empty_family.family = "";
    expect_throw([&] { static_cast<void>(kadoka::embodied::make_embodied_participant(valid_config(), empty_family)); },
                 "an empty family must be rejected");

    auto bad_hash = valid_spec();
    bad_hash.time_control_config_hash = "not-a-hash";
    expect_throw([&] { static_cast<void>(kadoka::embodied::make_embodied_participant(valid_config(), bad_hash)); },
                 "an invalid time control hash must be rejected");
}

} // namespace

int main() {
    try {
        test_participant_is_valid_and_registrable();
        test_identity_follows_config();
        test_invalid_inputs_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_embodied_participant_test failed: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    std::cout << "kadoka_embodied_participant_test passed\n";
    return EXIT_SUCCESS;
}
