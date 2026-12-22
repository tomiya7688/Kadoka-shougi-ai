#include "kadoka/banken_nunu/registry_bridge.hpp"

#include <cstddef>
#include <cstdint>
#include <istream>
#include <limits>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::banken_nunu {

namespace {

constexpr std::size_t kFieldCount = 13;

// {
//   責務: [split_tabs: タブ区切りの行を項目の列にする],
//   処理: [1: タブごとに項目を切る] [2: 末尾の空の項目も残す],
//   引数: [line: タブ区切りの 1 行],
//   戻り値: [fields: 項目の列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<std::string> split_tabs(const std::string& line) {
    std::vector<std::string> fields;
    std::string current;
    for (const char ch : line) {
        if (ch == '\t') {
            fields.push_back(current);
            current.clear();
        } else {
            current.push_back(ch);
        }
    }
    fields.push_back(current);
    return fields;
}

// {
//   責務: [expect_fields: 行の項目数が 13 であることを確かめ、項目の列を返す],
//   処理: [1: 項目に分ける] [2: 項目数が 13 でなければ失敗する],
//   引数: [line: タブ区切りの 1 行],
//   戻り値: [fields: 13 項目の列],
//   副作用: [なし],
//   エラー: [項目数が違う時は std::invalid_argument]
// }
std::vector<std::string> expect_fields(const std::string& line) {
    auto fields = split_tabs(line);
    if (fields.size() != kFieldCount) {
        throw std::invalid_argument("登録の行は 13 項目が必要です");
    }
    return fields;
}

// {
//   責務: [parse_u32: 10 進数の文字列を 32 ビットの非負整数にする],
//   処理: [1: 数字だけか確かめる] [2: 32 ビットの範囲か確かめる],
//   引数: [text: 10 進数の文字列],
//   戻り値: [value: 読んだ値],
//   副作用: [なし],
//   エラー: [数字以外・空・範囲外は std::invalid_argument]
// }
std::uint32_t parse_u32(const std::string& text) {
    if (text.empty()) {
        throw std::invalid_argument("整数の項目が空です");
    }
    std::uint64_t value = 0;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') {
            throw std::invalid_argument("整数の項目に数字以外があります");
        }
        value = value * 10 + static_cast<std::uint64_t>(ch - '0');
        if (value > std::numeric_limits<std::uint32_t>::max()) {
            throw std::invalid_argument("整数の項目が 32 ビットの範囲を超えています");
        }
    }
    return static_cast<std::uint32_t>(value);
}

// {
//   責務: [parse_u64: 10 進数の文字列を 64 ビットの非負整数にする],
//   処理: [1: 数字だけか確かめる] [2: 64 ビットの範囲を超えないか確かめる],
//   引数: [text: 10 進数の文字列],
//   戻り値: [value: 読んだ値],
//   副作用: [なし],
//   エラー: [数字以外・空・範囲外は std::invalid_argument]
// }
std::uint64_t parse_u64(const std::string& text) {
    if (text.empty()) {
        throw std::invalid_argument("整数の項目が空です");
    }
    std::uint64_t value = 0;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') {
            throw std::invalid_argument("整数の項目に数字以外があります");
        }
        const auto digit = static_cast<std::uint64_t>(ch - '0');
        if (value > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) {
            throw std::invalid_argument("整数の項目が 64 ビットの範囲を超えています");
        }
        value = value * 10 + digit;
    }
    return value;
}

// {
//   責務: [parse_role: 用途の名前（training 等）を DatasetRole にする],
//   処理: [1: 名前を 4 つの既知の値と比べる] [2: 一致しなければ失敗する],
//   引数: [text: 用途の名前],
//   戻り値: [role: 用途],
//   副作用: [なし],
//   エラー: [未知の名前は std::invalid_argument]
// }
dataset::DatasetRole parse_role(const std::string& text) {
    if (text == "training")
        return dataset::DatasetRole::training;
    if (text == "validation")
        return dataset::DatasetRole::validation;
    if (text == "benchmark")
        return dataset::DatasetRole::benchmark;
    if (text == "league_eval")
        return dataset::DatasetRole::league_eval;
    throw std::invalid_argument("未知の用途です");
}

// {
//   責務: [same_dataset: 2 つの DatasetMetadata が全項目で同じかを比べる],
//   引数: [a: 比較の一方] [b: 比較のもう一方],
//   戻り値: [same: 全項目が同じなら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool same_dataset(const dataset::DatasetMetadata& a, const dataset::DatasetMetadata& b) {
    return a.dataset_id == b.dataset_id && a.source_type == b.source_type &&
           a.generator_model_id == b.generator_model_id && a.generator_model_version == b.generator_model_version &&
           a.opponent_model_id == b.opponent_model_id && a.opponent_model_version == b.opponent_model_version &&
           a.parent_dataset_id == b.parent_dataset_id && a.generation == b.generation &&
           a.search_config_hash == b.search_config_hash && a.training_config_hash == b.training_config_hash &&
           a.created_at == b.created_at && a.license == b.license && a.role == b.role;
}

// {
//   責務: [same_manifest: 2 つの ModelManifest が全項目で同じかを比べる],
//   引数: [a: 比較の一方] [b: 比較のもう一方],
//   戻り値: [same: 全項目が同じなら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool same_manifest(const model_registry::ModelManifest& a, const model_registry::ModelManifest& b) {
    return a.model_id == b.model_id && a.model_version == b.model_version && a.model_type == b.model_type &&
           a.artifact_format == b.artifact_format && a.artifact_format_version == b.artifact_format_version &&
           a.api_version == b.api_version && a.artifact_sha256 == b.artifact_sha256 && a.source_kind == b.source_kind &&
           a.source_reference == b.source_reference && a.license == b.license && a.runtime_id == b.runtime_id &&
           a.min_memory_mb == b.min_memory_mb && a.min_threads == b.min_threads;
}

} // namespace

// {
//   責務: [parse_dataset_row: タブ区切り 13 項目の行（DatasetMetadata のフィールド順）を DatasetMetadata にする],
//   処理: [1: 13 項目に分ける] [2: generation と role を読む] [3: 残りの項目は文字列として取る],
//   引数: [line: タブ区切りの 1 行],
//   戻り値: [metadata: 読んだ DatasetMetadata],
//   副作用: [なし],
//   エラー: [項目数・数値・role の誤りは std::invalid_argument]
// }
dataset::DatasetMetadata parse_dataset_row(const std::string& line) {
    const auto f = expect_fields(line);
    dataset::DatasetMetadata metadata;
    metadata.dataset_id = f[0];
    metadata.source_type = f[1];
    metadata.generator_model_id = f[2];
    metadata.generator_model_version = f[3];
    metadata.opponent_model_id = f[4];
    metadata.opponent_model_version = f[5];
    metadata.parent_dataset_id = f[6];
    metadata.generation = parse_u32(f[7]);
    metadata.search_config_hash = f[8];
    metadata.training_config_hash = f[9];
    metadata.created_at = f[10];
    metadata.license = f[11];
    metadata.role = parse_role(f[12]);
    return metadata;
}

// {
//   責務: [parse_model_row: タブ区切り 13 項目の行（ModelManifest のフィールド順）を ModelManifest にする],
//   処理: [1: 13 項目に分ける] [2: 版・API 版・スレッド数・メモリを整数として読む] [3: 残りの項目は文字列として取る],
//   引数: [line: タブ区切りの 1 行],
//   戻り値: [manifest: 読んだ ModelManifest],
//   副作用: [なし],
//   エラー: [項目数・数値の誤りは std::invalid_argument]
// }
model_registry::ModelManifest parse_model_row(const std::string& line) {
    const auto f = expect_fields(line);
    model_registry::ModelManifest manifest;
    manifest.model_id = f[0];
    manifest.model_version = f[1];
    manifest.model_type = f[2];
    manifest.artifact_format = f[3];
    manifest.artifact_format_version = parse_u32(f[4]);
    manifest.api_version = parse_u32(f[5]);
    manifest.artifact_sha256 = f[6];
    manifest.source_kind = f[7];
    manifest.source_reference = f[8];
    manifest.license = f[9];
    manifest.runtime_id = f[10];
    manifest.min_memory_mb = parse_u64(f[11]);
    manifest.min_threads = parse_u32(f[12]);
    return manifest;
}

// {
//   責務: [add_dataset_row: Dataset の行を登録し、新規は added、同じ内容は exists を返す],
//   処理: [1: 行を DatasetMetadata にする] [2: 同じ ID があれば内容を比べ、同じなら exists、違えば失敗する] [3: 無ければ登録して added を返す],
//   引数: [registry: Dataset の保存先] [line: タブ区切りの 1 行],
//   戻り値: [result: 「added」または「exists」],
//   副作用: [registry へ書き込む],
//   エラー: [行の誤り・検証違反・同じ ID で内容が違う時は std::invalid_argument]
// }
std::string add_dataset_row(dataset::DatasetRegistry& registry, const std::string& line) {
    const auto metadata = parse_dataset_row(line);
    const auto existing = registry.get(metadata.dataset_id);
    if (existing) {
        if (!same_dataset(*existing, metadata)) {
            throw std::invalid_argument("同じ dataset_id で内容が違います");
        }
        return "exists";
    }
    if (!registry.add(metadata)) {
        throw std::invalid_argument("dataset の登録が既存のため完了しませんでした");
    }
    return "added";
}

// {
//   責務: [add_model_row: Model の行を登録し、新規は added、同じ内容は exists を返す],
//   処理: [1: 行を ModelManifest にする] [2: 同じ ID と版があれば内容を比べ、同じなら exists、違えば失敗する] [3: 無ければ登録して added を返す],
//   引数: [registry: Model の保存先] [line: タブ区切りの 1 行],
//   戻り値: [result: 「added」または「exists」],
//   副作用: [registry へ書き込む],
//   エラー: [行の誤り・検証違反・同じ ID と版で内容が違う時は std::invalid_argument]
// }
std::string add_model_row(model_registry::LocalModelRegistry& registry, const std::string& line) {
    const auto manifest = parse_model_row(line);
    const auto existing = registry.get(manifest.model_id, manifest.model_version);
    if (existing) {
        if (!same_manifest(*existing, manifest)) {
            throw std::invalid_argument("同じ model_id と版で内容が違います");
        }
        return "exists";
    }
    registry.add(manifest);
    return "added";
}

namespace {

// {
//   責務: [read_single_line: 標準入力から空でない行をちょうど 1 つ読む],
//   処理: [1: 行を読む] [2: 空の行は読み飛ばす] [3: 空でない行が 1 つだけなら返す],
//   引数: [in: 標準入力],
//   戻り値: [line: 読んだ 1 行],
//   副作用: [入力を読み進める],
//   エラー: [行が 0 個か 2 個以上なら std::invalid_argument]
// }
std::string read_single_line(std::istream& in) {
    std::string line;
    std::optional<std::string> found;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            continue;
        }
        if (found) {
            throw std::invalid_argument("登録の入力は 1 行だけが必要です");
        }
        found = line;
    }
    if (!found) {
        throw std::invalid_argument("登録の入力が空です");
    }
    return *found;
}

} // namespace

// {
//   責務: [run_dataset_add: 標準入力の 1 行を Dataset として登録し、結果を 1 行で書く],
//   処理: [1: 1 行を読む] [2: add_dataset_row で登録する] [3: 結果を書く],
//   引数: [registry: Dataset の保存先] [in: 標準入力] [out: 結果を書く出力],
//   戻り値: [なし],
//   副作用: [registry へ書き込み、out へ書く],
//   エラー: [行数・登録の失敗は std::invalid_argument]
// }
void run_dataset_add(dataset::DatasetRegistry& registry, std::istream& in, std::ostream& out) {
    const auto line = read_single_line(in);
    out << add_dataset_row(registry, line) << '\n';
}

// {
//   責務: [run_model_add: 標準入力の 1 行を Model として登録し、結果を 1 行で書く],
//   処理: [1: 1 行を読む] [2: add_model_row で登録する] [3: 結果を書く],
//   引数: [registry: Model の保存先] [in: 標準入力] [out: 結果を書く出力],
//   戻り値: [なし],
//   副作用: [registry へ書き込み、out へ書く],
//   エラー: [行数・登録の失敗は std::invalid_argument]
// }
void run_model_add(model_registry::LocalModelRegistry& registry, std::istream& in, std::ostream& out) {
    const auto line = read_single_line(in);
    out << add_model_row(registry, line) << '\n';
}

} // namespace kadoka::banken_nunu
