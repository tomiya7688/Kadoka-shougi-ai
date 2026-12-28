#pragma once

#include "kadoka/model_registry/model_hub_trust_store.hpp"

#include <filesystem>
#include <optional>

namespace kadoka::model_registry {

/*
{
  "責務": {
    "load_model_hub_trust_store": "ファイルに保存した信頼状態ストアを読み込む"
  },
  "処理": [
    "1: ファイルが無ければ空の値を返す",
    "2: 通常ファイルであることを確認し、上限より1byte多い量までを読む",
    "3: ModelHubTrustStore::deserialize で厳格に復元する"
  ],
  "引数": {
    "path": "保存先のファイル"
  },
  "戻り値": {
    "store": "復元した信頼状態ストア。ファイルが無い場合だけ std::nullopt"
  },
  "エラー": {
    "io_error": "ファイルの状態を確認できない、通常ファイルでない、または読み込めない",
    "too_large / invalid_json など": "内容が deserialize の規則に合わない"
  },
  "補足": [
    "壊れたファイルを空のストアとして扱わない。遮断の記録が黙って消えるのを防ぐためである"
  ]
}
*/
[[nodiscard]] std::optional<ModelHubTrustStore> load_model_hub_trust_store(const std::filesystem::path& path);

/*
{
  "責務": {
    "save_model_hub_trust_store": "信頼状態ストアをファイルへ保存する"
  },
  "処理": [
    "1: 既存ファイルがあれば読み込み、遮断の解除と内容ハッシュの差し替えを拒否する",
    "2: 親ディレクトリを作る",
    "3: 同じ場所の一時ファイル（保存先名 + .tmp）へ書き、rename で置き換える"
  ],
  "引数": {
    "store": "保存する信頼状態ストア",
    "path": "保存先のファイル"
  },
  "戻り値": {},
  "副作用": {
    "ファイル": "保存先を置き換える。失敗した場合は元の内容を残し、一時ファイルを削除する"
  },
  "エラー": {
    "revoked_locked": "保存済みの blocked の版が、store に無いか blocked でない",
    "content_hash_mismatch": "保存済みの版と内容ハッシュが違う",
    "io_error": "ディレクトリの作成、書き込み、置き換えに失敗した",
    "too_large / invalid_json など": "既存ファイルが壊れているため上書きしない"
  },
  "補足": [
    "書き込み元は1つを前提とし、排他ロックは行わない"
  ]
}
*/
void save_model_hub_trust_store(const ModelHubTrustStore& store, const std::filesystem::path& path);

} // namespace kadoka::model_registry
