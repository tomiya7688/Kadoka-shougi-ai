#include "kadoka/dataset/dataset_manifest.hpp"
#include "kadoka/dataset/dataset_transformer.hpp"
#include "kadoka/json/json_document.hpp"

#include <algorithm>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using kadoka::dataset::DatasetManifest;
using kadoka::dataset::DatasetRole;
using kadoka::dataset::ManifestRegistry;
using kadoka::shogi::json::Kind;
using kadoka::shogi::json::Node;

// {
//   責務: [read_text: ファイル全体を読む],
//   引数: [path: 対象],
//   戻り値: [contents: 内容],
//   エラー: [開けない場合std::runtime_error]
// }
std::string read_text(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        throw std::runtime_error("cannot read: " + path.string());
    }
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

// {
//   責務: [member: 指定した種類の必須項目を取り出す],
//   引数: [object: 親] [key: 項目名] [kind: 期待する種類],
//   戻り値: [node: 項目],
//   エラー: [欠落か種類違いでstd::invalid_argument]
// }
const Node& member(const Node& object, std::string_view key, Kind kind) {
    const auto* node = object.find(key);
    if (node == nullptr || node->kind != kind) {
        throw std::invalid_argument("invalid publish request field: " + std::string(key));
    }
    return *node;
}

// {
//   責務: [parse_role: 依頼の用途名を列挙値にする],
//   引数: [name: 用途名],
//   戻り値: [role: 用途],
//   エラー: [未知の名前でstd::invalid_argument]
// }
DatasetRole parse_role(const std::string& name) {
    if (name == "training")
        return DatasetRole::training;
    if (name == "validation")
        return DatasetRole::validation;
    if (name == "benchmark")
        return DatasetRole::benchmark;
    if (name == "league_eval")
        return DatasetRole::league_eval;
    throw std::invalid_argument("invalid dataset role: " + name);
}

// {
//   責務: [build_manifest: 依頼と実ファイルから自己対局のmanifestを作る],
//   引数: [request: 解析済み依頼] [data_directory: shardの置き場所],
//   戻り値: [manifest: content_sha256以外を埋めた内容],
//   エラー: [形式違反、shardのhashが依頼と違う場合に例外]
// }
DatasetManifest build_manifest(const Node& request, const std::filesystem::path& data_directory) {
    const auto text = [&request](std::string_view key) { return member(request, key, Kind::String).text; };
    DatasetManifest manifest;
    auto& metadata = manifest.metadata;
    metadata.dataset_id = text("dataset_id");
    metadata.source_type = "self_play";
    metadata.license = text("license");
    metadata.role = parse_role(text("role"));
    metadata.created_at = text("created_at");
    metadata.generator_model_id = text("generator_model_id");
    metadata.generator_model_version = text("generator_model_version");
    metadata.opponent_model_id = text("opponent_model_id");
    metadata.opponent_model_version = text("opponent_model_version");

    const auto name = text("shard_name");
    if (std::filesystem::path(name).filename().string() != name) {
        throw std::invalid_argument("invalid shard name");
    }
    const auto contents = read_text(data_directory / name);
    const auto digest = kadoka::dataset::sha256_hex(contents);
    if (digest != text("shard_sha256")) {
        throw std::invalid_argument("shard does not match request: " + name);
    }
    manifest.shards.push_back({name, digest, contents.size()});

    for (const auto& game : member(request, "games", Kind::Array).values) {
        std::vector<std::string> moves;
        for (const auto& move : member(game, "moves", Kind::Array).values) {
            if (move.kind != Kind::String) {
                throw std::invalid_argument("invalid move");
            }
            moves.push_back(move.text);
        }
        // usi_matchの手順は常に平手の初期局面から始まる
        manifest.games.push_back({member(game, "game_id", Kind::String).text,
                                  member(game, "series_id", Kind::String).text,
                                  kadoka::dataset::game_content_sha256("startpos", moves), metadata.source_type});
    }
    return manifest;
}

// {
//   責務: [same_content: 公開済みmanifestが、用途・利用条件・生成元・内容まで同じか判定する],
//   引数: [published: 公開済み] [candidate: 今回の内容],
//   戻り値: [same: 再利用できる場合true]
// }
bool same_content(const DatasetManifest& published, const DatasetManifest& candidate) {
    const auto& left = published.metadata;
    const auto& right = candidate.metadata;
    const auto hashes = [](const DatasetManifest& manifest) {
        std::multiset<std::string> result;
        for (const auto& shard : manifest.shards) {
            result.insert("shard:" + shard.sha256);
        }
        for (const auto& game : manifest.games) {
            result.insert("game:" + game.content_sha256);
        }
        return result;
    };
    return left.role == right.role && left.license == right.license && left.source_type == right.source_type &&
           left.generator_model_id == right.generator_model_id &&
           left.generator_model_version == right.generator_model_version &&
           left.opponent_model_id == right.opponent_model_id &&
           left.opponent_model_version == right.opponent_model_version && hashes(published) == hashes(candidate);
}

} // namespace

// {
//   責務: [main: 依頼JSONの内容をDataset Registryへ公開し、登録先IDをJSONで出す],
//   処理: [同じ内容が公開済みなら再利用し、違う内容の同一IDは拒否し、それ以外は公開する],
//   引数: [argv: registryの保存先、shardの置き場所、依頼JSON],
//   戻り値: [code: 成功0、公開失敗1、引数の誤り2]
// }
int main(int argc, char** argv) {
    if (argc != 4) {
        std::cerr << "usage: kadoka_dataset_publish <registry_dir> <data_dir> <request.json>\n";
        return 2;
    }
    try {
        const std::filesystem::path data_directory = argv[2];
        const auto request = kadoka::shogi::json::parse(read_text(argv[3]));
        const auto manifest = build_manifest(request, data_directory);
        ManifestRegistry registry(argv[1]);
        const auto& id = manifest.metadata.dataset_id;
        std::string status = "already_published";
        std::string registered;
        // 学習の失敗後に同じ対局を別IDで書き出し直しても、止まらないように再利用する
        for (const auto& published : registry.list()) {
            if (same_content(published, manifest)) {
                registered = published.metadata.dataset_id;
                break;
            }
        }
        if (registered.empty()) {
            if (!registry.publish(manifest, data_directory)) {
                throw std::invalid_argument("dataset id is already used by different content: " + id);
            }
            status = "published";
            registered = id;
        }
        // IDは公開時か読み込み時に文字種を検査済みのため、そのまま出力できる
        std::cout << "{\"status\":\"" << status << "\",\"dataset_id\":\"" << registered << "\"}\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
