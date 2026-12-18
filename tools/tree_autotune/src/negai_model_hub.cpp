#include "kadoka/tree_autotune/negai_model_hub.hpp"

#include "kadoka/dataset/dataset_transformer.hpp"
#include "kadoka/tree_training/negai_package.hpp"

#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string_view>

namespace kadoka::tree_autotune {

namespace {

// {
//   責務: [kNegaiArtifactFormat: 配布パッケージの artifact 形式名を与える],
//   補足: [形式の版は 1 とする]
// }
constexpr const char* kNegaiArtifactFormat = "kadoka.negai_package";

// {
//   責務: [read_tree_bytes: 配布パッケージの tree.dat をバイト列として読む],
//   処理: [1: 読み取りで開く] [2: 全体を読み、途中で失敗したら例外にする],
//   引数: [package_dir: 配布パッケージのディレクトリ],
//   戻り値: [bytes: tree.dat の内容],
//   副作用: [ファイルを読む],
//   エラー: [開けない・読めない場合は runtime_error]
// }
std::string read_tree_bytes(const std::filesystem::path& package_dir) {
    std::ifstream input(package_dir / "tree.dat", std::ios::binary);
    if (!input)
        throw std::runtime_error("cannot open tree.dat of negai package");
    std::string bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (input.bad())
        throw std::runtime_error("cannot read tree.dat of negai package");
    return bytes;
}

} // namespace

kadoka::model_registry::ModelManifest register_negai_package(kadoka::model_registry::LocalModelRegistry& registry,
                                                             const std::filesystem::path& package_dir,
                                                             const std::string& model_version) {
    kadoka::model_registry::ModelManifest manifest;
    manifest.model_id = std::string(kadoka::tree_training::kNegaiNoTaijuModelId);
    manifest.model_version = model_version;
    manifest.model_type = "tuned_tree";
    manifest.artifact_format = kNegaiArtifactFormat;
    manifest.artifact_format_version = 1;
    manifest.api_version = 1;
    manifest.artifact_sha256 = kadoka::dataset::sha256_hex(read_tree_bytes(package_dir));
    manifest.source_kind = "bundled";
    manifest.source_reference = "tree_training/negai_package";
    manifest.license = "Apache-2.0";
    manifest.runtime_id = "kadoka_shogi_runtime";
    manifest.min_memory_mb = 0;
    manifest.min_threads = 1;
    registry.add(manifest);
    return manifest;
}

} // namespace kadoka::tree_autotune
