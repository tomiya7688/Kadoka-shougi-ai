#include "kadoka/banken_nunu/bridge.hpp"

#include "kadoka/usi.hpp"

#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace kadoka::banken_nunu {

namespace {

// {
//   責務: [parse_real: 文字列を有限の実数として読む（余分な文字は拒否する）],
//   処理: [1: 空でないことを確かめる] [2: std::stod で読む] [3: 全体を読み切ったか確かめる] [4: 有限か確かめる],
//   引数: [text: 数字の文字列] [label: エラー表示用の項目名],
//   戻り値: [value: 読んだ値],
//   エラー: [不正な形式なら std::invalid_argument]
// }
double parse_real(const std::string& text, const char* label) {
    if (text.empty()) {
        throw std::invalid_argument(std::string(label) + " が空です");
    }
    std::size_t consumed = 0;
    double value = 0.0;
    try {
        value = std::stod(text, &consumed);
    } catch (const std::exception&) {
        throw std::invalid_argument(std::string(label) + " の形式が不正です");
    }
    if (consumed != text.size() || !std::isfinite(value)) {
        throw std::invalid_argument(std::string(label) + " の形式が不正です");
    }
    return value;
}

// {
//   責務: [parse_unsigned: 文字列を非負の整数として読む（余分な文字は拒否する）],
//   処理: [1: from_chars で読む] [2: 全体を読み切ったか確かめる],
//   引数: [text: 数字の文字列] [label: エラー表示用の項目名],
//   戻り値: [value: 読んだ値],
//   エラー: [不正な形式なら std::invalid_argument]
// }
std::uint64_t parse_unsigned(const std::string& text, const char* label) {
    std::uint64_t value = 0;
    const char* first = text.data();
    const char* last = text.data() + text.size();
    const auto result = std::from_chars(first, last, value);
    if (text.empty() || result.ec != std::errc{} || result.ptr != last) {
        throw std::invalid_argument(std::string(label) + " の形式が不正です");
    }
    return value;
}

// {
//   責務: [expect_fields: 項目数が期待どおりか確かめる],
//   処理: [1: 項目数を比べる] [2: 違えば項目数を示す],
//   引数: [fields: 分けた項目] [count: 期待する項目数] [label: 行の種類],
//   戻り値: [],
//   エラー: [項目数が違えば std::invalid_argument]
// }
void expect_fields(const std::vector<std::string>& fields, std::size_t count, const char* label) {
    if (fields.size() != count) {
        throw std::invalid_argument(std::string(label) + " の項目数が " + std::to_string(count) + " ではありません");
    }
}

// {
//   責務: [role_from_text: 用途の名前を DatasetRole にする],
//   処理: [1: training・validation・benchmark・league_eval のいずれかを選ぶ],
//   引数: [text: 用途の名前],
//   戻り値: [role: 用途],
//   エラー: [不明な名前なら std::invalid_argument]
// }
kadoka::dataset::DatasetRole role_from_text(const std::string& text) {
    if (text == "training") {
        return kadoka::dataset::DatasetRole::training;
    }
    if (text == "validation") {
        return kadoka::dataset::DatasetRole::validation;
    }
    if (text == "benchmark") {
        return kadoka::dataset::DatasetRole::benchmark;
    }
    if (text == "league_eval") {
        return kadoka::dataset::DatasetRole::league_eval;
    }
    throw std::invalid_argument("dataset role が不明です: " + text);
}

// {
//   責務: [manifest_text_key: 同じ ID と版の既存マニフェストと照合するための決定的な文字列を作る],
//   処理: [1: manifest_to_json で正規化する],
//   引数: [manifest: 照合する内容],
//   戻り値: [text: JSON 文字列]
// }
std::string manifest_text_key(const kadoka::model_registry::ModelManifest& manifest) {
    return kadoka::model_registry::manifest_to_json(manifest);
}

} // namespace

// {
//   責務: [split_tabs: タブ区切りの 1 行を項目の列にする],
//   処理: [1: タブごとに区切る] [2: 空の項目も残す],
//   引数: [line: 改行を除いた 1 行],
//   戻り値: [fields: 項目の列]
// }
std::vector<std::string> split_tabs(std::string_view line) {
    std::vector<std::string> fields;
    std::size_t start = 0;
    while (true) {
        const std::size_t tab = line.find('\t', start);
        if (tab == std::string_view::npos) {
            fields.emplace_back(line.substr(start));
            break;
        }
        fields.emplace_back(line.substr(start, tab - start));
        start = tab + 1;
    }
    return fields;
}

// {
//   責務: [parse_book_row: 定跡の 1 行（position_key TAB sfen TAB usi TAB confidence TAB weight）を読む],
//   処理: [1: 項目数 5 を確かめる] [2: 信頼度と重みを有限の実数として読む] [3: 範囲を確かめる],
//   引数: [line: 1 行],
//   戻り値: [row: 読んだ候補],
//   エラー: [形式・範囲が不正なら std::invalid_argument]
// }
BookRow parse_book_row(std::string_view line) {
    const auto fields = split_tabs(line);
    expect_fields(fields, 5, "定跡の行");
    if (fields[0].empty() || fields[1].empty() || fields[2].empty()) {
        throw std::invalid_argument("定跡の行の局面・SFEN・USI は空にできません");
    }
    BookRow row;
    row.position_key = fields[0];
    row.sfen = fields[1];
    row.usi = fields[2];
    row.confidence = parse_real(fields[3], "信頼度");
    row.weight = parse_real(fields[4], "重み");
    if (row.confidence < 0.0 || row.confidence > 1.0 || row.weight < 0.0) {
        throw std::invalid_argument("信頼度は 0 以上 1 以下、重みは 0 以上にしてください");
    }
    return row;
}

// {
//   責務: [build_opening_provider: 定跡の行から OpeningProvider（InMemoryOpeningProvider）を作る],
//   処理: [1: 行ごとに SFEN と USI から指し手を解釈する] [2: 同じ局面識別子の候補を集める] [3: 局面ごとに provider へ登録する],
//   引数: [rows: 定跡の行の列],
//   戻り値: [provider: 登録済みの供給源],
//   エラー: [USI が局面の合法手に無い・SFEN が不正なら std::invalid_argument]
// }
kadoka::opening::InMemoryOpeningProvider build_opening_provider(const std::vector<BookRow>& rows) {
    // 局面識別子ごとに候補を集める（add は同じ局面を置き換えるため、まとめてから登録する）
    std::map<std::string, std::vector<kadoka::opening::OpeningCandidate>> grouped;
    for (const auto& row : rows) {
        const auto position = kadoka::shogi::Position::from_sfen(row.sfen);
        const auto move = kadoka::shogi::move_from_usi(position, row.usi);
        if (!move.has_value()) {
            throw std::invalid_argument("USI が局面の合法手にありません: " + row.usi);
        }
        grouped[row.position_key].push_back(kadoka::opening::OpeningCandidate{*move, row.confidence, row.weight});
    }
    kadoka::opening::InMemoryOpeningProvider provider;
    for (auto& [key, candidates] : grouped) {
        provider.add(key, std::move(candidates));
    }
    return provider;
}

// {
//   責務: [answer_opening_queries: 標準入力の局面識別子ごとに、OpeningProvider の候補を行で書く],
//   処理: [1: 空でない行を局面識別子として読む] [2: provider の candidates を呼ぶ] [3: 候補を usi TAB confidence TAB weight で書く] [4: END の行で 1 件を終える],
//   引数: [provider: 定跡の供給源] [in: 局面識別子の入力] [out: 結果の出力],
//   戻り値: [count: 処理した問い合わせの件数],
//   副作用: [out へ書く]
// }
std::size_t answer_opening_queries(const kadoka::opening::OpeningProvider& provider, std::istream& in,
                                   std::ostream& out) {
    std::size_t count = 0;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            continue;
        }
        for (const auto& candidate : provider.candidates(line)) {
            std::ostringstream confidence;
            std::ostringstream weight;
            confidence.precision(17);
            weight.precision(17);
            confidence << candidate.confidence;
            weight << candidate.weight;
            out << kadoka::shogi::move_to_usi(candidate.move) << '\t' << confidence.str() << '\t' << weight.str()
                << '\n';
        }
        out << "END\n";
        ++count;
    }
    out.flush();
    return count;
}

// {
//   責務: [parse_dataset_metadata: 行（13 項目）を DatasetMetadata にする],
//   処理: [1: 項目数を確かめる] [2: 用途と世代を型へ変換する] [3: 残りの項目をそのまま入れる],
//   引数: [line: 1 行],
//   戻り値: [metadata: 読んだ内容（検証は登録時に行う）],
//   エラー: [項目数・用途・世代が不正なら std::invalid_argument]
// }
kadoka::dataset::DatasetMetadata parse_dataset_metadata(std::string_view line) {
    const auto f = split_tabs(line);
    expect_fields(f, 13, "Dataset の行");
    kadoka::dataset::DatasetMetadata m;
    m.dataset_id = f[0];
    m.source_type = f[1];
    m.generator_model_id = f[2];
    m.generator_model_version = f[3];
    m.opponent_model_id = f[4];
    m.opponent_model_version = f[5];
    m.parent_dataset_id = f[6];
    const auto generation = parse_unsigned(f[7], "世代");
    if (generation > UINT32_MAX) {
        throw std::invalid_argument("世代が範囲外です");
    }
    m.generation = static_cast<std::uint32_t>(generation);
    m.search_config_hash = f[8];
    m.training_config_hash = f[9];
    m.created_at = f[10];
    m.license = f[11];
    m.role = role_from_text(f[12]);
    return m;
}

// {
//   責務: [add_dataset: Dataset Registry へ登録する（同じ ID が既にあれば登録しない）],
//   処理: [1: 行を読む] [2: registry へ add する] [3: 結果を書く],
//   引数: [registry_dir: registry の保存先] [line: 1 行] [out: 結果の出力],
//   戻り値: [added: 新規に登録した場合 true],
//   副作用: [registry_dir にレコードを書く]
// }
bool add_dataset(const std::filesystem::path& registry_dir, std::string_view line, std::ostream& out) {
    const auto metadata = parse_dataset_metadata(line);
    kadoka::dataset::DatasetRegistry registry(registry_dir);
    const bool added = registry.add(metadata);
    out << (added ? "added" : "exists") << '\n';
    return added;
}

// {
//   責務: [parse_model_manifest: 行（13 項目）を ModelManifest にする],
//   処理: [1: 項目数を確かめる] [2: 数値項目を型へ変換する] [3: 文字列項目をそのまま入れる],
//   引数: [line: 1 行],
//   戻り値: [manifest: 読んだ内容（検証は登録時に行う）],
//   エラー: [項目数・数値が不正なら std::invalid_argument]
// }
kadoka::model_registry::ModelManifest parse_model_manifest(std::string_view line) {
    const auto f = split_tabs(line);
    expect_fields(f, 13, "Model の行");
    kadoka::model_registry::ModelManifest m;
    m.model_id = f[0];
    m.model_version = f[1];
    m.model_type = f[2];
    m.artifact_format = f[3];
    const auto format_version = parse_unsigned(f[4], "artifact_format_version");
    const auto api_version = parse_unsigned(f[5], "api_version");
    const auto threads = parse_unsigned(f[12], "min_threads");
    if (format_version > UINT32_MAX || api_version > UINT32_MAX || threads > UINT32_MAX) {
        throw std::invalid_argument("Model の数値項目が範囲外です");
    }
    m.artifact_format_version = static_cast<std::uint32_t>(format_version);
    m.api_version = static_cast<std::uint32_t>(api_version);
    m.artifact_sha256 = f[6];
    m.source_kind = f[7];
    m.source_reference = f[8];
    m.license = f[9];
    m.runtime_id = f[10];
    m.min_memory_mb = parse_unsigned(f[11], "min_memory_mb");
    m.min_threads = static_cast<std::uint32_t>(threads);
    return m;
}

// {
//   責務: [add_model: Model Registry へ登録する。同じ ID と版が同内容なら登録せず、内容が違えば拒否する],
//   処理: [1: 行を読む] [2: 既存の版を読む] [3: 同内容なら false、無ければ add する],
//   引数: [registry_dir: registry の保存先] [line: 1 行] [out: 結果の出力],
//   戻り値: [added: 新規に登録した場合 true],
//   副作用: [registry_dir にマニフェストを書く],
//   エラー: [同じ ID と版で内容が違う時は std::runtime_error]
// }
bool add_model(const std::filesystem::path& registry_dir, std::string_view line, std::ostream& out) {
    const auto manifest = parse_model_manifest(line);
    kadoka::model_registry::LocalModelRegistry registry(registry_dir);
    const auto existing = registry.get(manifest.model_id, manifest.model_version);
    if (existing.has_value()) {
        if (manifest_text_key(*existing) != manifest_text_key(manifest)) {
            throw std::runtime_error("同じ ID と版が別の内容で登録済みです");
        }
        out << "exists\n";
        return false;
    }
    registry.add(manifest);
    out << "added\n";
    return true;
}

} // namespace kadoka::banken_nunu
