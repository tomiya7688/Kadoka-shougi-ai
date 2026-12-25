#include "kadoka/best/manifest.hpp"
#include "kadoka/training/trainer_manifest.hpp"

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>

namespace {

using kadoka::best::ArtifactReference;
using kadoka::best::KadokaBestManifest;
using kadoka::best::LayerType;
using kadoka::training::TrainerContractSpec;

/*
{
  "責務": { "require": "条件が偽なら検査失敗として例外を投げる" },
  "引数": { "condition": "検査する条件", "message": "失敗時の説明" },
  "戻り値": {}
}
*/
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "make_spec": "テスト用の共通設定を作る" },
  "引数": { "seed": "乱数の種" },
  "戻り値": { "spec": "学習系統 td、特徴量2つ、学習率0.1 の共通設定" }
}
*/
TrainerContractSpec make_spec(std::uint64_t seed) {
    TrainerContractSpec spec;
    spec.feature_count = 2;
    spec.learning_rate = 0.1;
    spec.seed = seed;
    spec.config_hash = "cfg-1";
    spec.dataset_version = "ds-1";
    return spec;
}

/*
{
  "責務": { "test_raw_manifest_links_config_and_hash": "Raw 層の manifest に共通設定が写り、config_hash が検証を通ることを確かめる" },
  "処理": ["make_trainer_manifest で raw の manifest を作る", "config の6keyと値を確かめる", "config_hash の形式を確かめる",
           "serialize と deserialize で同じ config_hash に戻ることを確かめる"],
  "引数": {}, "戻り値": {}
}
*/
void test_raw_manifest_links_config_and_hash() {
    const KadokaBestManifest manifest =
        kadoka::training::make_trainer_manifest(LayerType::raw, ArtifactReference{"model.linear", "1.0.0"},
                                                ArtifactReference{"ckpt.linear", "1.0.0"}, "0.1.0", make_spec(7));
    require(manifest.layer == LayerType::raw, "layer must be raw");
    require(manifest.model.has_value() && manifest.model->id == "model.linear", "model reference must be kept");
    require(manifest.config.at("trainer_family") == "td", "trainer_family must be td");
    require(manifest.config.at("feature_count") == "2", "feature_count must be 2");
    require(manifest.config.at("seed") == "7", "seed must be written as is");
    require(manifest.config.at("trainer_config_hash") == "cfg-1", "trainer_config_hash must be written as is");
    require(manifest.config.at("dataset_version") == "ds-1", "dataset_version must be written as is");
    require(manifest.config_hash.rfind("sha256:", 0) == 0, "config_hash must start with sha256:");
    require(manifest.config_hash.size() == std::string("sha256:").size() + 64, "config_hash must have 64 hex digits");

    const KadokaBestManifest restored = kadoka::best::deserialize_manifest(kadoka::best::serialize_manifest(manifest));
    require(restored.config_hash == manifest.config_hash, "round trip must keep config_hash");
}

/*
{
  "責務": { "test_integrated_manifest_accepts_model_only": "Integrated 層では checkpoint を省いた model 参照だけでも manifest が作れることを確かめる" },
  "処理": ["layer integrated と model のみで manifest を作る", "layer と checkpoint の有無を確かめる"],
  "引数": {}, "戻り値": {}
}
*/
void test_integrated_manifest_accepts_model_only() {
    const KadokaBestManifest manifest = kadoka::training::make_trainer_manifest(
        LayerType::integrated, ArtifactReference{"model.linear", "1.0.0"}, std::nullopt, "0.1.0", make_spec(7));
    require(manifest.layer == LayerType::integrated, "layer must be integrated");
    require(!manifest.checkpoint.has_value(), "checkpoint must be absent");
}

/*
{
  "責務": { "test_hash_follows_spec_and_seed": "同じ共通設定から同じ config_hash が作られ、種が違えば別の hash になることを確かめる" },
  "処理": ["同じ設定で2回作り hash を比べる", "種だけ変えて hash が変わることを確かめる"],
  "引数": {}, "戻り値": {}
}
*/
void test_hash_follows_spec_and_seed() {
    const auto first = kadoka::training::make_trainer_manifest(
        LayerType::raw, ArtifactReference{"model.linear", "1.0.0"}, std::nullopt, "0.1.0", make_spec(7));
    const auto second = kadoka::training::make_trainer_manifest(
        LayerType::raw, ArtifactReference{"model.linear", "1.0.0"}, std::nullopt, "0.1.0", make_spec(7));
    const auto other = kadoka::training::make_trainer_manifest(
        LayerType::raw, ArtifactReference{"model.linear", "1.0.0"}, std::nullopt, "0.1.0", make_spec(8));
    require(first.config_hash == second.config_hash, "same spec must give the same hash");
    require(first.config_hash != other.config_hash, "different seed must give a different hash");
}

/*
{
  "責務": { "test_learning_rate_round_trips": "学習率が文字列へ書かれ、読み直すと同じ double に戻ることを確かめる" },
  "処理": ["学習率 0.1 と 1e-7 の設定を写す", "std::stod で読み直して一致を確かめる"],
  "引数": {}, "戻り値": {}
}
*/
void test_learning_rate_round_trips() {
    for (double rate : {0.1, 1e-7}) {
        TrainerContractSpec spec = make_spec(7);
        spec.learning_rate = rate;
        const auto config = kadoka::training::to_manifest_config(spec);
        require(std::stod(config.at("learning_rate")) == rate, "learning_rate must round trip");
    }
}

/*
{
  "責務": { "test_rejects_full_and_invalid_inputs": "full 層と不正な参照・設定を invalid_argument で拒否することを確かめる" },
  "処理": ["full 層を拒否する", "model の id が空の参照を拒否する", "config_hash が空の共通設定を拒否する"],
  "引数": {}, "戻り値": {}
}
*/
void test_rejects_full_and_invalid_inputs() {
    bool full_rejected = false;
    try {
        (void)kadoka::training::make_trainer_manifest(LayerType::full, ArtifactReference{"model.linear", "1.0.0"},
                                                      std::nullopt, "0.1.0", make_spec(7));
    } catch (const std::invalid_argument&) {
        full_rejected = true;
    }
    require(full_rejected, "full layer must be rejected");

    bool empty_model_rejected = false;
    try {
        (void)kadoka::training::make_trainer_manifest(LayerType::raw, ArtifactReference{"", "1.0.0"}, std::nullopt,
                                                      "0.1.0", make_spec(7));
    } catch (const std::invalid_argument&) {
        empty_model_rejected = true;
    }
    require(empty_model_rejected, "empty model id must be rejected");

    TrainerContractSpec spec = make_spec(7);
    spec.config_hash.clear();
    bool empty_hash_rejected = false;
    try {
        (void)kadoka::training::to_manifest_config(spec);
    } catch (const std::invalid_argument&) {
        empty_hash_rejected = true;
    }
    require(empty_hash_rejected, "empty config_hash must be rejected");
}

} /* namespace */

int main() {
    try {
        test_raw_manifest_links_config_and_hash();
        test_integrated_manifest_accepts_model_only();
        test_hash_follows_spec_and_seed();
        test_learning_rate_round_trips();
        test_rejects_full_and_invalid_inputs();
        std::cout << "trainer manifest tests: OK\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << "trainer manifest tests: FAILED: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
