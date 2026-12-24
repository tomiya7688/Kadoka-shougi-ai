#include "kadoka/specialty/specialty_config.hpp"

#include "kadoka/json/json_document.hpp"
#include "kadoka/specialty/telemetry.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <initializer_list>
#include <stdexcept>
#include <string>

namespace kadoka::specialty {
namespace {

using kadoka::shogi::json::Kind;
using kadoka::shogi::json::Node;

// FNV-1a 64bit の定数
constexpr std::uint64_t kFnvOffsetBasis = 14695981039346656037ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

// objective_id の最大長
constexpr std::size_t kMaxObjectiveIdLength = 64;

// objective_version の上限（これを超える版は設定として拒否する）
constexpr long long kMaxObjectiveVersion = 1000000;

// {
//   責務: [preset_name: preset の正規の名前を返す],
//   処理: [1: 列挙値に対応する文字列を選ぶ],
//   引数: [preset: 対象の preset],
//   戻り値: [name: "pure" または "integrated"],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string_view preset_name(SpecialtyPreset preset) {
    return preset == SpecialtyPreset::Pure ? "pure" : "integrated";
}

// {
//   責務: [format_double: 有限の倍精度を、JSONの数値として読める一意な表記にする],
//   処理: [1: %.17g で書式化する],
//   引数: [value: 有限の値],
//   戻り値: [text: 数値の文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string format_double(double value) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return buffer;
}

// {
//   責務: [require_finite_number: JSONの数値ノードを有限の倍精度として読む],
//   処理: [1: 数値の型か確かめる] [2: 字句を倍精度に変換する] [3: 有限かつ全体を読めたか確かめる],
//   引数: [node: 数値ノード] [name: エラー表示用のキー名],
//   戻り値: [value: 有限の倍精度],
//   副作用: [なし],
//   エラー: [数値でない・非有限は invalid_argument]
// }
double require_finite_number(const Node& node, std::string_view name) {
    if (node.kind != Kind::Number)
        throw std::invalid_argument("specialty config: " + std::string(name) + " must be a number");
    char* end = nullptr;
    const double value = std::strtod(node.text.c_str(), &end);
    if (end == node.text.c_str() || *end != '\0' || !std::isfinite(value))
        throw std::invalid_argument("specialty config: " + std::string(name) + " must be a finite number");
    return value;
}

// {
//   責務: [reject_unknown_keys: オブジェクトに許可されていないキーがないか確かめる],
//   処理: [1: 各キーが許可一覧にあるか調べる],
//   引数: [object: 検査するオブジェクト] [allowed: 許可するキー] [where: エラー表示用の場所名],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [未知のキーは invalid_argument]
// }
void reject_unknown_keys(const Node& object, std::initializer_list<std::string_view> allowed, std::string_view where) {
    for (const std::string& key : object.keys) {
        const bool known = std::find(allowed.begin(), allowed.end(), std::string_view(key)) != allowed.end();
        if (!known)
            throw std::invalid_argument("specialty config: unknown key in " + std::string(where) + ": " + key);
    }
}

// {
//   責務: [params_from_node: params オブジェクトを正規化したパラメータ列にする],
//   処理: [1: 値がスカラーか確かめる] [2: 値を正規化したJSON表記にする] [3: key の昇順に並べる],
//   引数: [node: params のオブジェクトノード],
//   戻り値: [params: 昇順のパラメータ列],
//   副作用: [なし],
//   エラー: [配列・オブジェクト・空のキーは invalid_argument]
// }
std::vector<SpecialtyParam> params_from_node(const Node& node) {
    if (node.kind != Kind::Object)
        throw std::invalid_argument("specialty config: params must be an object");
    std::vector<SpecialtyParam> params;
    for (std::size_t index = 0; index < node.keys.size(); ++index) {
        const std::string& key = node.keys[index];
        const Node& value = node.values[index];
        if (key.empty())
            throw std::invalid_argument("specialty config: param key must not be empty");
        std::string json_value;
        switch (value.kind) {
        case Kind::Null:
            json_value = "null";
            break;
        case Kind::Boolean:
            json_value = value.boolean ? "true" : "false";
            break;
        case Kind::Number:
            json_value = format_double(require_finite_number(value, "param " + key));
            break;
        case Kind::String:
            json_value = json_quote(value.text);
            break;
        case Kind::Array:
        case Kind::Object:
            throw std::invalid_argument("specialty config: param values must be scalar: " + key);
        }
        params.push_back(SpecialtyParam{key, json_value});
    }
    std::sort(params.begin(), params.end(),
              [](const SpecialtyParam& a, const SpecialtyParam& b) { return a.key < b.key; });
    return params;
}

} // namespace

// {
//   責務: [parse_specialty_config: 設定JSONを解析し、検査済みの SpecialtyConfig にする],
//   処理: [1: JSONを解析する] [2: 最上位と specialty のキーを検査する] [3: objective_id・版・preset・weight を検査する] [4: params を正規化する],
//   引数: [json_text: 設定JSONの文字列],
//   戻り値: [config: 検査済みの設定],
//   副作用: [なし],
//   エラー: [JSON不正・未知のキー・型不一致・範囲外・未知のpresetは invalid_argument]
// }
SpecialtyConfig parse_specialty_config(std::string_view json_text) {
    Node root;
    try {
        root = kadoka::shogi::json::parse(json_text);
    } catch (const std::exception& error) {
        throw std::invalid_argument(std::string("specialty config: invalid JSON: ") + error.what());
    }
    if (root.kind != Kind::Object)
        throw std::invalid_argument("specialty config: top level must be an object");
    reject_unknown_keys(root, {"specialty"}, "top level");
    const Node* section = root.find("specialty");
    if (section == nullptr || section->kind != Kind::Object)
        throw std::invalid_argument("specialty config: specialty must be an object");
    reject_unknown_keys(*section, {"objective_id", "objective_version", "preset", "weight", "params"}, "specialty");

    SpecialtyConfig config;

    const Node* id = section->find("objective_id");
    if (id == nullptr || id->kind != Kind::String)
        throw std::invalid_argument("specialty config: objective_id must be a string");
    const std::string& objective_id = id->text;
    const bool id_ok = !objective_id.empty() && objective_id.size() <= kMaxObjectiveIdLength &&
                       objective_id[0] >= 'a' && objective_id[0] <= 'z' &&
                       std::all_of(objective_id.begin(), objective_id.end(), [](char ch) {
                           return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_';
                       });
    if (!id_ok)
        throw std::invalid_argument("specialty config: objective_id has an invalid form");
    config.objective_id = objective_id;

    const Node* version = section->find("objective_version");
    if (version == nullptr || version->kind != Kind::Number)
        throw std::invalid_argument("specialty config: objective_version must be an integer");
    const std::string& version_text = version->text;
    const bool digits_only = !version_text.empty() && std::all_of(version_text.begin(), version_text.end(),
                                                                  [](char ch) { return ch >= '0' && ch <= '9'; });
    if (!digits_only)
        throw std::invalid_argument("specialty config: objective_version must be an integer");
    const long long parsed_version = std::strtoll(version_text.c_str(), nullptr, 10);
    if (parsed_version < 1 || parsed_version > kMaxObjectiveVersion)
        throw std::invalid_argument("specialty config: objective_version is out of range");
    config.objective_version = static_cast<int>(parsed_version);

    const Node* preset = section->find("preset");
    if (preset == nullptr || preset->kind != Kind::String)
        throw std::invalid_argument("specialty config: preset must be a string");
    if (preset->text == "pure")
        config.preset = SpecialtyPreset::Pure;
    else if (preset->text == "integrated")
        config.preset = SpecialtyPreset::Integrated;
    else
        throw std::invalid_argument("specialty config: preset must be \"pure\" or \"integrated\"");

    const Node* weight = section->find("weight");
    if (weight == nullptr)
        throw std::invalid_argument("specialty config: weight is required");
    config.weight = require_finite_number(*weight, "weight");
    if (config.weight < 0.0)
        throw std::invalid_argument("specialty config: weight must be non-negative");

    if (const Node* params = section->find("params"); params != nullptr)
        config.params = params_from_node(*params);

    return config;
}

// {
//   責務: [canonical_specialty_config: 設定を一意な正規化JSON文字列にする],
//   処理: [1: キーを固定順に並べる] [2: params を key の昇順に並べる] [3: 数値を %.17g にする],
//   引数: [config: 正規化する設定],
//   戻り値: [text: 正規化したJSON文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string canonical_specialty_config(const SpecialtyConfig& config) {
    // 呼び出し側が順序を崩していても同じ文字列になるよう、コピーを昇順に並べる
    std::vector<SpecialtyParam> params = config.params;
    std::sort(params.begin(), params.end(),
              [](const SpecialtyParam& a, const SpecialtyParam& b) { return a.key < b.key; });

    std::string out = "{\"objective_id\":" + json_quote(config.objective_id) +
                      ",\"objective_version\":" + std::to_string(config.objective_version) + ",\"params\":{";
    for (std::size_t index = 0; index < params.size(); ++index) {
        if (index > 0)
            out += ",";
        out += json_quote(params[index].key) + ":" + params[index].json_value;
    }
    out +=
        "},\"preset\":" + json_quote(preset_name(config.preset)) + ",\"weight\":" + format_double(config.weight) + "}";
    return out;
}

// {
//   責務: [fnv1a64: バイト列のFNV-1a 64bitハッシュを計算する],
//   処理: [1: offset basis から始める] [2: 各バイトを XOR して prime を掛ける],
//   引数: [bytes: ハッシュするバイト列],
//   戻り値: [hash: 64bitのハッシュ値],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t fnv1a64(std::string_view bytes) noexcept {
    std::uint64_t hash = kFnvOffsetBasis;
    for (const char ch : bytes) {
        hash ^= static_cast<unsigned char>(ch);
        hash *= kFnvPrime;
    }
    return hash;
}

// {
//   責務: [specialty_config_hash: 正規化した設定文字列のFNV-1a 64bitを config hash として返す],
//   処理: [1: canonical_specialty_config で正規化する] [2: fnv1a64 でハッシュする],
//   引数: [config: 対象の設定],
//   戻り値: [hash: config hash],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t specialty_config_hash(const SpecialtyConfig& config) {
    return fnv1a64(canonical_specialty_config(config));
}

} // namespace kadoka::specialty
