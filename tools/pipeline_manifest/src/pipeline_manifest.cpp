#include "kadoka/pipeline/pipeline_manifest.hpp"

#include "kadoka/json/json_document.hpp"

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace kadoka::pipeline {
namespace {

namespace json = kadoka::shogi::json;

constexpr std::uint64_t kSchemaVersion = 1;
constexpr std::uint64_t kFnvOffsetBasis = 14695981039346656037ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;
constexpr std::string_view kHashPrefix = "fnv1a64:";
constexpr std::size_t kHashHexLength = 16;
constexpr std::size_t kJsonDepthLimit = 16;

// {
//   責務: [json_escape: 文字列をJSONの文字列リテラルの中身へ安全にエスケープする],
//   処理: [1: 引用符・バックスラッシュ・制御文字を置き換える] [2: それ以外のUTF-8バイトはそのまま残す],
//   引数: [text: エスケープする文字列],
//   戻り値: [escaped: エスケープ済みの文字列（前後の引用符は含まない）],
//   副作用: [なし]
// }
std::string json_escape(std::string_view text) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string escaped;
    escaped.reserve(text.size());
    for (const char ch : text) {
        const auto byte = static_cast<unsigned char>(ch);
        switch (ch) {
        case '"':
            escaped += "\\\"";
            break;
        case '\\':
            escaped += "\\\\";
            break;
        case '\n':
            escaped += "\\n";
            break;
        case '\r':
            escaped += "\\r";
            break;
        case '\t':
            escaped += "\\t";
            break;
        default:
            if (byte < 0x20) {
                // 制御文字は \u00XX の形で書く
                escaped += "\\u00";
                escaped += kHex[byte >> 4];
                escaped += kHex[byte & 0x0F];
            } else {
                escaped += ch;
            }
            break;
        }
    }
    return escaped;
}

// {
//   責務: [quoted: 文字列を引用符で囲んだJSON文字列にする],
//   処理: [1: json_escapeで中身をエスケープする] [2: 前後に引用符を付ける],
//   引数: [text: 囲む文字列],
//   戻り値: [quoted: JSONの文字列リテラル],
//   副作用: [なし]
// }
std::string quoted(std::string_view text) {
    return "\"" + json_escape(text) + "\"";
}

// {
//   責務: [require_object: JSON値がオブジェクトであることを確認する],
//   処理: [1: 種類を確認する] [2: 許可されないキーがあれば拒否する],
//   引数: [node: 検査する値] [allowed: 許可するキーの一覧] [where: エラーに含める場所の名前],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [オブジェクトでない、または未知のキーがあればinvalid_argument]
// }
void require_object(const json::Node& node, const std::vector<std::string>& allowed, const std::string& where) {
    if (node.kind != json::Kind::Object) {
        throw std::invalid_argument(where + " must be a JSON object");
    }
    for (const auto& key : node.keys) {
        bool known = false;
        for (const auto& name : allowed) {
            if (key == name) {
                known = true;
                break;
            }
        }
        if (!known) {
            throw std::invalid_argument(where + " has an unknown key: " + key);
        }
    }
}

// {
//   責務: [field: オブジェクトから必須のフィールドを取り出す],
//   処理: [1: キーを探す] [2: 無ければ拒否する],
//   引数: [node: 対象のオブジェクト] [key: 探すキー] [where: エラーに含める場所の名前],
//   戻り値: [value: 見つかった値],
//   副作用: [なし],
//   エラー: [キーが無ければinvalid_argument]
// }
const json::Node& field(const json::Node& node, const std::string& key, const std::string& where) {
    const json::Node* found = node.find(key);
    if (found == nullptr) {
        throw std::invalid_argument(where + " is missing required field: " + key);
    }
    return *found;
}

// {
//   責務: [string_field: 必須の文字列フィールドを取り出す],
//   処理: [1: フィールドを取り出す] [2: 文字列であることを確認する],
//   引数: [node: 対象のオブジェクト] [key: キー] [where: エラーに含める場所の名前],
//   戻り値: [text: 文字列の値],
//   副作用: [なし],
//   エラー: [文字列でなければinvalid_argument]
// }
std::string string_field(const json::Node& node, const std::string& key, const std::string& where) {
    const json::Node& value = field(node, key, where);
    if (value.kind != json::Kind::String) {
        throw std::invalid_argument(where + "." + key + " must be a string");
    }
    return value.text;
}

// {
//   責務: [uint_field: 必須の非負整数フィールドを取り出す],
//   処理: [1: フィールドを取り出す] [2: 10進の数字だけからなる字句を64bit整数へ変換する],
//   引数: [node: 対象のオブジェクト] [key: キー] [where: エラーに含める場所の名前],
//   戻り値: [number: 変換した値],
//   副作用: [なし],
//   エラー: [数値でない、または64bitを超えればinvalid_argument]
// }
std::uint64_t uint_field(const json::Node& node, const std::string& key, const std::string& where) {
    const json::Node& value = field(node, key, where);
    if (value.kind != json::Kind::Number || value.text.empty()) {
        throw std::invalid_argument(where + "." + key + " must be an unsigned integer");
    }
    std::uint64_t number = 0;
    const char* begin = value.text.data();
    const char* end = begin + value.text.size();
    const auto result = std::from_chars(begin, end, number);
    if (result.ec != std::errc() || result.ptr != end) {
        throw std::invalid_argument(where + "." + key + " must be an unsigned 64-bit integer");
    }
    return number;
}

// {
//   責務: [array_field: 必須の配列フィールドを取り出す],
//   処理: [1: フィールドを取り出す] [2: 配列であることを確認する],
//   引数: [node: 対象のオブジェクト] [key: キー] [where: エラーに含める場所の名前],
//   戻り値: [items: 配列の要素への参照],
//   副作用: [なし],
//   エラー: [配列でなければinvalid_argument]
// }
const std::vector<json::Node>& array_field(const json::Node& node, const std::string& key, const std::string& where) {
    const json::Node& value = field(node, key, where);
    if (value.kind != json::Kind::Array) {
        throw std::invalid_argument(where + "." + key + " must be an array");
    }
    return value.values;
}

// {
//   責務: [is_config_hash: 設定ハッシュの形式（接頭辞と16桁の小文字16進）を判定する],
//   処理: [1: 接頭辞を確認する] [2: 残りが16桁の小文字16進であるか確認する],
//   引数: [value: 判定する文字列],
//   戻り値: [valid: 形式が正しければtrue],
//   副作用: [なし]
// }
bool is_config_hash(std::string_view value) {
    if (value.size() != kHashPrefix.size() + kHashHexLength || value.substr(0, kHashPrefix.size()) != kHashPrefix) {
        return false;
    }
    for (const char ch : value.substr(kHashPrefix.size())) {
        const bool digit = ch >= '0' && ch <= '9';
        const bool lower = ch >= 'a' && ch <= 'f';
        if (!digit && !lower) {
            return false;
        }
    }
    return true;
}

// {
//   責務: [step_record_json: 1工程の実行記録をJSON文字列にする],
//   処理: [1: キーの順序を固定して書く],
//   引数: [record: 工程の実行記録],
//   戻り値: [json: JSONオブジェクトの文字列],
//   副作用: [なし]
// }
std::string step_record_json(const StepRecord& record) {
    return "{\"step\":" + quoted(record.step) + ",\"component_id\":" + quoted(record.component_id) +
           ",\"config_hash\":" + quoted(record.config_hash) + ",\"input_digest\":" + quoted(record.input_digest) +
           ",\"output_digest\":" + quoted(record.output_digest) + "}";
}

} // namespace

// {
//   責務: [canonical_step_names: パイプラインの固定順を返す],
//   処理: [1: 工程名の一覧を返す],
//   引数: [],
//   戻り値: [names: parser, preprocess, split, trainer, selectorの順],
//   副作用: [なし]
// }
const std::vector<std::string>& canonical_step_names() {
    static const std::vector<std::string> names = {"parser", "preprocess", "split", "trainer", "selector"};
    return names;
}

// {
//   責務: [config_hash_of: 正規化された設定テキストから設定ハッシュを作る],
//   処理: [1: FNV-1a 64 bitを計算する] [2: 接頭辞と16桁の16進を連結する],
//   引数: [canonical_text: 正規化済みの設定テキスト],
//   戻り値: [hash: fnv1a64:で始まる設定ハッシュ],
//   副作用: [なし],
//   補足: [仮の値（#67）。SHA-256へ置換する予定]
// }
std::string config_hash_of(std::string_view canonical_text) {
    std::uint64_t hash = kFnvOffsetBasis;
    for (const char ch : canonical_text) {
        hash ^= static_cast<unsigned char>(ch);
        hash *= kFnvPrime;
    }
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(kHashPrefix);
    for (int shift = 60; shift >= 0; shift -= 4) {
        out += kHex[(hash >> shift) & 0x0F];
    }
    return out;
}

// {
//   責務: [validate_manifest: 再実行に使えるマニフェストの整合性を検査する],
//   処理: [1: schema_versionを確認する] [2: 工程を固定順で過不足なく確認する] [3: 設定ハッシュの形式を確認する]
//        [4: データセット参照の空と重複を確認する],
//   引数: [manifest: 検査するマニフェスト],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不整合があればinvalid_argument]
// }
void validate_manifest(const PipelineManifest& manifest) {
    if (manifest.schema_version != kSchemaVersion) {
        throw std::invalid_argument("unsupported schema_version");
    }
    const auto& names = canonical_step_names();
    if (manifest.steps.size() != names.size()) {
        throw std::invalid_argument("steps must contain every pipeline step exactly once");
    }
    for (std::size_t index = 0; index < names.size(); ++index) {
        const ComponentRef& step = manifest.steps[index];
        if (step.step != names[index]) {
            throw std::invalid_argument("steps must follow the order parser, preprocess, split, trainer, selector");
        }
        if (step.component_id.empty() || step.version.empty()) {
            throw std::invalid_argument("component_id and version must not be empty: " + step.step);
        }
        if (!is_config_hash(step.config_hash)) {
            throw std::invalid_argument("config_hash has an invalid format: " + step.step);
        }
    }
    if (manifest.dataset_refs.empty()) {
        throw std::invalid_argument("dataset_refs must not be empty");
    }
    std::set<std::string> seen;
    for (const DatasetRef& ref : manifest.dataset_refs) {
        if (ref.dataset_id.empty() || ref.dataset_revision.empty()) {
            throw std::invalid_argument("dataset_id and dataset_revision must not be empty");
        }
        if (!seen.insert(ref.dataset_id).second) {
            throw std::invalid_argument("duplicate dataset_id: " + ref.dataset_id);
        }
    }
}

// {
//   責務: [to_json: マニフェストを決定的なJSON文字列にする],
//   処理: [1: 検査する] [2: キーの順序を固定して書く],
//   引数: [manifest: 直列化するマニフェスト],
//   戻り値: [json: 改行と余分な空白を含まないJSON文字列],
//   副作用: [なし],
//   エラー: [検査に失敗すればinvalid_argument]
// }
std::string to_json(const PipelineManifest& manifest) {
    validate_manifest(manifest);
    std::string out = "{\"schema_version\":" + std::to_string(manifest.schema_version) +
                      ",\"seed\":" + std::to_string(manifest.seed) + ",\"steps\":[";
    for (std::size_t index = 0; index < manifest.steps.size(); ++index) {
        const ComponentRef& step = manifest.steps[index];
        if (index > 0) {
            out += ',';
        }
        out += "{\"step\":" + quoted(step.step) + ",\"component_id\":" + quoted(step.component_id) +
               ",\"version\":" + quoted(step.version) + ",\"config_hash\":" + quoted(step.config_hash) + "}";
    }
    out += "],\"dataset_refs\":[";
    for (std::size_t index = 0; index < manifest.dataset_refs.size(); ++index) {
        const DatasetRef& ref = manifest.dataset_refs[index];
        if (index > 0) {
            out += ',';
        }
        out +=
            "{\"dataset_id\":" + quoted(ref.dataset_id) + ",\"dataset_revision\":" + quoted(ref.dataset_revision) + "}";
    }
    out += "]}";
    return out;
}

// {
//   責務: [parse_manifest: JSON文字列からマニフェストを読み取り検査する],
//   処理: [1: JSONとして解析する] [2: 許可されたキーと型を確認する] [3: validate_manifestで検査する],
//   引数: [text: マニフェストのJSON文字列],
//   戻り値: [manifest: 読み取ったマニフェスト],
//   副作用: [なし],
//   エラー: [構文・型・整合性の誤りはinvalid_argument]
// }
PipelineManifest parse_manifest(std::string_view text) {
    json::ParseOptions options;
    options.max_depth = kJsonDepthLimit;
    json::Node root;
    try {
        root = json::parse(text, options);
    } catch (const json::ParseError& error) {
        throw std::invalid_argument(std::string("manifest is not valid JSON: ") + error.what());
    }
    require_object(root, {"schema_version", "seed", "steps", "dataset_refs"}, "manifest");

    PipelineManifest manifest;
    manifest.schema_version = uint_field(root, "schema_version", "manifest");
    manifest.seed = uint_field(root, "seed", "manifest");

    for (const json::Node& item : array_field(root, "steps", "manifest")) {
        require_object(item, {"step", "component_id", "version", "config_hash"}, "steps[]");
        ComponentRef step;
        step.step = string_field(item, "step", "steps[]");
        step.component_id = string_field(item, "component_id", "steps[]");
        step.version = string_field(item, "version", "steps[]");
        step.config_hash = string_field(item, "config_hash", "steps[]");
        manifest.steps.push_back(std::move(step));
    }
    for (const json::Node& item : array_field(root, "dataset_refs", "manifest")) {
        require_object(item, {"dataset_id", "dataset_revision"}, "dataset_refs[]");
        DatasetRef ref;
        ref.dataset_id = string_field(item, "dataset_id", "dataset_refs[]");
        ref.dataset_revision = string_field(item, "dataset_revision", "dataset_refs[]");
        manifest.dataset_refs.push_back(std::move(ref));
    }
    validate_manifest(manifest);
    return manifest;
}

// {
//   責務: [save_manifest: マニフェストをファイルへ保存する],
//   処理: [1: to_jsonで文字列にする] [2: 指定パスへ書き出す],
//   引数: [path: 保存先のパス] [manifest: 保存するマニフェスト],
//   戻り値: [],
//   副作用: [指定パスのファイルを上書きする],
//   エラー: [書き込みに失敗すればruntime_error]
// }
void save_manifest(const std::string& path, const PipelineManifest& manifest) {
    const std::string text = to_json(manifest) + "\n";
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error("cannot open manifest for writing: " + path);
    }
    out << text;
    out.flush();
    if (!out) {
        throw std::runtime_error("failed to write manifest: " + path);
    }
}

// {
//   責務: [load_manifest: ファイルからマニフェストを読み込む],
//   処理: [1: ファイル全体を読む] [2: parse_manifestで解析・検査する],
//   引数: [path: 読み込むファイルのパス],
//   戻り値: [manifest: 読み込んだマニフェスト],
//   副作用: [ファイルを読む],
//   エラー: [読み込みに失敗すればruntime_error、内容の誤りはinvalid_argument]
// }
PipelineManifest load_manifest(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("cannot open manifest: " + path);
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    if (in.bad()) {
        throw std::runtime_error("failed to read manifest: " + path);
    }
    return parse_manifest(buffer.str());
}

// {
//   責務: [run_sequential: マニフェストの工程を固定順に1つずつ実行する],
//   処理: [1: マニフェストを検査しダイジェストを計算する] [2: 工程順に対応するハンドラを呼ぶ]
//        [3: 直前の出力を次の入力として連鎖させる] [4: 実行記録を返す],
//   引数: [manifest: 実行するマニフェスト] [handlers: 工程名からハンドラへの対応],
//   戻り値: [record: 工程ごとの実行記録と最終ダイジェスト],
//   副作用: [ハンドラの副作用に従う],
//   エラー: [検査失敗・ハンドラ未登録はinvalid_argument、空の出力ダイジェストはruntime_error],
//   補足: [各工程の実装は未実装（依存: #11 #41 #42 #43 #44）。呼び出し側がハンドラを差し込む]
// }
RunRecord run_sequential(const PipelineManifest& manifest, const std::map<std::string, StepHandler>& handlers) {
    RunRecord record;
    record.manifest_digest = config_hash_of(to_json(manifest));
    std::string previous = record.manifest_digest;
    for (const ComponentRef& step : manifest.steps) {
        const auto found = handlers.find(step.step);
        if (found == handlers.end()) {
            throw std::invalid_argument("no handler is registered for step: " + step.step);
        }
        StepContext context;
        context.step = step.step;
        context.component_id = step.component_id;
        context.config_hash = step.config_hash;
        context.seed = manifest.seed;
        context.input_digest = previous;

        const StepResult result = found->second(context);
        if (result.output_digest.empty()) {
            throw std::runtime_error("step returned an empty output_digest: " + step.step);
        }
        StepRecord entry;
        entry.step = step.step;
        entry.component_id = step.component_id;
        entry.config_hash = step.config_hash;
        entry.input_digest = previous;
        entry.output_digest = result.output_digest;
        record.steps.push_back(std::move(entry));
        previous = result.output_digest;
    }
    record.final_digest = previous;
    return record;
}

// {
//   責務: [run_record_to_json: 実行記録を決定的なJSON文字列にする],
//   処理: [1: キーの順序を固定して書く] [2: 工程の記録を順に並べる],
//   引数: [record: 実行記録],
//   戻り値: [json: 改行を含まないJSON文字列],
//   副作用: [なし]
// }
std::string run_record_to_json(const RunRecord& record) {
    std::string out = "{\"manifest_digest\":" + quoted(record.manifest_digest) + ",\"steps\":[";
    for (std::size_t index = 0; index < record.steps.size(); ++index) {
        if (index > 0) {
            out += ',';
        }
        out += step_record_json(record.steps[index]);
    }
    out += "],\"final_digest\":" + quoted(record.final_digest) + "}";
    return out;
}

} // namespace kadoka::pipeline
