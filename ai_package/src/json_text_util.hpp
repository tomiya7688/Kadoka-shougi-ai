#pragma once

#include <string>
#include <string_view>

namespace kadoka::shogi::ai_package {

/*
{
  "責務": {
    "is_control_byte": "1バイトが制御文字（0x00-0x1Fと0x7F）かを判定する"
  },
  "引数": {
    "c": "判定する文字"
  },
  "戻り値": {
    "is_control": "制御文字なら真"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
inline bool is_control_byte(char c) noexcept {
    const auto value = static_cast<unsigned char>(c);
    return value < 0x20U || value == 0x7FU;
}

/*
{
  "責務": {
    "contains_control_byte": "文字列に制御文字（0x00-0x1Fと0x7F）が含まれるかを判定する"
  },
  "引数": {
    "text": "判定する文字列"
  },
  "戻り値": {
    "contains": "1つでも制御文字があれば真"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
inline bool contains_control_byte(std::string_view text) noexcept {
    for (const char c : text) {
        if (is_control_byte(c)) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": {
    "append_json_escaped": "文字列をJSON文字列の中身（引用符を除く）として追加する"
  },
  "処理": [
    "引用符・バックスラッシュ・\\b・\\f・\\n・\\r・\\t は短い表記にする",
    "その他の0x20未満の制御文字は \\u00XX の形にする",
    "それ以外のバイトはそのまま追加する"
  ],
  "引数": {
    "out": "追加先の文字列",
    "value": "変換する文字列"
  },
  "副作用": {
    "out への追記": "引数 out の末尾に変換結果を追加する"
  }
}
*/
inline void append_json_escaped(std::string& out, std::string_view value) {
    // 16進の桁を表す文字列。\\u00XX の下位2桁の変換に使う
    static constexpr char hex[] = "0123456789abcdef";
    for (const char ch : value) {
        const auto byte = static_cast<unsigned char>(ch);
        switch (ch) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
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
            if (byte < 0x20U) {
                out += "\\u00";
                out.push_back(hex[(byte >> 4U) & 0xFU]);
                out.push_back(hex[byte & 0xFU]);
            } else {
                out.push_back(ch);
            }
        }
    }
}

} // namespace kadoka::shogi::ai_package
