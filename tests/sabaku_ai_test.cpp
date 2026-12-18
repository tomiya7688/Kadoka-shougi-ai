#include "kadoka/sabaku/sabaku_ai.hpp"

#include <filesystem>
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
//   責務: [test_manifest_is_valid_full_layer: 公式 AI manifest が full 層で検証を通ることを確認する]
//   引数: [なし]
//   処理: [1: manifest を作る 2: 層・format・hash の形式と検証結果を確認する]
//   戻り値: [なし]
// }
void test_manifest_is_valid_full_layer() {
    const auto manifest = kadoka::sabaku::build_sabaku_manifest(kadoka::sabaku::make_sabaku_baseline());
    expect(manifest.layer == kadoka::best::LayerType::full, "sabaku manifest must be full layer");
    expect(manifest.format == "kadoka.best_manifest.v1", "format must be kadoka.best_manifest.v1");
    expect(manifest.config_hash.rfind("sha256:", 0) == 0, "config_hash must have sha256 prefix");
    expect(kadoka::best::validate_manifest(manifest).empty(), "sabaku manifest must pass validation");
}

// {
//   責務: [test_manifest_contains_six_elements: baseline の6要素と component が manifest に入ることを確認する]
//   引数: [なし]
//   処理: [1: 代表 key を探す 2: search・evaluation・orchestrator の役割を確認する]
//   戻り値: [なし]
// }
void test_manifest_contains_six_elements() {
    const auto manifest = kadoka::sabaku::build_sabaku_manifest(kadoka::sabaku::make_sabaku_baseline());
    expect(manifest.config.count("search.guided_search") == 1, "guided search must be in config");
    expect(manifest.config.count("training.self_play") == 1, "self-play must be in config");
    expect(manifest.config.count("training.quota_old_generation") == 1, "old generation quota must be in config");
    expect(manifest.config.count("training.quota_heterogeneous") == 1, "heterogeneous quota must be in config");
    expect(manifest.config.count("time_control.byoyomi_ms") == 1, "time control must be in config");
    expect(manifest.components.size() == 3, "sabaku manifest must have three components");
    expect(manifest.components[0].role == kadoka::best::ComponentRole::search, "first component must be search");
}

// {
//   責務: [test_manifest_round_trip: manifest が JSON へ変換して同じ内容に戻ることを確認する]
//   引数: [なし]
//   処理: [1: 直列化して復元する 2: config_hash と config が一致することを確認する]
//   戻り値: [なし]
// }
void test_manifest_round_trip() {
    const auto manifest = kadoka::sabaku::build_sabaku_manifest(kadoka::sabaku::make_sabaku_baseline());
    const auto restored = kadoka::best::deserialize_manifest(kadoka::best::serialize_manifest(manifest));
    expect(restored.config_hash == manifest.config_hash, "round trip must keep config_hash");
    expect(restored.config == manifest.config, "round trip must keep config");
}

// {
//   責務: [test_participant_uses_experimental_kind: 個体の種別と hash の対応を確認する]
//   引数: [なし]
//   処理: [1: 個体を作る 2: 種別・層・ID の形式と検証結果を確認する]
//   戻り値: [なし]
// }
void test_participant_uses_experimental_kind() {
    const auto baseline = kadoka::sabaku::make_sabaku_baseline();
    const auto manifest = kadoka::sabaku::build_sabaku_manifest(baseline);
    const auto participant = kadoka::sabaku::build_sabaku_participant(manifest, baseline);
    expect(participant.kind == kadoka::best::ParticipantKind::experimental,
           "sabaku participant kind must be experimental until approved");
    expect(participant.layer == kadoka::best::LayerType::full, "participant layer must be full");
    expect(participant.id.value == kadoka::best::participant_id(participant).value, "participant id must be stable");
    expect(kadoka::best::validate_participant(participant).empty(), "participant must pass validation");
}

// {
//   責務: [test_registration_is_unique: AI Pool への登録が1回だけ成功し、重複を拒否することを確認する]
//   引数: [なし]
//   処理: [1: 1回目の登録を行う 2: 同じ baseline の再登録が例外になることを確認する]
//   戻り値: [なし]
// }
void test_registration_is_unique() {
    kadoka::best::ParticipantRegistry registry;
    const auto id = kadoka::sabaku::register_sabaku_participant(registry, kadoka::sabaku::make_sabaku_baseline());
    expect(registry.find(id) != nullptr, "registered sabaku participant must be found");
    bool duplicate_rejected = false;
    try {
        kadoka::sabaku::register_sabaku_participant(registry, kadoka::sabaku::make_sabaku_baseline());
    } catch (const std::exception&) {
        duplicate_rejected = true;
    }
    expect(duplicate_rejected, "duplicate registration must be rejected");
}

// {
//   責務: [test_benchmark_plan_is_valid: 既定の benchmark 定義が #304 の条件を満たすことを確認する]
//   引数: [なし]
//   処理: [1: 既定の計画を検査し、空であることを確認する]
//   戻り値: [なし]
// }
void test_benchmark_plan_is_valid() {
    const auto plan = kadoka::sabaku::build_sabaku_benchmark();
    expect(kadoka::sabaku::validate_sabaku_benchmark(plan).empty(), "default benchmark plan must be valid");
}

// {
//   責務: [test_benchmark_rejects_missing_items: 相手・同一 compute・指標の欠落を検出することを確認する]
//   引数: [なし]
//   処理: [1: 相手を1つ削る 2: same_compute を false にする 3: 指標を1つ削る 4: 各欠落が検出されることを確認する]
//   戻り値: [なし]
// }
void test_benchmark_rejects_missing_items() {
    auto plan = kadoka::sabaku::build_sabaku_benchmark();
    plan.opponents.erase(plan.opponents.begin());
    plan.compute["same_compute"] = "false";
    plan.metrics.pop_back();
    const auto errors = kadoka::sabaku::validate_sabaku_benchmark(plan);
    expect(errors.size() == 3, "three missing items must be reported");
}

// {
//   責務: [test_checkpoint_pipeline: 学習状態が manifest の hash に紐づいて保存され、不一致を拒否することを確認する]
//   引数: [なし]
//   処理: [1: 一時 directory に保存し latest・periodic・best を確認する 2: hash が違う state が拒否されることを確認する]
//   戻り値: [なし]
// }
void test_checkpoint_pipeline() {
    const auto baseline = kadoka::sabaku::make_sabaku_baseline();
    const auto manifest = kadoka::sabaku::build_sabaku_manifest(baseline);
    const auto directory = std::filesystem::current_path() / "sabaku_checkpoint_test_dir";
    std::filesystem::remove_all(directory);
    kadoka::training::CheckpointManager manager(directory, 2);
    kadoka::training::CheckpointState state;
    state.epoch = 1;
    state.step = 10;
    state.weights = {1, 2, 3};
    state.training_config_hash = manifest.config_hash;
    state.dataset_version = "sabaku-test-v1";
    const auto result = kadoka::sabaku::save_sabaku_checkpoint(manager, state, manifest, true, "loss", 1.0, true);
    expect(std::filesystem::exists(result.latest), "latest checkpoint must be saved");
    expect(result.periodic.has_value(), "periodic checkpoint must be saved when requested");
    expect(result.best_updated, "first best metric must update best");
    expect(manager.latest_path().has_value(), "latest pointer must be published");
    expect(manager.best_path().has_value(), "best pointer must be published");
    state.training_config_hash = "sha256:0000";
    bool mismatch_rejected = false;
    try {
        kadoka::sabaku::save_sabaku_checkpoint(manager, state, manifest, false, "", 0.0, true);
    } catch (const std::invalid_argument&) {
        mismatch_rejected = true;
    }
    expect(mismatch_rejected, "hash mismatch must be rejected");
    std::filesystem::remove_all(directory);
}

} // namespace

int main() {
    try {
        test_manifest_is_valid_full_layer();
        test_manifest_contains_six_elements();
        test_manifest_round_trip();
        test_participant_uses_experimental_kind();
        test_registration_is_unique();
        test_benchmark_plan_is_valid();
        test_benchmark_rejects_missing_items();
        test_checkpoint_pipeline();
    } catch (const std::exception&) {
        return 1;
    }
    return 0;
}
