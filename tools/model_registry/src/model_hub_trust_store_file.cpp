#include "kadoka/model_registry/model_hub_trust_store_file.hpp"

#include <cstddef>
#include <fstream>
#include <ios>
#include <string>
#include <system_error>

namespace kadoka::model_registry {
namespace {

/*
{
  "責務": {
    "io_failure": "ファイル操作の失敗を io_error の例外にする"
  },
  "引数": {
    "message": "人が読むための説明"
  },
  "戻り値": {
    "error": "場所を $file とした TrustStoreError"
  }
}
*/
TrustStoreError io_failure(const char* message) {
    return TrustStoreError(TrustStoreErrorCode::io_error, "$file", message);
}

/*
{
  "責務": {
    "require_compatible": "保存済みの内容に対して、次の内容が版の束縛と遮断を守るかを確認する"
  },
  "処理": [
    "保存済みの各版について、遮断が維持されることと、内容ハッシュが変わらないことを確認する"
  ],
  "引数": {
    "previous": "保存済みの信頼状態ストア",
    "next": "これから保存する信頼状態ストア"
  },
  "戻り値": {},
  "エラー": {
    "revoked_locked": "blocked の版が消えるか、blocked でなくなる",
    "content_hash_mismatch": "同じ版の内容ハッシュが変わる"
  }
}
*/
void require_compatible(const ModelHubTrustStore& previous, const ModelHubTrustStore& next) {
    for (const TrustRecord& old_record : previous.list()) {
        const auto record = next.get(old_record.package_id, old_record.package_version);
        if (old_record.level == TrustLevel::blocked && (!record || record->level != TrustLevel::blocked))
            throw TrustStoreError(TrustStoreErrorCode::revoked_locked, "$file",
                                  "保存済みの遮断された版は、削除も信頼状態の変更もできません");
        if (record && record->content_sha256 != old_record.content_sha256)
            throw TrustStoreError(TrustStoreErrorCode::content_hash_mismatch, "$file",
                                  "保存済みの版と内容のハッシュが違います");
    }
}

} // namespace

/*
{
  "責務": {
    "load_model_hub_trust_store": "ファイルに保存した信頼状態ストアを読み込む"
  },
  "処理": [
    "存在と種類を確認し、上限つきで読み込んで復元する"
  ],
  "引数": {
    "path": "保存先のファイル"
  },
  "戻り値": {
    "store": "復元した信頼状態ストア。ファイルが無い場合だけ std::nullopt"
  }
}
*/
std::optional<ModelHubTrustStore> load_model_hub_trust_store(const std::filesystem::path& path) {
    std::error_code error;
    const auto status = std::filesystem::status(path, error);
    if (status.type() == std::filesystem::file_type::not_found)
        return std::nullopt;
    if (error || !std::filesystem::is_regular_file(status))
        throw io_failure("信頼状態ストアのファイルを確認できないか、通常ファイルではありません");

    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw io_failure("信頼状態ストアのファイルを開けません");
    // 上限より1byte多く読み、超過の判定は deserialize に任せる。
    std::string json(kMaxModelHubTrustStoreJsonBytes + 1U, '\0');
    input.read(json.data(), static_cast<std::streamsize>(json.size()));
    if (input.bad())
        throw io_failure("信頼状態ストアのファイルを読み込めません");
    json.resize(static_cast<std::size_t>(input.gcount()));
    return ModelHubTrustStore::deserialize(json);
}

/*
{
  "責務": {
    "save_model_hub_trust_store": "信頼状態ストアをファイルへ保存する"
  },
  "処理": [
    "既存内容との整合を確認し、一時ファイルへ書いてから rename で置き換える"
  ],
  "引数": {
    "store": "保存する信頼状態ストア",
    "path": "保存先のファイル"
  },
  "戻り値": {}
}
*/
void save_model_hub_trust_store(const ModelHubTrustStore& store, const std::filesystem::path& path) {
    if (const auto previous = load_model_hub_trust_store(path))
        require_compatible(*previous, store);

    std::error_code error;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), error);
        if (error)
            throw io_failure("信頼状態ストアの保存先ディレクトリを作れません");
    }

    std::filesystem::path temporary = path;
    temporary += ".tmp";
    // 前回の中断で残った一時ファイル（またはリンク）は、たどらずに消してから作る。
    std::filesystem::remove(temporary, error);
    if (error)
        throw io_failure("信頼状態ストアの古い一時ファイルを削除できません");

    const std::string json = store.serialize();
    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    output.write(json.data(), static_cast<std::streamsize>(json.size()));
    output.close();
    if (!output) {
        std::filesystem::remove(temporary, error);
        throw io_failure("信頼状態ストアの一時ファイルへ書き込めません");
    }

    std::filesystem::rename(temporary, path, error);
    if (error) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        throw io_failure("信頼状態ストアのファイルを置き換えられません");
    }
}

} // namespace kadoka::model_registry
