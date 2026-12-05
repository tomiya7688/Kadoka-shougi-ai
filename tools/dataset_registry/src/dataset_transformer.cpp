#include "kadoka/dataset/dataset_transformer.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace kadoka::dataset {
namespace {

// ダイジェスト対象を他の直列化形式と区別するためのマジック文字列。
constexpr std::string_view kSnapshotMagic = "kadoka.dataset_snapshot.v1\n";

// レコードキーの最大バイト数。ダイジェストと保存先の両方で長さを抑える。
constexpr std::size_t kMaxKeyBytes = 256;

// 変換器IDの最大長。
constexpr std::size_t kMaxTransformerIdBytes = 64;

// 変換器版の最大長。
constexpr std::size_t kMaxTransformerVersionBytes = 32;

// Dataset IDの最大長。
constexpr std::size_t kMaxDatasetIdBytes = 128;

// JSONの入れ子の上限。想定外の深い入力で再帰が溢れないようにする。
constexpr int kMaxJsonDepth = 16;

// SHA-256の定数K。各ラウンドで使う。
constexpr std::array<std::uint32_t, 64> kSha256Constants = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U};

/*
{
  "責務": {
    "rotate_right": "32ビット値を指定ビット数だけ右へ回転する"
  },
  "処理": [
    "右シフトと左シフトを合成して回転結果を返す"
  ],
  "引数": {
    "value": "回転する値",
    "bits": "回転量（1から31）"
  },
  "戻り値": {
    "rotated": "回転後の値"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "なし": "bitsが範囲外の場合の検査は呼び出し側の定数で保証する"
  }
}
*/
std::uint32_t rotate_right(std::uint32_t value, unsigned bits) {
    return (value >> bits) | (value << (32U - bits));
}

} // namespace

/*
{
  "責務": {
    "sha256_hex": "バイト列のSHA-256を小文字16進64桁で返す"
  },
  "処理": [
    "メッセージ末尾に1ビットと0の詰め物とビット長を付加して64バイトの倍数にする",
    "各64バイトブロックのメッセージスケジュールを作る",
    "64ラウンドの圧縮関数で状態を更新する",
    "状態の8語を16進数に展開する"
  ],
  "引数": {
    "data": "ハッシュ対象のバイト列"
  },
  "戻り値": {
    "digest": "小文字16進64桁のSHA-256"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
std::string sha256_hex(std::string_view data) {
    // 初期ハッシュ値（平方根の小数部由来）
    std::array<std::uint32_t, 8> state = {0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
                                          0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U};

    // 詰め物: 0x80 の後に0を足して長さを 56 mod 64 にし、最後に64ビットのビット長を置く
    std::string message(data);
    const std::uint64_t bit_length = static_cast<std::uint64_t>(data.size()) * 8U;
    message.push_back(static_cast<char>(0x80));
    while (message.size() % 64 != 56) {
        message.push_back('\0');
    }
    for (int shift = 56; shift >= 0; shift -= 8) {
        message.push_back(static_cast<char>((bit_length >> shift) & 0xFFU));
    }

    for (std::size_t block = 0; block < message.size(); block += 64) {
        // メッセージスケジュール（ブロックを big-endian の32ビット語16個として読む）
        std::array<std::uint32_t, 64> w{};
        for (std::size_t i = 0; i < 16; ++i) {
            const std::size_t at = block + 4 * i;
            w[i] = (static_cast<std::uint32_t>(static_cast<unsigned char>(message[at])) << 24) |
                   (static_cast<std::uint32_t>(static_cast<unsigned char>(message[at + 1])) << 16) |
                   (static_cast<std::uint32_t>(static_cast<unsigned char>(message[at + 2])) << 8) |
                   static_cast<std::uint32_t>(static_cast<unsigned char>(message[at + 3]));
        }
        for (std::size_t i = 16; i < 64; ++i) {
            const std::uint32_t s0 = rotate_right(w[i - 15], 7) ^ rotate_right(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = rotate_right(w[i - 2], 17) ^ rotate_right(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }

        // 作業変数 a..h を状態からコピーし、64ラウンド回す
        std::array<std::uint32_t, 8> v = state;
        for (std::size_t i = 0; i < 64; ++i) {
            const std::uint32_t big_s1 = rotate_right(v[4], 6) ^ rotate_right(v[4], 11) ^ rotate_right(v[4], 25);
            const std::uint32_t choice = (v[4] & v[5]) ^ (~v[4] & v[6]);
            const std::uint32_t temp1 = v[7] + big_s1 + choice + kSha256Constants[i] + w[i];
            const std::uint32_t big_s0 = rotate_right(v[0], 2) ^ rotate_right(v[0], 13) ^ rotate_right(v[0], 22);
            const std::uint32_t majority = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
            const std::uint32_t temp2 = big_s0 + majority;
            v[7] = v[6];
            v[6] = v[5];
            v[5] = v[4];
            v[4] = v[3] + temp1;
            v[3] = v[2];
            v[2] = v[1];
            v[1] = v[0];
            v[0] = temp1 + temp2;
        }
        // ブロックの結果を状態へ加算する
        for (std::size_t k = 0; k < 8; ++k) {
            state[k] += v[k];
        }
    }

    // 状態を big-endian の16進数64桁へ展開する
    constexpr char kDigits[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(64);
    for (std::uint32_t word : state) {
        for (int shift = 28; shift >= 0; shift -= 4) {
            hex.push_back(kDigits[(word >> shift) & 0xFU]);
        }
    }
    return hex;
}

namespace {

/*
{
  "責務": {
    "is_known_role": "用途の値が定義済みの4用途のいずれかかを判定する"
  },
  "処理": [
    "列挙値を最大の既知値と比較する"
  ],
  "引数": {
    "role": "判定する用途"
  },
  "戻り値": {
    "known": "既知の用途ならtrue"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "なし": "未知の値はfalseを返す"
  }
}
*/
bool is_known_role(DatasetRole role) {
    return static_cast<std::uint8_t>(role) <= static_cast<std::uint8_t>(DatasetRole::league_eval);
}

/*
{
  "責務": {
    "role_name": "用途を直列化に使う安定した英語名へ変換する"
  },
  "処理": [
    "用途の値を名前に対応付ける"
  ],
  "引数": {
    "role": "変換する用途"
  },
  "戻り値": {
    "name": "用途名"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "std::invalid_argument": "既知でない用途の場合"
  }
}
*/
std::string_view role_name(DatasetRole role) {
    switch (role) {
    case DatasetRole::training:
        return "training";
    case DatasetRole::validation:
        return "validation";
    case DatasetRole::benchmark:
        return "benchmark";
    case DatasetRole::league_eval:
        return "league_eval";
    }
    throw std::invalid_argument("未知のDatasetRoleです");
}

/*
{
  "責務": {
    "all_roles": "全4用途を宣言順に返す"
  },
  "処理": [
    "既知の用途を順に集める"
  ],
  "引数": {},
  "戻り値": {
    "roles": "training, validation, benchmark, league_eval の順"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
std::vector<DatasetRole> all_roles() {
    return {DatasetRole::training, DatasetRole::validation, DatasetRole::benchmark, DatasetRole::league_eval};
}

/*
{
  "責務": {
    "append_u64": "64ビット値を8バイトのビッグエンディアンとして追加する"
  },
  "処理": [
    "上位バイトから順に1バイトずつ追加する"
  ],
  "引数": {
    "out": "追加先のバッファ",
    "value": "追加する値"
  },
  "戻り値": {},
  "副作用": {
    "out": "末尾に8バイト追加する"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
void append_u64(std::string& out, std::uint64_t value) {
    for (int shift = 56; shift >= 0; shift -= 8) {
        out.push_back(static_cast<char>((value >> shift) & 0xFFU));
    }
}

/*
{
  "責務": {
    "append_string": "文字列を長さ接頭辞付きで追加し、連結時の曖昧さを防ぐ"
  },
  "処理": [
    "バイト長を64ビットで追加する",
    "文字列本体を追加する"
  ],
  "引数": {
    "out": "追加先のバッファ",
    "value": "追加する文字列"
  },
  "戻り値": {},
  "副作用": {
    "out": "長さと本体を末尾に追加する"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
void append_string(std::string& out, std::string_view value) {
    append_u64(out, value.size());
    out.append(value);
}

/*
{
  "責務": {
    "has_control_character": "文字列に制御文字（0x00から0x1F、0x7F）が含まれるかを判定する"
  },
  "処理": [
    "各バイトが制御文字範囲にないかを走査する"
  ],
  "引数": {
    "value": "判定する文字列"
  },
  "戻り値": {
    "found": "制御文字を含む場合true"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
bool has_control_character(std::string_view value) {
    return std::any_of(value.begin(), value.end(), [](char c) {
        const auto byte = static_cast<unsigned char>(c);
        return byte < 0x20U || byte == 0x7FU;
    });
}

/*
{
  "責務": {
    "is_lower_hex64": "文字列が小文字16進64桁かを判定する（SHA-256の表記）"
  },
  "処理": [
    "長さが64であることを確認する",
    "各文字が0-9a-fであることを確認する"
  ],
  "引数": {
    "value": "判定する文字列"
  },
  "戻り値": {
    "valid": "形式に従う場合true"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
bool is_lower_hex64(std::string_view value) {
    return value.size() == 64 && std::all_of(value.begin(), value.end(),
                                             [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

/*
{
  "責務": {
    "parse_int64": "文字列を符号付き10進整数として解釈する"
  },
  "処理": [
    "空文字列を拒否する",
    "from_chars で全体を読み取れるかを確認する"
  ],
  "引数": {
    "text": "解釈する文字列",
    "out": "結果の書き込み先"
  },
  "戻り値": {
    "ok": "全体が整数として読めた場合true"
  },
  "副作用": {
    "out": "成功時のみ値を書き込む"
  },
  "エラー": {
    "なし": "読めない場合はfalseを返す"
  }
}
*/
bool parse_int64(std::string_view text, std::int64_t& out) {
    if (text.empty()) {
        return false;
    }
    const char* last = text.data() + text.size();
    const auto result = std::from_chars(text.data(), last, out);
    return result.ec == std::errc() && result.ptr == last;
}

/*
{
  "責務": {
    "required_parameter": "必須パラメータの値を取り出す"
  },
  "処理": [
    "名前で検索する",
    "無ければ例外を投げる"
  ],
  "引数": {
    "parameters": "実パラメータ",
    "name": "取り出すパラメータ名"
  },
  "戻り値": {
    "value": "パラメータの値のコピー"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "std::invalid_argument": "パラメータが無い場合"
  }
}
*/
std::string required_parameter(const TransformerParameters& parameters, const std::string& name) {
    const auto found = parameters.find(name);
    if (found == parameters.end()) {
        throw std::invalid_argument("必須パラメータがありません: " + name);
    }
    return found->second;
}

/*
{
  "責務": {
    "JsonValue": "読み込んだJSON値を、対応する型ごとに保持する"
  },
  "フィールド": {
    "kind": "値の種類",
    "text": "文字列の値",
    "number": "整数の値",
    "boolean": "真偽値",
    "items": "配列の要素",
    "keys": "オブジェクトのキー列。valuesと同じ位置で対応する",
    "values": "オブジェクトの値列"
  }
}
*/
struct JsonValue {
    enum class Kind : std::uint8_t { string, integer, boolean, array, object };
    Kind kind = Kind::string;
    std::string text;
    std::int64_t number = 0;
    bool boolean = false;
    std::vector<JsonValue> items;
    std::vector<std::string> keys;
    std::vector<JsonValue> values;
};

/*
{
  "責務": {
    "JsonParser": "プロヴェナンス読み込みに必要な範囲のJSONを再帰下降で解析する"
  },
  "フィールド": {
    "text_": "解析対象の文字列（参照のみ）",
    "pos_": "現在の読み取り位置"
  },
  "処理": [
    "値を種類ごとに解析する（オブジェクト・配列・文字列・整数・真偽値）",
    "重複キーと末尾の余分な文字を拒否する",
    "入れ子の深さを上限で制限する"
  ],
  "補足": [
    "小数・指数・null は対象外として拒否する"
  ]
}
*/
class JsonParser {
  public:
    /*
    {
      "責務": {
        "JsonParser": "解析対象の文字列を受け取る"
      },
      "引数": {
        "text": "解析する文字列。呼び出し中有効であること"
      },
      "戻り値": {},
      "副作用": {
        "なし": "状態は位置のみ"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    explicit JsonParser(std::string_view text) : text_(text) {}

    /*
    {
      "責務": {
        "parse_document": "文書全体を1つのJSON値として解析する"
      },
      "処理": [
        "値を解析する",
        "末尾に空白以外が残っていないことを確認する"
      ],
      "引数": {},
      "戻り値": {
        "root": "解析したルート値"
      },
      "副作用": {
        "pos_": "読み取り位置を末尾へ進める"
      },
      "エラー": {
        "std::invalid_argument": "構文不正または末尾に余分な文字がある場合"
      }
    }
    */
    JsonValue parse_document() {
        JsonValue root = parse_value(0);
        skip_whitespace();
        if (pos_ != text_.size()) {
            throw std::invalid_argument("JSONの末尾に余分な文字があります");
        }
        return root;
    }

  private:
    /*
    {
      "責務": {
        "parse_value": "次の値を種類に応じて解析する"
      },
      "処理": [
        "深さの上限を確認する",
        "先頭文字で種類を決めて各解析関数へ渡す"
      ],
      "引数": {
        "depth": "現在の入れ子の深さ"
      },
      "戻り値": {
        "value": "解析した値"
      },
      "副作用": {
        "pos_": "値の末尾まで進める"
      },
      "エラー": {
        "std::invalid_argument": "深さ超過や未対応の構文の場合"
      }
    }
    */
    JsonValue parse_value(int depth) {
        if (depth > kMaxJsonDepth) {
            throw std::invalid_argument("JSONの入れ子が深すぎます");
        }
        skip_whitespace();
        if (pos_ >= text_.size()) {
            throw std::invalid_argument("JSONが途中で終わっています");
        }
        const char head = text_[pos_];
        if (head == '{') {
            return parse_object(depth + 1);
        }
        if (head == '[') {
            return parse_array(depth + 1);
        }
        JsonValue value;
        if (head == '"') {
            value.kind = JsonValue::Kind::string;
            value.text = parse_string();
            return value;
        }
        if (head == 't' || head == 'f') {
            // 真偽値リテラルは完全一致だけを許す
            value.kind = JsonValue::Kind::boolean;
            if (text_.substr(pos_, 4) == "true") {
                value.boolean = true;
                pos_ += 4;
            } else if (text_.substr(pos_, 5) == "false") {
                value.boolean = false;
                pos_ += 5;
            } else {
                throw std::invalid_argument("JSONの真偽値が不正です");
            }
            return value;
        }
        if (head == '-' || (head >= '0' && head <= '9')) {
            value.kind = JsonValue::Kind::integer;
            value.number = parse_integer();
            return value;
        }
        throw std::invalid_argument("JSONの値が不正です");
    }

    /*
    {
      "責務": {
        "parse_object": "オブジェクトを解析し、重複キーを拒否する"
      },
      "処理": [
        "キーと値の組を順に読む",
        "キーが既出なら拒否する",
        "区切りの , か終端の } を確認する"
      ],
      "引数": {
        "depth": "オブジェクトの深さ"
      },
      "戻り値": {
        "object": "キーと値を持つオブジェクト値"
      },
      "副作用": {
        "pos_": "終端の } まで進める"
      },
      "エラー": {
        "std::invalid_argument": "構文不正またはキー重複の場合"
      }
    }
    */
    JsonValue parse_object(int depth) {
        JsonValue object;
        object.kind = JsonValue::Kind::object;
        ++pos_; // '{' を消費する
        skip_whitespace();
        if (consume('}')) {
            return object;
        }
        while (true) {
            skip_whitespace();
            std::string key = parse_string();
            if (std::find(object.keys.begin(), object.keys.end(), key) != object.keys.end()) {
                throw std::invalid_argument("JSONのキーが重複しています: " + key);
            }
            skip_whitespace();
            if (!consume(':')) {
                throw std::invalid_argument("JSONのオブジェクトに : がありません");
            }
            object.values.push_back(parse_value(depth));
            object.keys.push_back(std::move(key));
            skip_whitespace();
            if (consume('}')) {
                return object;
            }
            if (!consume(',')) {
                throw std::invalid_argument("JSONのオブジェクトに , か } がありません");
            }
        }
    }

    /*
    {
      "責務": {
        "parse_array": "配列を解析する"
      },
      "処理": [
        "要素を順に読む",
        "区切りの , か終端の ] を確認する"
      ],
      "引数": {
        "depth": "配列の深さ"
      },
      "戻り値": {
        "array": "要素を持つ配列値"
      },
      "副作用": {
        "pos_": "終端の ] まで進める"
      },
      "エラー": {
        "std::invalid_argument": "構文不正の場合"
      }
    }
    */
    JsonValue parse_array(int depth) {
        JsonValue array;
        array.kind = JsonValue::Kind::array;
        ++pos_; // '[' を消費する
        skip_whitespace();
        if (consume(']')) {
            return array;
        }
        while (true) {
            array.items.push_back(parse_value(depth));
            skip_whitespace();
            if (consume(']')) {
                return array;
            }
            if (!consume(',')) {
                throw std::invalid_argument("JSONの配列に , か ] がありません");
            }
        }
    }

    /*
    {
      "責務": {
        "parse_string": "二重引用符で囲まれた文字列をJSONの規則でデコードする"
      },
      "処理": [
        "開始の引用符を確認する",
        "エスケープを解釈する（\\u は ASCII 範囲だけ許す）",
        "制御文字の生入力と終端なしを拒否する"
      ],
      "引数": {},
      "戻り値": {
        "text": "デコード後の文字列"
      },
      "副作用": {
        "pos_": "終端の引用符まで進める"
      },
      "エラー": {
        "std::invalid_argument": "構文不正、未対応のエスケープ、非ASCIIの\\uの場合"
      }
    }
    */
    std::string parse_string() {
        if (!consume('"')) {
            throw std::invalid_argument("JSONの文字列が引用符で始まっていません");
        }
        std::string out;
        while (pos_ < text_.size()) {
            const char c = text_[pos_++];
            if (c == '"') {
                return out;
            }
            if (static_cast<unsigned char>(c) < 0x20U) {
                throw std::invalid_argument("JSON文字列に制御文字があります");
            }
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (pos_ >= text_.size()) {
                break;
            }
            const char escape = text_[pos_++];
            switch (escape) {
            case '"':
            case '\\':
            case '/':
                out.push_back(escape);
                break;
            case 'b':
                out.push_back('\b');
                break;
            case 'f':
                out.push_back('\f');
                break;
            case 'n':
                out.push_back('\n');
                break;
            case 'r':
                out.push_back('\r');
                break;
            case 't':
                out.push_back('\t');
                break;
            case 'u': {
                // 4桁の16進数。出力側が生成する制御文字の範囲（0x00から0x7F）だけを受け付ける
                if (pos_ + 4 > text_.size()) {
                    throw std::invalid_argument("JSONの\\uエスケープが途中で終わっています");
                }
                std::uint32_t code = 0;
                for (std::size_t i = 0; i < 4; ++i) {
                    const char digit = text_[pos_++];
                    std::uint32_t nibble = 0;
                    if (digit >= '0' && digit <= '9') {
                        nibble = static_cast<std::uint32_t>(digit - '0');
                    } else if (digit >= 'a' && digit <= 'f') {
                        nibble = static_cast<std::uint32_t>(digit - 'a' + 10);
                    } else if (digit >= 'A' && digit <= 'F') {
                        nibble = static_cast<std::uint32_t>(digit - 'A' + 10);
                    } else {
                        throw std::invalid_argument("JSONの\\uエスケープが16進数ではありません");
                    }
                    code = (code << 4) | nibble;
                }
                if (code >= 0x80U) {
                    throw std::invalid_argument("非ASCIIの\\uエスケープは対象外です");
                }
                out.push_back(static_cast<char>(code));
                break;
            }
            default:
                throw std::invalid_argument("JSONの未対応のエスケープです");
            }
        }
        throw std::invalid_argument("JSON文字列が閉じられていません");
    }

    /*
    {
      "責務": {
        "parse_integer": "符号付き10進整数を解析する"
      },
      "処理": [
        "数字の終わりまでを切り出す",
        "from_chars で64ビット整数に変換する"
      ],
      "引数": {},
      "戻り値": {
        "number": "解析した整数"
      },
      "副作用": {
        "pos_": "数字の末尾まで進める"
      },
      "エラー": {
        "std::invalid_argument": "数字がない、範囲外、先頭に0が続く（01、007など）、小数点や指数が続く場合"
      }
    }
    */
    std::int64_t parse_integer() {
        const std::size_t start = pos_;
        if (pos_ < text_.size() && text_[pos_] == '-') {
            ++pos_;
        }
        const std::size_t digits_begin = pos_;
        while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
            ++pos_;
        }
        if (pos_ == digits_begin) {
            throw std::invalid_argument("JSONの整数がありません");
        }
        // JSONでは0以外の数字で始まる整数だけを許すため、先頭の0に続く数字を拒否する
        if (text_[digits_begin] == '0' && pos_ - digits_begin > 1) {
            throw std::invalid_argument("JSONの整数に先頭の0は使えません");
        }
        std::int64_t number = 0;
        const char* last = text_.data() + pos_;
        const auto result = std::from_chars(text_.data() + start, last, number);
        if (result.ec != std::errc() || result.ptr != last) {
            throw std::invalid_argument("JSONの整数が範囲外です");
        }
        return number;
    }

    /*
    {
      "責務": {
        "skip_whitespace": "JSONの空白文字を読み飛ばす"
      },
      "処理": [
        "空白・改行・タブ・復帰の間は位置を進める"
      ],
      "引数": {},
      "戻り値": {},
      "副作用": {
        "pos_": "非空白文字の位置まで進める"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    void skip_whitespace() {
        while (pos_ < text_.size() &&
               (text_[pos_] == ' ' || text_[pos_] == '\t' || text_[pos_] == '\n' || text_[pos_] == '\r')) {
            ++pos_;
        }
    }

    /*
    {
      "責務": {
        "consume": "次の文字が期待する文字なら読み進める"
      },
      "処理": [
        "位置が範囲内で一致するかを確認する",
        "一致した場合だけ位置を進める"
      ],
      "引数": {
        "expected": "期待する文字"
      },
      "戻り値": {
        "matched": "一致して読み進めた場合true"
      },
      "副作用": {
        "pos_": "一致した場合だけ1つ進める"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    bool consume(char expected) {
        if (pos_ < text_.size() && text_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    std::string_view text_;
    std::size_t pos_ = 0;
};

/*
{
  "責務": {
    "find_member": "オブジェクトから指定キーの値を探す"
  },
  "処理": [
    "キー列を線形に検索する",
    "見つかった位置の値を返す"
  ],
  "引数": {
    "object": "検索対象のJSON値",
    "key": "探すキー"
  },
  "戻り値": {
    "value": "見つかった値。無ければnullptr"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "なし": "オブジェクトでない場合もnullptrを返す"
  }
}
*/
const JsonValue* find_member(const JsonValue& object, std::string_view key) {
    if (object.kind != JsonValue::Kind::object) {
        return nullptr;
    }
    for (std::size_t i = 0; i < object.keys.size(); ++i) {
        if (object.keys[i] == key) {
            return &object.values[i];
        }
    }
    return nullptr;
}

/*
{
  "責務": {
    "required_member": "必須キーの値を、期待する種類で取り出す"
  },
  "処理": [
    "キーを検索する",
    "無い場合と種類が違う場合を拒否する"
  ],
  "引数": {
    "object": "検索対象のJSON値",
    "key": "必須キー",
    "kind": "期待する種類"
  },
  "戻り値": {
    "value": "取り出した値"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "std::invalid_argument": "キーが無い、または種類が一致しない場合"
  }
}
*/
const JsonValue& required_member(const JsonValue& object, std::string_view key, JsonValue::Kind kind) {
    const JsonValue* value = find_member(object, key);
    if (value == nullptr || value->kind != kind) {
        throw std::invalid_argument("プロヴェナンスの必須キーが無いか型が不正です: " + std::string(key));
    }
    return *value;
}

/*
{
  "責務": {
    "json_string": "文字列をJSONの文字列リテラルとしてエスケープして囲む"
  },
  "処理": [
    "引用符とバックスラッシュを前置する",
    "改行・復帰・タブは短い表記にする",
    "その他の制御文字は \\u00XX 形式にする"
  ],
  "引数": {
    "value": "エスケープする文字列"
  },
  "戻り値": {
    "literal": "二重引用符で囲まれたJSON文字列"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
std::string json_string(std::string_view value) {
    constexpr char kHex[] = "0123456789abcdef";
    std::string out = "\"";
    for (char c : value) {
        switch (c) {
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
        default: {
            const auto byte = static_cast<unsigned char>(c);
            if (byte < 0x20U) {
                out += "\\u00";
                out.push_back(kHex[(byte >> 4) & 0xFU]);
                out.push_back(kHex[byte & 0xFU]);
            } else {
                out.push_back(c);
            }
            break;
        }
        }
    }
    out.push_back('"');
    return out;
}

} // namespace

/*
{
  "責務": {
    "snapshot_digest": "Datasetの用途とレコード列から正規化エンコードのSHA-256を計算する"
  },
  "処理": [
    "マジック文字列と用途名を長さ接頭辞付きで直列化する",
    "レコード数と各レコードのキー・フィールド（整列順）を長さ接頭辞付きで直列化する",
    "直列化結果のSHA-256を返す"
  ],
  "引数": {
    "snapshot": "ダイジェストを計算するDataset。dataset_idは含めない"
  },
  "戻り値": {
    "digest": "小文字16進64桁のSHA-256"
  },
  "副作用": {
    "なし": "入力を変更せず、I/Oも行わない"
  },
  "エラー": {
    "std::invalid_argument": "用途が既知でない場合"
  }
}
*/
std::string snapshot_digest(const DatasetSnapshot& snapshot) {
    std::string encoded(kSnapshotMagic);
    append_string(encoded, role_name(snapshot.role));
    append_u64(encoded, snapshot.records.size());
    for (const DatasetRecord& record : snapshot.records) {
        append_string(encoded, record.key);
        // fieldsは std::map のため整列済みで、同じ内容は同じバイト列になる
        append_u64(encoded, record.fields.size());
        for (const auto& [name, value] : record.fields) {
            append_string(encoded, name);
            append_string(encoded, value);
        }
    }
    return sha256_hex(encoded);
}

/*
{
  "責務": {
    "is_valid_transformer_id": "変換器IDが小文字英字始まりの識別子形式かを判定する"
  },
  "処理": [
    "長さ1から64であることを確認する",
    "先頭が小文字英字であることを確認する",
    "残りが小文字英数字とアンダースコアだけかを確認する"
  ],
  "引数": {
    "value": "判定する変換器ID"
  },
  "戻り値": {
    "valid": "形式に従う場合true"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "なし": "不正な値はfalseを返す"
  }
}
*/
bool is_valid_transformer_id(std::string_view value) {
    if (value.empty() || value.size() > kMaxTransformerIdBytes) {
        return false;
    }
    if (value.front() < 'a' || value.front() > 'z') {
        return false;
    }
    return std::all_of(value.begin(), value.end(),
                       [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

/*
{
  "責務": {
    "is_valid_transformer_version": "変換器版の文字列が許容文字だけで構成されるかを判定する"
  },
  "処理": [
    "長さ1から32であることを確認する",
    "英数字と . _ - だけで構成されることを確認する"
  ],
  "引数": {
    "value": "判定する版文字列"
  },
  "戻り値": {
    "valid": "形式に従う場合true"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "なし": "不正な値はfalseを返す"
  }
}
*/
bool is_valid_transformer_version(std::string_view value) {
    if (value.empty() || value.size() > kMaxTransformerVersionBytes) {
        return false;
    }
    return std::all_of(value.begin(), value.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
               c == '-';
    });
}

/*
{
  "責務": {
    "is_valid_dataset_id": "Dataset IDが英数字・アンダースコア・ハイフン・ドットだけで構成されるかを判定する"
  },
  "処理": [
    "長さ1から128であることを確認する",
    "許容文字だけで構成されることを確認する"
  ],
  "引数": {
    "value": "判定するDataset ID"
  },
  "戻り値": {
    "valid": "形式に従う場合true"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "なし": "不正な値はfalseを返す"
  }
}
*/
bool is_valid_dataset_id(std::string_view value) {
    if (value.empty() || value.size() > kMaxDatasetIdBytes) {
        return false;
    }
    return std::all_of(value.begin(), value.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
               c == '-';
    });
}

/*
{
  "責務": {
    "validate_records": "レコード列のキーとフィールド名・値が空でなく、制御文字を含まないことを検証する"
  },
  "処理": [
    "各レコードのキーが空でなく256バイト以下であることを確認する",
    "キーと各フィールド名・値に制御文字が含まれないことを確認する",
    "フィールド名が空でないことを確認する"
  ],
  "引数": {
    "records": "検証するレコード列"
  },
  "戻り値": {},
  "副作用": {
    "なし": "検証のみを行う"
  },
  "エラー": {
    "std::invalid_argument": "違反したレコードがある場合"
  }
}
*/
void validate_records(const std::vector<DatasetRecord>& records) {
    for (const DatasetRecord& record : records) {
        if (record.key.empty() || record.key.size() > kMaxKeyBytes || has_control_character(record.key)) {
            throw std::invalid_argument("レコードキーが不正です");
        }
        for (const auto& [name, value] : record.fields) {
            if (name.empty() || has_control_character(name) || has_control_character(value)) {
                throw std::invalid_argument("フィールド名または値が不正です");
            }
        }
    }
}

/*
{
  "責務": {
    "validate_contract": "変換器契約の入出力集合・パラメータ宣言が整合しているかを検証する"
  },
  "処理": [
    "input_roles と output_roles が空でなく、既知の用途だけで重複がないことを確認する",
    "パラメータ名が空でなく一意であることを確認する",
    "許容値のあるパラメータで許容値が重複していないことを確認する"
  ],
  "引数": {
    "contract": "検証する契約"
  },
  "戻り値": {},
  "副作用": {
    "なし": "検証のみを行う"
  },
  "エラー": {
    "std::invalid_argument": "契約が整合しない場合"
  }
}
*/
void validate_contract(const TransformerContract& contract) {
    // 用途の列を検査する。空・未知・重複を拒否する
    auto check_roles = [](const std::vector<DatasetRole>& roles) {
        if (roles.empty()) {
            throw std::invalid_argument("契約の用途集合が空です");
        }
        std::set<std::uint8_t> seen;
        for (DatasetRole role : roles) {
            if (!is_known_role(role)) {
                throw std::invalid_argument("契約に未知の用途があります");
            }
            if (!seen.insert(static_cast<std::uint8_t>(role)).second) {
                throw std::invalid_argument("契約の用途に重複があります");
            }
        }
    };
    check_roles(contract.input_roles);
    check_roles(contract.output_roles);

    std::set<std::string> names;
    for (const ParameterSpec& spec : contract.parameter_schema) {
        if (spec.name.empty() || has_control_character(spec.name)) {
            throw std::invalid_argument("パラメータ名が不正です");
        }
        if (!names.insert(spec.name).second) {
            throw std::invalid_argument("パラメータ名が重複しています: " + spec.name);
        }
        const std::set<std::string> allowed(spec.allowed_values.begin(), spec.allowed_values.end());
        if (allowed.size() != spec.allowed_values.size()) {
            throw std::invalid_argument("許容値が重複しています: " + spec.name);
        }
    }
}

/*
{
  "責務": {
    "validate_parameters": "実パラメータが宣言されたスキーマに従うかを検証する"
  },
  "処理": [
    "必須パラメータが全て存在することを確認する",
    "integer種別の値が整数として解釈できることを確認する",
    "boolean種別の値がtrueまたはfalseであることを確認する",
    "許容値が宣言されている場合、値がその中に含まれることを確認する",
    "宣言されていない名前がないことを確認する"
  ],
  "引数": {
    "schema": "パラメータ宣言",
    "parameters": "検証する実パラメータ"
  },
  "戻り値": {},
  "副作用": {
    "なし": "検証のみを行う"
  },
  "エラー": {
    "std::invalid_argument": "スキーマに従わないパラメータがある場合"
  }
}
*/
void validate_parameters(const std::vector<ParameterSpec>& schema, const TransformerParameters& parameters) {
    for (const ParameterSpec& spec : schema) {
        const auto found = parameters.find(spec.name);
        if (found == parameters.end()) {
            if (spec.required) {
                throw std::invalid_argument("必須パラメータがありません: " + spec.name);
            }
            continue;
        }
        const std::string& value = found->second;
        switch (spec.kind) {
        case ParameterKind::integer: {
            std::int64_t ignored = 0;
            if (!parse_int64(value, ignored)) {
                throw std::invalid_argument("整数パラメータが不正です: " + spec.name);
            }
            break;
        }
        case ParameterKind::boolean:
            if (value != "true" && value != "false") {
                throw std::invalid_argument("真偽値パラメータが不正です: " + spec.name);
            }
            break;
        case ParameterKind::text:
            break;
        }
        if (!spec.allowed_values.empty() &&
            std::find(spec.allowed_values.begin(), spec.allowed_values.end(), value) == spec.allowed_values.end()) {
            throw std::invalid_argument("許容されていない値です: " + spec.name);
        }
    }
    // 宣言されていない名前を拒否する（打ち間違いを黙って無視しない）
    for (const auto& entry : parameters) {
        const bool declared = std::any_of(schema.begin(), schema.end(),
                                          [&entry](const ParameterSpec& spec) { return spec.name == entry.first; });
        if (!declared) {
            throw std::invalid_argument("宣言されていないパラメータです: " + entry.first);
        }
    }
}

/*
{
  "責務": {
    "validate_provenance": "プロヴェナンスの識別子・ダイジェスト・親の対応が形式上正しいかを検証する"
  },
  "処理": [
    "派生IDと親IDが有効なDataset IDであることを確認する",
    "親が1件以上あり、親IDと親ダイジェストの件数が一致することを確認する",
    "全ダイジェストが小文字16進64桁であることを確認する",
    "変換器IDと版が形式に従うことを確認する",
    "パラメータ名が空や制御文字を含まないことを確認する"
  ],
  "引数": {
    "provenance": "検証するプロヴェナンス"
  },
  "戻り値": {},
  "副作用": {
    "なし": "検証のみを行う"
  },
  "エラー": {
    "std::invalid_argument": "形式が不正な場合"
  }
}
*/
void validate_provenance(const DatasetProvenance& provenance) {
    if (!is_valid_dataset_id(provenance.derived_dataset_id)) {
        throw std::invalid_argument("派生DatasetのIDが不正です");
    }
    if (!is_lower_hex64(provenance.derived_digest)) {
        throw std::invalid_argument("派生Datasetのダイジェストが不正です");
    }
    if (provenance.input_dataset_ids.empty() ||
        provenance.input_dataset_ids.size() != provenance.input_digests.size()) {
        throw std::invalid_argument("親DatasetのIDとダイジェストの対応が不正です");
    }
    for (const std::string& id : provenance.input_dataset_ids) {
        if (!is_valid_dataset_id(id)) {
            throw std::invalid_argument("親DatasetのIDが不正です");
        }
    }
    for (const std::string& digest : provenance.input_digests) {
        if (!is_lower_hex64(digest)) {
            throw std::invalid_argument("親Datasetのダイジェストが不正です");
        }
    }
    if (!is_valid_transformer_id(provenance.transformer_id) ||
        !is_valid_transformer_version(provenance.transformer_version)) {
        throw std::invalid_argument("変換器のIDまたは版が不正です");
    }
    for (const auto& entry : provenance.parameters) {
        if (entry.first.empty() || has_control_character(entry.first)) {
            throw std::invalid_argument("パラメータ名が不正です");
        }
    }
}

/*
{
  "責務": {
    "serialize_provenance": "プロヴェナンスを schema 名と version 付きの1行JSONに直列化する"
  },
  "処理": [
    "validate_provenance で検証し、不正なら直列化しない",
    "キーを固定順で出力する",
    "パラメータは整列順で出力する",
    "文字列は json_string でエスケープする"
  ],
  "引数": {
    "provenance": "直列化するプロヴェナンス"
  },
  "戻り値": {
    "json": "schema名 kadoka.dataset_provenance と version 1 を含むJSON文字列"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "std::invalid_argument": "プロヴェナンスの検証に失敗した場合"
  }
}
*/
std::string serialize_provenance(const DatasetProvenance& provenance) {
    validate_provenance(provenance);

    std::string out = "{";
    out += "\"schema\":" + json_string(kProvenanceSchemaName);
    out += ",\"version\":" + std::to_string(kProvenanceSchemaVersion);
    out += ",\"derived_dataset_id\":" + json_string(provenance.derived_dataset_id);
    out += ",\"derived_digest\":" + json_string(provenance.derived_digest);

    out += ",\"input_dataset_ids\":[";
    for (std::size_t i = 0; i < provenance.input_dataset_ids.size(); ++i) {
        if (i != 0) {
            out += ',';
        }
        out += json_string(provenance.input_dataset_ids[i]);
    }
    out += "],\"input_digests\":[";
    for (std::size_t i = 0; i < provenance.input_digests.size(); ++i) {
        if (i != 0) {
            out += ',';
        }
        out += json_string(provenance.input_digests[i]);
    }
    out += "]";

    out += ",\"transformer_id\":" + json_string(provenance.transformer_id);
    out += ",\"transformer_version\":" + json_string(provenance.transformer_version);
    out += std::string(",\"deterministic\":") + (provenance.deterministic ? "true" : "false");

    out += ",\"parameters\":{";
    bool first = true;
    for (const auto& [name, value] : provenance.parameters) {
        if (!first) {
            out += ',';
        }
        first = false;
        out += json_string(name) + ':' + json_string(value);
    }
    out += "}}";
    return out;
}

/*
{
  "責務": {
    "parse_provenance": "schema 名と version を確認してプロヴェナンスJSONを読み込む"
  },
  "処理": [
    "JSON構文を解析する",
    "schema が kadoka.dataset_provenance であることを確認する",
    "version が 1 であることを確認する。それ以外は未知の版として拒否する",
    "未知のキーを拒否し、必須キーの有無と型を確認する",
    "読み込んだ内容を validate_provenance で検証する"
  ],
  "引数": {
    "text": "読み込むJSON文字列"
  },
  "戻り値": {
    "provenance": "読み込んだプロヴェナンス"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "std::invalid_argument": "構文不正、schema名不一致、未知の版、未知キー、型不正のいずれか"
  }
}
*/
DatasetProvenance parse_provenance(std::string_view text) {
    JsonParser parser(text);
    const JsonValue root = parser.parse_document();
    if (root.kind != JsonValue::Kind::object) {
        throw std::invalid_argument("プロヴェナンスのルートはオブジェクトである必要があります");
    }

    // schema 名を先に確認する。違うスキーマの文書を版の解釈に回さない
    const JsonValue& schema = required_member(root, "schema", JsonValue::Kind::string);
    if (schema.text != kProvenanceSchemaName) {
        throw std::invalid_argument("schema名が kadoka.dataset_provenance ではありません");
    }
    // 版は1だけを受け付ける。未知の版は読まずに拒否する
    const JsonValue& version = required_member(root, "version", JsonValue::Kind::integer);
    if (version.number != kProvenanceSchemaVersion) {
        throw std::invalid_argument("未対応のプロヴェナンス版です");
    }

    static constexpr std::array<std::string_view, 10> kKnownKeys = {
        "schema",        "version",        "derived_dataset_id",  "derived_digest", "input_dataset_ids",
        "input_digests", "transformer_id", "transformer_version", "deterministic",  "parameters"};
    for (const std::string& key : root.keys) {
        if (std::find(kKnownKeys.begin(), kKnownKeys.end(), std::string_view(key)) == kKnownKeys.end()) {
            throw std::invalid_argument("プロヴェナンスに未知のキーがあります: " + key);
        }
    }

    DatasetProvenance provenance;
    provenance.derived_dataset_id = required_member(root, "derived_dataset_id", JsonValue::Kind::string).text;
    provenance.derived_digest = required_member(root, "derived_digest", JsonValue::Kind::string).text;
    provenance.transformer_id = required_member(root, "transformer_id", JsonValue::Kind::string).text;
    provenance.transformer_version = required_member(root, "transformer_version", JsonValue::Kind::string).text;
    provenance.deterministic = required_member(root, "deterministic", JsonValue::Kind::boolean).boolean;

    for (const JsonValue& item : required_member(root, "input_dataset_ids", JsonValue::Kind::array).items) {
        if (item.kind != JsonValue::Kind::string) {
            throw std::invalid_argument("input_dataset_ids に文字列以外があります");
        }
        provenance.input_dataset_ids.push_back(item.text);
    }
    for (const JsonValue& item : required_member(root, "input_digests", JsonValue::Kind::array).items) {
        if (item.kind != JsonValue::Kind::string) {
            throw std::invalid_argument("input_digests に文字列以外があります");
        }
        provenance.input_digests.push_back(item.text);
    }

    const JsonValue& parameters = required_member(root, "parameters", JsonValue::Kind::object);
    for (std::size_t i = 0; i < parameters.keys.size(); ++i) {
        if (parameters.values[i].kind != JsonValue::Kind::string) {
            throw std::invalid_argument("parameters の値が文字列ではありません");
        }
        provenance.parameters.emplace(parameters.keys[i], parameters.values[i].text);
    }

    validate_provenance(provenance);
    return provenance;
}

/*
{
  "責務": {
    "add": "変換器を契約検証付きで登録する"
  },
  "処理": [
    "変換器がnullでないことを確認する",
    "IDと版の形式を確認する",
    "契約を validate_contract で検証する",
    "同じIDと版が既に登録されていないことを確認して保存する"
  ],
  "引数": {
    "transformer": "登録する変換器"
  },
  "戻り値": {},
  "副作用": {
    "登録内容": "内部の写像に変換器を1件追加する"
  },
  "エラー": {
    "std::invalid_argument": "null、形式不正、契約不正、重複のいずれか"
  }
}
*/
void DatasetTransformerRegistry::add(std::shared_ptr<const DatasetTransformer> transformer) {
    if (!transformer) {
        throw std::invalid_argument("変換器がnullです");
    }
    const std::string id = transformer->id();
    const std::string version = transformer->version();
    if (!is_valid_transformer_id(id) || !is_valid_transformer_version(version)) {
        throw std::invalid_argument("変換器のIDまたは版が不正です");
    }
    validate_contract(transformer->contract());
    auto key = std::make_pair(id, version);
    if (entries_.count(key) != 0) {
        throw std::invalid_argument("同じIDと版の変換器が登録済みです: " + id + " " + version);
    }
    entries_.emplace(std::move(key), std::move(transformer));
}

/*
{
  "責務": {
    "find": "IDと版の組に対応する変換器を取り出す"
  },
  "処理": [
    "IDと版の組で写像を検索する",
    "見つかった変換器の共有ポインタを返す"
  ],
  "引数": {
    "id": "変換器ID",
    "version": "変換器の版"
  },
  "戻り値": {
    "transformer": "見つかった変換器。無ければnullptr"
  },
  "副作用": {
    "なし": "登録内容を変更しない"
  },
  "エラー": {
    "なし": "未登録の組はnullptrを返す"
  }
}
*/
std::shared_ptr<const DatasetTransformer> DatasetTransformerRegistry::find(const std::string& id,
                                                                           const std::string& version) const {
    const auto found = entries_.find(std::make_pair(id, version));
    if (found == entries_.end()) {
        return nullptr;
    }
    return found->second;
}

/*
{
  "責務": {
    "versions": "指定IDで登録されている版を昇順に列挙する"
  },
  "処理": [
    "IDの範囲の先頭を lower_bound で求める",
    "IDが一致する間の版を集める"
  ],
  "引数": {
    "id": "変換器ID"
  },
  "戻り値": {
    "versions": "登録済みの版の列。無ければ空"
  },
  "副作用": {
    "なし": "登録内容を変更しない"
  },
  "エラー": {
    "なし": "未登録のIDは空配列を返す"
  }
}
*/
std::vector<std::string> DatasetTransformerRegistry::versions(const std::string& id) const {
    std::vector<std::string> result;
    for (auto it = entries_.lower_bound(std::make_pair(id, std::string()));
         it != entries_.end() && it->first.first == id; ++it) {
        result.push_back(it->first.second);
    }
    return result;
}

/*
{
  "責務": {
    "size": "登録されている変換器の件数を返す"
  },
  "処理": [
    "内部の写像の件数を返す"
  ],
  "引数": {},
  "戻り値": {
    "count": "登録件数"
  },
  "副作用": {
    "なし": "状態を変更しない"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
std::size_t DatasetTransformerRegistry::size() const {
    return entries_.size();
}

/*
{
  "責務": {
    "DatasetTransformerPipeline": "登録簿を参照するパイプラインを準備する"
  },
  "引数": {
    "registry": "変換器を解決する登録簿。パイプラインの存続中有効であること",
    "verify_determinism": "決定的と宣言された変換器を2回実行して一致を確認するならtrue"
  },
  "戻り値": {},
  "副作用": {
    "なし": "登録簿を変更しない"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
DatasetTransformerPipeline::DatasetTransformerPipeline(const DatasetTransformerRegistry& registry,
                                                       bool verify_determinism)
    : registry_(registry), verify_determinism_(verify_determinism) {}

/*
{
  "責務": {
    "run": "入力Datasetに手順を順に適用し、最終Datasetと各手順のプロヴェナンスを返す"
  },
  "処理": [
    "入力レコードを検証する",
    "各手順で変換器を解決し、契約とパラメータを検査する",
    "入力用途が契約のinput_rolesに含まれるか確認する",
    "変換結果のレコードと出力用途を検査する",
    "決定的と宣言された変換器は2回目の実行結果と比較する",
    "派生Datasetのダイジェストと親の情報からプロヴェナンスを作って次へ渡す"
  ],
  "引数": {
    "input": "最初の手順への入力Dataset",
    "steps": "適用する手順の列（順序に意味がある）"
  },
  "戻り値": {
    "result": "最終Datasetとプロヴェナンス列"
  },
  "副作用": {
    "なし": "登録簿と入力を変更せず、I/Oも行わない"
  },
  "エラー": {
    "std::invalid_argument": "未登録の変換器、パラメータ不正、用途の不一致、レコードや派生IDの不正",
    "std::runtime_error": "決定的と宣言された変換器が同じ入力で異なる結果を返した場合"
  }
}
*/
PipelineResult DatasetTransformerPipeline::run(const DatasetSnapshot& input,
                                               const std::vector<PipelineStep>& steps) const {
    validate_records(input.records);
    PipelineResult result;
    result.output = input;

    for (const PipelineStep& step : steps) {
        // 変換器を解決し、契約とパラメータを検査する
        const auto transformer = registry_.find(step.transformer_id, step.transformer_version);
        if (!transformer) {
            throw std::invalid_argument("未登録の変換器です: " + step.transformer_id + " " + step.transformer_version);
        }
        const TransformerContract contract = transformer->contract();
        validate_contract(contract);
        validate_parameters(contract.parameter_schema, step.parameters);
        if (!is_valid_dataset_id(step.derived_dataset_id)) {
            throw std::invalid_argument("手順の派生Dataset IDが不正です");
        }

        // 入力用途が契約の入力集合に含まれることを確認する
        const DatasetSnapshot current = result.output;
        if (std::find(contract.input_roles.begin(), contract.input_roles.end(), current.role) ==
            contract.input_roles.end()) {
            throw std::invalid_argument("入力用途が変換器の契約と一致しません: " + step.transformer_id);
        }
        const std::string input_digest = snapshot_digest(current);

        // 変換を実行し、出力用途と出力レコードを検査する
        TransformOutput produced = transformer->transform(current, step.parameters);
        if (std::find(contract.output_roles.begin(), contract.output_roles.end(), produced.role) ==
            contract.output_roles.end()) {
            throw std::invalid_argument("出力用途が変換器の契約に含まれません: " + step.transformer_id);
        }
        validate_records(produced.records);

        // 決定的と宣言された変換器は同じ入力で再実行し、ダイジェストの一致を確かめる
        if (verify_determinism_ && contract.deterministic) {
            const TransformOutput repeated = transformer->transform(current, step.parameters);
            const std::string first_digest = snapshot_digest(DatasetSnapshot{"", produced.role, produced.records});
            const std::string second_digest = snapshot_digest(DatasetSnapshot{"", repeated.role, repeated.records});
            if (first_digest != second_digest) {
                throw std::runtime_error("決定的と宣言された変換器が異なる結果を返しました: " + step.transformer_id);
            }
        }

        // 派生Datasetと、親（直前の入力）への参照を持つプロヴェナンスを作る
        DatasetSnapshot derived{step.derived_dataset_id, produced.role, std::move(produced.records)};
        DatasetProvenance provenance;
        provenance.derived_dataset_id = derived.dataset_id;
        provenance.derived_digest = snapshot_digest(derived);
        provenance.input_dataset_ids = {current.dataset_id};
        provenance.input_digests = {input_digest};
        provenance.transformer_id = step.transformer_id;
        provenance.transformer_version = step.transformer_version;
        provenance.deterministic = contract.deterministic;
        provenance.parameters = step.parameters;
        validate_provenance(provenance);

        result.provenance.push_back(std::move(provenance));
        result.output = std::move(derived);
    }
    return result;
}

/*
{
  "責務": {
    "id": "参照変換器のID dedupe_by_key を返す"
  },
  "処理": [
    "固定のIDを返す"
  ],
  "引数": {},
  "戻り値": {
    "id": "dedupe_by_key"
  },
  "副作用": {
    "なし": "状態を変更しない"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
std::string DedupeByKeyTransformer::id() const {
    return "dedupe_by_key";
}

/*
{
  "責務": {
    "version": "参照変換器の版 1 を返す"
  },
  "処理": [
    "固定の版を返す"
  ],
  "引数": {},
  "戻り値": {
    "version": "1"
  },
  "副作用": {
    "なし": "状態を変更しない"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
std::string DedupeByKeyTransformer::version() const {
    return "1";
}

/*
{
  "責務": {
    "contract": "全用途を入出力とし、決定的で、keep パラメータだけを受け付ける契約を返す"
  },
  "処理": [
    "入出力用途に全4用途を設定する",
    "keep パラメータ（許容値 first, last、任意）を宣言する"
  ],
  "引数": {},
  "戻り値": {
    "contract": "変換器の契約"
  },
  "副作用": {
    "なし": "状態を変更しない"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
TransformerContract DedupeByKeyTransformer::contract() const {
    TransformerContract contract;
    contract.input_roles = all_roles();
    contract.output_roles = all_roles();
    contract.deterministic = true;
    ParameterSpec keep;
    keep.name = "keep";
    keep.kind = ParameterKind::text;
    keep.required = false;
    keep.allowed_values = {"first", "last"};
    contract.parameter_schema.push_back(keep);
    return contract;
}

/*
{
  "責務": {
    "transform": "入力レコードから重複キーを除いたレコード列を作る"
  },
  "処理": [
    "keep の値を解釈する（first または last、省略時は first）",
    "先頭優先なら入力順に、末尾優先なら逆順に走査して初出のキーだけ残す",
    "末尾優先の結果は入力順に戻す"
  ],
  "引数": {
    "input": "入力Dataset",
    "parameters": "keep を含む検証済みパラメータ"
  },
  "戻り値": {
    "output": "入力と同じ用途でキー重複のないレコード列"
  },
  "副作用": {
    "なし": "入力を変更しない"
  },
  "エラー": {
    "std::invalid_argument": "keep が first と last 以外の場合"
  }
}
*/
TransformOutput DedupeByKeyTransformer::transform(const DatasetSnapshot& input,
                                                  const TransformerParameters& parameters) const {
    bool keep_last = false;
    const auto found = parameters.find("keep");
    if (found != parameters.end()) {
        if (found->second == "last") {
            keep_last = true;
        } else if (found->second != "first") {
            throw std::invalid_argument("keep は first または last である必要があります");
        }
    }

    TransformOutput output;
    output.role = input.role;
    std::set<std::string> seen;
    if (!keep_last) {
        for (const DatasetRecord& record : input.records) {
            if (seen.insert(record.key).second) {
                output.records.push_back(record);
            }
        }
        return output;
    }
    // 末尾優先: 逆順に走査して最後の出現を残し、結果を入力順へ戻す
    for (auto it = input.records.rbegin(); it != input.records.rend(); ++it) {
        if (seen.insert(it->key).second) {
            output.records.push_back(*it);
        }
    }
    std::reverse(output.records.begin(), output.records.end());
    return output;
}

/*
{
  "責務": {
    "matches": "レコードがこの条件を満たすかを判定する"
  },
  "処理": [
    "フィールドがレコードに無ければ不一致とする",
    "equals と not_equals は文字列として比較する",
    "at_least と at_most は両辺を整数に変換して比較する。変換できない場合は不一致とする"
  ],
  "引数": {
    "record": "判定するレコード"
  },
  "戻り値": {
    "matched": "条件を満たす場合true"
  },
  "副作用": {
    "なし": "レコードを変更しない"
  },
  "エラー": {
    "なし": "変換できない値は例外ではなく不一致として扱う"
  }
}
*/
bool FieldPredicate::matches(const DatasetRecord& record) const {
    const auto found = record.fields.find(field);
    if (found == record.fields.end()) {
        return false;
    }
    const std::string& value = found->second;
    switch (op) {
    case PredicateOp::equals:
        return value == operand;
    case PredicateOp::not_equals:
        return value != operand;
    case PredicateOp::at_least:
    case PredicateOp::at_most: {
        std::int64_t lhs = 0;
        std::int64_t rhs = 0;
        if (!parse_int64(value, lhs) || !parse_int64(operand, rhs)) {
            return false;
        }
        return op == PredicateOp::at_least ? lhs >= rhs : lhs <= rhs;
    }
    }
    return false;
}

/*
{
  "責務": {
    "parse_field_predicate": "フィルタ変換器のパラメータから判定条件を組み立てる"
  },
  "処理": [
    "field・op・value パラメータを取り出す",
    "op を演算子に変換する（equals, not_equals, at_least, at_most のみ）",
    "at_least と at_most では value が整数であることを確認する"
  ],
  "引数": {
    "parameters": "検証済みのパラメータ"
  },
  "戻り値": {
    "predicate": "組み立てた判定条件"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "std::invalid_argument": "op が未知、または整数比較で value が整数でない場合"
  }
}
*/
FieldPredicate parse_field_predicate(const TransformerParameters& parameters) {
    FieldPredicate predicate;
    predicate.field = required_parameter(parameters, "field");
    predicate.operand = required_parameter(parameters, "value");
    const std::string op = required_parameter(parameters, "op");
    if (op == "equals") {
        predicate.op = PredicateOp::equals;
    } else if (op == "not_equals") {
        predicate.op = PredicateOp::not_equals;
    } else if (op == "at_least") {
        predicate.op = PredicateOp::at_least;
    } else if (op == "at_most") {
        predicate.op = PredicateOp::at_most;
    } else {
        throw std::invalid_argument("未知の比較演算子です: " + op);
    }

    // 整数比較では比較値が整数である必要がある。文字列比較は任意の値を許す
    if (predicate.op == PredicateOp::at_least || predicate.op == PredicateOp::at_most) {
        std::int64_t ignored = 0;
        if (!parse_int64(predicate.operand, ignored)) {
            throw std::invalid_argument("整数比較の value が整数ではありません");
        }
    }
    return predicate;
}

/*
{
  "責務": {
    "id": "参照変換器のID field_filter を返す"
  },
  "処理": [
    "固定のIDを返す"
  ],
  "引数": {},
  "戻り値": {
    "id": "field_filter"
  },
  "副作用": {
    "なし": "状態を変更しない"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
std::string FieldFilterTransformer::id() const {
    return "field_filter";
}

/*
{
  "責務": {
    "version": "参照変換器の版 1 を返す"
  },
  "処理": [
    "固定の版を返す"
  ],
  "引数": {},
  "戻り値": {
    "version": "1"
  },
  "副作用": {
    "なし": "状態を変更しない"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
std::string FieldFilterTransformer::version() const {
    return "1";
}

/*
{
  "責務": {
    "contract": "全用途を入出力とし、field・op・value を必須で受け付ける契約を返す"
  },
  "処理": [
    "入出力用途に全4用途を設定する",
    "field（任意の文字列）、op（許容値 equals, not_equals, at_least, at_most）、value（任意の文字列）を必須で宣言する"
  ],
  "引数": {},
  "戻り値": {
    "contract": "変換器の契約"
  },
  "副作用": {
    "なし": "状態を変更しない"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
TransformerContract FieldFilterTransformer::contract() const {
    TransformerContract contract;
    contract.input_roles = all_roles();
    contract.output_roles = all_roles();
    contract.deterministic = true;
    ParameterSpec field;
    field.name = "field";
    field.required = true;
    ParameterSpec op;
    op.name = "op";
    op.required = true;
    op.allowed_values = {"equals", "not_equals", "at_least", "at_most"};
    ParameterSpec value;
    value.name = "value";
    value.required = true;
    contract.parameter_schema = {field, op, value};
    return contract;
}

/*
{
  "責務": {
    "transform": "判定条件を満たすレコードだけを入力順に残す"
  },
  "処理": [
    "parse_field_predicate で条件を組み立てる",
    "全レコードを条件で判定して残す"
  ],
  "引数": {
    "input": "入力Dataset",
    "parameters": "field・op・value を含む検証済みパラメータ"
  },
  "戻り値": {
    "output": "入力と同じ用途の絞り込み済みレコード列"
  },
  "副作用": {
    "なし": "入力を変更しない"
  },
  "エラー": {
    "std::invalid_argument": "op が未知、または整数比較で value が整数でない場合"
  }
}
*/
TransformOutput FieldFilterTransformer::transform(const DatasetSnapshot& input,
                                                  const TransformerParameters& parameters) const {
    const FieldPredicate predicate = parse_field_predicate(parameters);
    TransformOutput output;
    output.role = input.role;
    for (const DatasetRecord& record : input.records) {
        if (predicate.matches(record)) {
            output.records.push_back(record);
        }
    }
    return output;
}

} // namespace kadoka::dataset
