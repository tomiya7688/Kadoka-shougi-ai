#include "kadoka/stardust/specimen_archive_json.hpp"

#include "kadoka/json/json_document.hpp"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace kadoka::stardust {

namespace {

// JSON 解析器の名前空間の別名（kadoka::shogi::json）
namespace json = ::kadoka::shogi::json;

// 保存形式の識別子（format の値）（#556）
constexpr const char* kFormatName = "stardust_specimen_archive";
// 保存形式の版（version の値）（#556）
constexpr int kFormatVersion = 1;

/*
{
  "責務": "append_escaped: 文字列を JSON の文字列リテラルの中身として書き出す",
  "処理": [
    "1: 引用符と反斜線を \\ 付きで書く",
    "2: 制御文字（0x00〜0x1F）を \\u00XX で書く",
    "3: それ以外はそのまま書く（UTF-8 のまま）"
  ],
  "引数": { "out": "書き出し先", "value": "書き出す文字列" },
  "戻り値": "なし",
  "副作用": { "out": "文字を追加する" },
  "エラー": "なし"
}
*/
void append_escaped(std::string& out, std::string_view value) {
    static constexpr char kHex[] = "0123456789abcdef";
    for (const char ch : value) {
        const auto byte = static_cast<unsigned char>(ch);
        if (ch == '"' || ch == '\\') {
            out.push_back('\\');
            out.push_back(ch);
        } else if (byte < 0x20) {
            out += "\\u00";
            out.push_back(kHex[byte >> 4]);
            out.push_back(kHex[byte & 0x0F]);
        } else {
            out.push_back(ch);
        }
    }
}

/*
{
  "責務": "append_record: 対局記録を JSON オブジェクトとして書き出す",
  "処理": ["1: wins・draws・losses の順に書く"],
  "引数": { "out": "書き出し先", "record": "書き出す対局記録" },
  "戻り値": "なし",
  "副作用": { "out": "文字を追加する" },
  "エラー": "なし"
}
*/
void append_record(std::string& out, const Record& record) {
    out += "{\"wins\":" + std::to_string(record.wins) + ",\"draws\":" + std::to_string(record.draws) +
           ",\"losses\":" + std::to_string(record.losses) + "}";
}

/*
{
  "責務": "append_specimen: 標本を JSON オブジェクトとして書き出す",
  "処理": [
    "1: id を書く",
    "2: params（material_percent・mobility_weight）を書く",
    "3: total を書く",
    "4: by_opponent を識別子の順に書く（std::map の順序）"
  ],
  "引数": { "out": "書き出し先", "specimen": "書き出す標本" },
  "戻り値": "なし",
  "副作用": { "out": "文字を追加する" },
  "エラー": "なし"
}
*/
void append_specimen(std::string& out, const Specimen& specimen) {
    out += "{\"id\":\"";
    append_escaped(out, specimen.id);
    out += "\",\"params\":{\"material_percent\":" + std::to_string(specimen.params.material_percent) +
           ",\"mobility_weight\":" + std::to_string(specimen.params.mobility_weight) + "},\"total\":";
    append_record(out, specimen.total);
    out += ",\"by_opponent\":{";
    bool first = true;
    for (const auto& [opponent, record] : specimen.by_opponent) {
        if (!first) {
            out.push_back(',');
        }
        first = false;
        out.push_back('"');
        append_escaped(out, opponent);
        out += "\":";
        append_record(out, record);
    }
    out += "}}";
}

/*
{
  "責務": "descriptor_from_cell: 区画番号から記述子を戻す（cell_index の逆）",
  "処理": ["1: 攻守・戦型・難度の順に、割り算と余りで各軸を取り出す"],
  "引数": { "index": "区画番号（0〜kCellCount-1）" },
  "戻り値": { "descriptor": "その区画の記述子" },
  "副作用": "なし",
  "エラー": "なし（範囲の確認は呼び出し側で行う）"
}
*/
Descriptor descriptor_from_cell(std::size_t index) {
    Descriptor descriptor;
    descriptor.attack = static_cast<int>(index % kAttackBins);
    const std::size_t rest = index / kAttackBins;
    descriptor.style = static_cast<int>(rest % kStyleBins);
    descriptor.difficulty = static_cast<int>(rest / kStyleBins);
    return descriptor;
}

/*
{
  "責務": "check_keys: オブジェクトのキーが許可された集合だけか確かめる（未知のキーを黙って捨てない）",
  "引数": { "node": "確かめるオブジェクト", "allowed": "許可するキーの一覧", "where": "例外文言に使う場所の名前" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "オブジェクトでない時、または未知のキーがある時" }
}
*/
void check_keys(const json::Node& node, std::initializer_list<const char*> allowed, const char* where) {
    if (node.kind != json::Kind::Object) {
        throw std::invalid_argument(std::string(where) + " must be an object");
    }
    for (const auto& key : node.keys) {
        bool known = false;
        for (const char* name : allowed) {
            if (key == name) {
                known = true;
                break;
            }
        }
        if (!known) {
            throw std::invalid_argument(std::string(where) + " has an unknown key: " + key);
        }
    }
}

/*
{
  "責務": "required: オブジェクトから必須のキーの値を取り出す",
  "引数": { "node": "オブジェクト", "key": "キー", "where": "例外文言に使う場所の名前" },
  "戻り値": { "value": "値へのポインタ" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "キーが無い時" }
}
*/
const json::Node& required(const json::Node& node, const char* key, const char* where) {
    const json::Node* value = node.find(key);
    if (value == nullptr) {
        throw std::invalid_argument(std::string(where) + " is missing: " + key);
    }
    return *value;
}

/*
{
  "責務": "to_integer: JSON の数値を整数として取り出す（小数・指数表記は拒否する）",
  "引数": { "node": "数値のノード", "where": "例外文言に使う場所の名前" },
  "戻り値": { "value": "整数値" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "数値でない、小数・指数表記、または64bit整数を超える時" }
}
*/
long long to_integer(const json::Node& node, const char* where) {
    if (node.kind != json::Kind::Number || node.text.find_first_of(".eE") != std::string::npos) {
        throw std::invalid_argument(std::string(where) + " must be an integer");
    }
    try {
        return std::stoll(node.text);
    } catch (const std::out_of_range&) {
        throw std::invalid_argument(std::string(where) + " is out of range");
    }
}

/*
{
  "責務": "read_record: 対局記録のオブジェクトを読む（各数は 0 以上 uint32 の範囲）",
  "引数": { "node": "対局記録のオブジェクト", "where": "例外文言に使う場所の名前" },
  "戻り値": { "record": "読んだ対局記録" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "キーの誤り、または数の範囲が正しくない時" }
}
*/
Record read_record(const json::Node& node, const char* where) {
    check_keys(node, {"wins", "draws", "losses"}, where);
    const auto read_count = [&node, where](const char* key) {
        const long long value = to_integer(required(node, key, where), where);
        if (value < 0 || value > static_cast<long long>(std::numeric_limits<std::uint32_t>::max())) {
            throw std::invalid_argument(std::string(where) + " count is out of range: " + key);
        }
        return static_cast<std::uint32_t>(value);
    };
    Record record;
    record.wins = read_count("wins");
    record.draws = read_count("draws");
    record.losses = read_count("losses");
    return record;
}

/*
{
  "責務": "read_specimen: 標本のオブジェクトを読み、値の範囲を確かめる",
  "処理": [
    "1: キーの集合を確かめる",
    "2: id が空でないことを確かめる",
    "3: params の範囲（material_percent 50〜150、mobility_weight 0〜30）を確かめる",
    "4: total と by_opponent を読む（相手の識別子は空でないこと）"
  ],
  "引数": { "node": "標本のオブジェクト" },
  "戻り値": { "specimen": "読んだ標本" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "形式・値の範囲が正しくない時" }
}
*/
Specimen read_specimen(const json::Node& node) {
    check_keys(node, {"id", "params", "total", "by_opponent"}, "specimen");
    Specimen specimen;
    const json::Node& id = required(node, "id", "specimen");
    if (id.kind != json::Kind::String || id.text.empty()) {
        throw std::invalid_argument("specimen id must be a non-empty string");
    }
    specimen.id = id.text;

    const json::Node& params = required(node, "params", "specimen");
    check_keys(params, {"material_percent", "mobility_weight"}, "params");
    const long long material = to_integer(required(params, "material_percent", "params"), "material_percent");
    const long long mobility = to_integer(required(params, "mobility_weight", "params"), "mobility_weight");
    if (material < 50 || material > 150) {
        throw std::invalid_argument("material_percent must be in [50, 150]");
    }
    if (mobility < 0 || mobility > 30) {
        throw std::invalid_argument("mobility_weight must be in [0, 30]");
    }
    specimen.params = StrategyParams{static_cast<int>(material), static_cast<int>(mobility)};

    specimen.total = read_record(required(node, "total", "specimen"), "total");

    const json::Node& by_opponent = required(node, "by_opponent", "specimen");
    if (by_opponent.kind != json::Kind::Object) {
        throw std::invalid_argument("by_opponent must be an object");
    }
    for (std::size_t index = 0; index < by_opponent.keys.size(); ++index) {
        if (by_opponent.keys[index].empty()) {
            throw std::invalid_argument("by_opponent must not use an empty opponent id");
        }
        specimen.by_opponent.emplace(by_opponent.keys[index],
                                     read_record(by_opponent.values[index], "by_opponent entry"));
    }
    return specimen;
}

} // namespace

std::string archive_to_json(const SpecimenArchive& archive) {
    std::string out;
    out += "{\"format\":\"";
    out += kFormatName;
    out += "\",\"version\":" + std::to_string(kFormatVersion) + ",\"cells\":[";
    for (std::size_t index = 0; index < kCellCount; ++index) {
        if (index != 0) {
            out.push_back(',');
        }
        const auto& cell = archive.cell(descriptor_from_cell(index));
        if (cell.has_value()) {
            append_specimen(out, *cell);
        } else {
            out += "null";
        }
    }
    out += "]}";
    return out;
}

SpecimenArchive archive_from_json(std::string_view text) {
    json::Node root;
    try {
        root = json::parse(text);
    } catch (const json::ParseError& error) {
        throw std::invalid_argument(std::string("archive JSON parse error: ") + error.message());
    }
    check_keys(root, {"format", "version", "cells"}, "archive");

    const json::Node& format = required(root, "format", "archive");
    if (format.kind != json::Kind::String || format.text != kFormatName) {
        throw std::invalid_argument("archive format must be stardust_specimen_archive");
    }
    if (to_integer(required(root, "version", "archive"), "version") != kFormatVersion) {
        throw std::invalid_argument("unsupported archive version");
    }

    const json::Node& cells = required(root, "cells", "archive");
    if (cells.kind != json::Kind::Array || cells.values.size() != kCellCount) {
        throw std::invalid_argument("archive cells must be an array of kCellCount entries");
    }

    SpecimenArchive archive;
    for (std::size_t index = 0; index < kCellCount; ++index) {
        const json::Node& cell = cells.values[index];
        if (cell.kind == json::Kind::Null) {
            continue;
        }
        Specimen specimen = read_specimen(cell);
        // 空の箱へ入れるので、offer は必ず受理する（区画番号の順に入れる）
        if (!archive.offer(specimen, descriptor_from_cell(index))) {
            throw std::invalid_argument("archive cell could not be restored");
        }
    }
    return archive;
}

} // namespace kadoka::stardust
