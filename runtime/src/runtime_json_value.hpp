#ifndef KADOKA_SHOGI_RUNTIME_SRC_RUNTIME_JSON_VALUE_HPP
#define KADOKA_SHOGI_RUNTIME_SRC_RUNTIME_JSON_VALUE_HPP

#include "kadoka/json/json_document.hpp"

#include <cstddef>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::runtime::internal_json {

/*
{
  "責務": "runtime の JSON 読み取りで使う値の型。game_history と player_api が共有する",
  "フィールド": {
    "kind": "値の種類",
    "boolean": "真偽値（Boolean のとき）",
    "text": "文字列、または数値の原文（String と Number のとき）",
    "object": "キーから値への対応（Object のとき）",
    "array": "要素（Array のとき）"
  },
  "補足": "Object は std::map に入れるため、キーの順序は辞書順になる"
}
*/
struct JsonValue {
    enum class Kind {
        Null,
        Boolean,
        Number,
        String,
        Object,
        Array,
    };

    Kind kind{Kind::Null};
    bool boolean{false};
    std::string text{};
    std::map<std::string, JsonValue> object{};
    std::vector<JsonValue> array{};
};

/*
{
  "責務": "共通JSONコアの解析結果を、runtime の JsonValue へ変換する",
  "引数": {
    "node": "共通コアが返した解析結果"
  },
  "戻り値": {
    "value": "同じ内容の JsonValue"
  },
  "補足": "Object のキーと値は、共通コアの同じ添字の対応を std::map に入れ替える。キーの重複は共通コアが解析時に拒否済み"
}
*/
inline JsonValue to_json_value(const kadoka::shogi::json::Node& node) {
    JsonValue value;
    switch (node.kind) {
    case kadoka::shogi::json::Kind::Null:
        value.kind = JsonValue::Kind::Null;
        break;
    case kadoka::shogi::json::Kind::Boolean:
        value.kind = JsonValue::Kind::Boolean;
        value.boolean = node.boolean;
        break;
    case kadoka::shogi::json::Kind::Number:
        value.kind = JsonValue::Kind::Number;
        value.text = node.text;
        break;
    case kadoka::shogi::json::Kind::String:
        value.kind = JsonValue::Kind::String;
        value.text = node.text;
        break;
    case kadoka::shogi::json::Kind::Array:
        value.kind = JsonValue::Kind::Array;
        value.array.reserve(node.values.size());
        for (const auto& child : node.values) {
            value.array.push_back(to_json_value(child));
        }
        break;
    case kadoka::shogi::json::Kind::Object:
        value.kind = JsonValue::Kind::Object;
        for (std::size_t index = 0; index < node.keys.size(); ++index) {
            value.object.emplace(node.keys[index], to_json_value(node.values[index]));
        }
        break;
    }
    return value;
}

/*
{
  "責務": "UTF-8のJSON文字列を共通コアで読み、runtime の JsonValue として返す",
  "引数": {
    "input": "解析する文字列"
  },
  "戻り値": {
    "value": "解析した JsonValue"
  },
  "エラー": {
    "std::invalid_argument": "構文が不正、入れ子が64を超える、末尾に余分な文字がある、またはキーが重複する。メッセージは従来どおり 'invalid JSON at byte N: 理由' の形式"
  },
  "補足": "入れ子の上限は共通コアの既定値と同じ64。旧パーサには上限がなかったため、深い入力の扱いだけが変わる"
}
*/
inline JsonValue parse_json_value(std::string_view input) {
    kadoka::shogi::json::ParseOptions options;
    options.max_depth = 64;
    try {
        return to_json_value(kadoka::shogi::json::parse(input, options));
    } catch (const kadoka::shogi::json::ParseError& error) {
        throw std::invalid_argument("invalid JSON at byte " + std::to_string(error.offset()) + ": " + error.message());
    }
}

} // namespace kadoka::shogi::runtime::internal_json

#endif // KADOKA_SHOGI_RUNTIME_SRC_RUNTIME_JSON_VALUE_HPP
