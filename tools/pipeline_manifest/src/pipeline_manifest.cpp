#include "kadoka/pipeline/pipeline_manifest.hpp"

#include "kadoka/best/manifest.hpp"
#include "kadoka/json/json_document.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace kadoka::pipeline {
namespace {

namespace json = ::kadoka::shogi::json;

/*
{
  "責務": "escape_json: 文字列をJSON文字列の中身としてエスケープする",
  "処理": [
    "1: 引用符・逆スラッシュを前置き付きで書く",
    "2: 制御文字を短い形式または \\u00XX 形式で書く",
    "3: それ以外のバイトはそのまま書く（UTF-8の検証は compute_config_hash が行う）"
  ],
  "引数": {
    "value": "エスケープする文字列"
  },
  "戻り値": "引用符を含まないエスケープ済み文字列",
  "副作用": "なし"
}
*/
std::string escape_json(std::string_view value) {
    std::string out;
    out.reserve(value.size());
    for (const char ch : value) {
        const auto byte = static_cast<unsigned char>(ch);
        switch (ch) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (byte < 0x20) {
                constexpr char hex[] = "0123456789abcdef";
                out += "\\u00";
                out += hex[byte >> 4];
                out += hex[byte & 0x0F];
            } else {
                out += ch;
            }
        }
    }
    return out;
}

/*
{
  "責務": "json_string: 文字列をエスケープして両端に引用符を付ける",
  "処理": [
    "1: escape_json で中身をエスケープする",
    "2: 両端に引用符を付ける"
  ],
  "引数": {
    "value": "引用符で囲む文字列"
  },
  "戻り値": "JSON文字列リテラル",
  "副作用": "なし"
}
*/
std::string json_string(std::string_view value) {
    return "\"" + escape_json(value) + "\"";
}

/*
{
  "責務": "config_to_json: 段階の設定mapをJSONオブジェクトにする",
  "処理": [
    "1: キーの整列順（std::map順）に key: value を並べる",
    "2: キーと値をエスケープしてオブジェクトで囲む"
  ],
  "引数": {
    "config": "段階の設定"
  },
  "戻り値": "JSONオブジェクト文字列",
  "副作用": "なし"
}
*/
std::string config_to_json(const std::map<std::string, std::string>& config) {
    std::string out = "{";
    bool first = true;
    for (const auto& [key, value] : config) {
        if (!first) {
            out += ",";
        }
        first = false;
        out += json_string(key) + ":" + json_string(value);
    }
    return out + "}";
}

/*
{
  "責務": "field: 解析済みJSONのオブジェクトから必須の欄を取り出す",
  "処理": [
    "1: オブジェクトであることを確認する",
    "2: 欄が存在するか確認して値を返す"
  ],
  "引数": {
    "object": "欄を探すJSONオブジェクト",
    "key": "欄の名前"
  },
  "戻り値": "欄の値への参照",
  "エラー": "オブジェクトでない・欄が無い場合は std::invalid_argument",
  "副作用": "なし"
}
*/
const json::Node& field(const json::Node& object, std::string_view key) {
    if (object.kind != json::Kind::Object) {
        throw std::invalid_argument("manifestの項目がオブジェクトではありません");
    }
    const json::Node* found = object.find(key);
    if (found == nullptr) {
        throw std::invalid_argument("manifestに必須の欄がありません: " + std::string(key));
    }
    return *found;
}

/*
{
  "責務": "string_field: 解析済みJSONの欄を文字列として取り出す",
  "処理": [
    "1: 欄を field で取り出す",
    "2: 文字列でなければ拒否する"
  ],
  "引数": {
    "object": "欄を探すJSONオブジェクト",
    "key": "欄の名前"
  },
  "戻り値": "文字列の値",
  "エラー": "型が文字列でなければ std::invalid_argument",
  "副作用": "なし"
}
*/
std::string string_field(const json::Node& object, std::string_view key) {
    const json::Node& node = field(object, key);
    if (node.kind != json::Kind::String) {
        throw std::invalid_argument("manifestの欄が文字列ではありません: " + std::string(key));
    }
    return node.text;
}

/*
{
  "責務": "uint_field: 解析済みJSONの欄を非負整数として取り出す",
  "処理": [
    "1: 欄を field で取り出し、数値であることを確認する",
    "2: 字句が10進数字だけか確認する",
    "3: std::uint64_t の範囲で変換し、超える場合は拒否する"
  ],
  "引数": {
    "object": "欄を探すJSONオブジェクト",
    "key": "欄の名前"
  },
  "戻り値": "非負整数の値",
  "エラー": "数値でない・範囲外は std::invalid_argument",
  "副作用": "なし"
}
*/
std::uint64_t uint_field(const json::Node& object, std::string_view key) {
    const json::Node& node = field(object, key);
    if (node.kind != json::Kind::Number || node.text.empty() ||
        !std::all_of(node.text.begin(), node.text.end(), [](char ch) { return ch >= '0' && ch <= '9'; })) {
        throw std::invalid_argument("manifestの欄が非負整数ではありません: " + std::string(key));
    }
    std::uint64_t value = 0;
    const auto* first = node.text.data();
    const auto* last = node.text.data() + node.text.size();
    const auto result = std::from_chars(first, last, value);
    if (result.ec != std::errc{} || result.ptr != last) {
        throw std::invalid_argument("manifestの数値が範囲外です: " + std::string(key));
    }
    return value;
}

/*
{
  "責務": "array_field: 解析済みJSONの欄を配列として取り出す",
  "処理": [
    "1: 欄を field で取り出す",
    "2: 配列でなければ拒否する"
  ],
  "引数": {
    "object": "欄を探すJSONオブジェクト",
    "key": "欄の名前"
  },
  "戻り値": "配列ノードへの参照",
  "エラー": "配列でなければ std::invalid_argument",
  "副作用": "なし"
}
*/
const json::Node& array_field(const json::Node& object, std::string_view key) {
    const json::Node& node = field(object, key);
    if (node.kind != json::Kind::Array) {
        throw std::invalid_argument("manifestの欄が配列ではありません: " + std::string(key));
    }
    return node;
}

/*
{
  "責務": "config_from_json: 解析済みJSONの設定オブジェクトを文字列mapへ変換する",
  "処理": [
    "1: オブジェクトであることを確認する",
    "2: 値がすべて文字列であることを確認して map に入れる"
  ],
  "引数": {
    "node": "設定オブジェクト"
  },
  "戻り値": "設定map",
  "エラー": "オブジェクトでない・値が文字列でない場合は std::invalid_argument",
  "副作用": "なし"
}
*/
std::map<std::string, std::string> config_from_json(const json::Node& node) {
    if (node.kind != json::Kind::Object) {
        throw std::invalid_argument("manifestの設定がオブジェクトではありません");
    }
    std::map<std::string, std::string> config;
    for (std::size_t index = 0; index < node.keys.size(); ++index) {
        if (node.values[index].kind != json::Kind::String) {
            throw std::invalid_argument("manifestの設定値が文字列ではありません");
        }
        config.emplace(node.keys[index], node.values[index].text);
    }
    return config;
}

} /* anonymous namespace */

PipelineStep make_pipeline_step(std::string step, std::string component_id, std::string version,
                                std::map<std::string, std::string> config) {
    PipelineStep result;
    result.config_hash = best::compute_config_hash(config);
    result.step = std::move(step);
    result.component_id = std::move(component_id);
    result.version = std::move(version);
    result.config = std::move(config);
    return result;
}

void validate_manifest(const PipelineManifest& manifest) {
    if (manifest.schema_version != kPipelineManifestSchemaVersion) {
        throw std::invalid_argument("未対応のmanifest版です");
    }
    if (manifest.pipeline_id.empty()) {
        throw std::invalid_argument("pipeline_idが空です");
    }
    if (manifest.steps.size() != kStepOrder.size()) {
        throw std::invalid_argument("段階数がkStepOrderと一致しません");
    }
    for (std::size_t index = 0; index < kStepOrder.size(); ++index) {
        const PipelineStep& step = manifest.steps[index];
        if (step.step != kStepOrder[index]) {
            throw std::invalid_argument("段階の順序がkStepOrderと一致しません");
        }
        if (step.component_id.empty() || step.version.empty()) {
            throw std::invalid_argument("部品の識別子または版が空です: " + step.step);
        }
        if (step.config_hash != best::compute_config_hash(step.config)) {
            throw std::invalid_argument("config_hashが設定と一致しません: " + step.step);
        }
    }
    std::set<std::string> names;
    for (const DatasetRef& dataset : manifest.datasets) {
        if (dataset.name.empty() || dataset.reference.empty()) {
            throw std::invalid_argument("データ参照の名前または参照先が空です");
        }
        if (!names.insert(dataset.name).second) {
            throw std::invalid_argument("データ参照の名前が重複しています: " + dataset.name);
        }
    }
}

std::string to_manifest_json(const PipelineManifest& manifest) {
    validate_manifest(manifest);
    std::string out = "{";
    out += "\"schema_version\":" + std::to_string(manifest.schema_version);
    out += ",\"pipeline_id\":" + json_string(manifest.pipeline_id);
    out += ",\"seed\":" + std::to_string(manifest.seed);
    out += ",\"steps\":[";
    for (std::size_t index = 0; index < manifest.steps.size(); ++index) {
        const PipelineStep& step = manifest.steps[index];
        if (index > 0) {
            out += ",";
        }
        out += "{\"step\":" + json_string(step.step) + ",\"component_id\":" + json_string(step.component_id) +
               ",\"version\":" + json_string(step.version) + ",\"config\":" + config_to_json(step.config) +
               ",\"config_hash\":" + json_string(step.config_hash) + "}";
    }
    out += "],\"datasets\":[";
    for (std::size_t index = 0; index < manifest.datasets.size(); ++index) {
        const DatasetRef& dataset = manifest.datasets[index];
        if (index > 0) {
            out += ",";
        }
        out += "{\"name\":" + json_string(dataset.name) + ",\"reference\":" + json_string(dataset.reference) + "}";
    }
    out += "]}";
    return out;
}

PipelineManifest parse_manifest_json(std::string_view text) {
    json::Node root;
    try {
        root = json::parse(text);
    } catch (const json::ParseError& error) {
        throw std::invalid_argument(std::string("manifest JSONを解析できません: ") + error.what());
    }
    PipelineManifest manifest;
    const std::uint64_t version = uint_field(root, "schema_version");
    if (version != kPipelineManifestSchemaVersion) {
        throw std::invalid_argument("未対応のmanifest版です");
    }
    manifest.schema_version = static_cast<std::uint32_t>(version);
    manifest.pipeline_id = string_field(root, "pipeline_id");
    manifest.seed = uint_field(root, "seed");

    for (const json::Node& item : array_field(root, "steps").values) {
        PipelineStep step;
        step.step = string_field(item, "step");
        step.component_id = string_field(item, "component_id");
        step.version = string_field(item, "version");
        step.config = config_from_json(field(item, "config"));
        step.config_hash = string_field(item, "config_hash");
        manifest.steps.push_back(std::move(step));
    }
    for (const json::Node& item : array_field(root, "datasets").values) {
        DatasetRef dataset;
        dataset.name = string_field(item, "name");
        dataset.reference = string_field(item, "reference");
        manifest.datasets.push_back(std::move(dataset));
    }
    validate_manifest(manifest);
    return manifest;
}

void save_manifest(const std::filesystem::path& path, const PipelineManifest& manifest) {
    const std::string text = to_manifest_json(manifest);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error("manifestを書き込めません: " + path.string());
    }
    out << text;
    out.flush();
    if (!out) {
        throw std::runtime_error("manifestの書き込みに失敗しました: " + path.string());
    }
}

PipelineManifest load_manifest(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("manifestを読み込めません: " + path.string());
    }
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad()) {
        throw std::runtime_error("manifestの読み込みに失敗しました: " + path.string());
    }
    return parse_manifest_json(text);
}

} /* namespace kadoka::pipeline */
