#pragma once

// {
//   責務: [願いの大樹の配布パッケージを Model Hub の manifest として登録する],
//   依存: [kadoka_shogi_model_registry の LocalModelRegistry、kadoka_shogi_dataset_transformer の SHA-256]
// }

#include "kadoka/model_registry/model_registry.hpp"

#include <filesystem>
#include <string>

namespace kadoka::tree_autotune {

// {
//   責務: [register_negai_package: 配布パッケージの tree.dat を内容の基準にして、Model Hub の manifest を登録する],
//   処理: [1: tree.dat のバイト列の SHA-256 を計算する] [2: 願いの大樹の model_id と版で manifest を作る] [3: LocalModelRegistry へ追加する],
//   引数: [registry: 登録先の Model Registry] [package_dir: 配布パッケージのディレクトリ] [model_version: 登録する版],
//   戻り値: [manifest: 登録した manifest],
//   副作用: [registry に manifest を1件追加する],
//   エラー: [tree.dat が読めない場合は runtime_error。版や識別子が不正、または重複する場合は invalid_argument]
// }
[[nodiscard]] kadoka::model_registry::ModelManifest
register_negai_package(kadoka::model_registry::LocalModelRegistry& registry, const std::filesystem::path& package_dir,
                       const std::string& model_version);

} // namespace kadoka::tree_autotune
