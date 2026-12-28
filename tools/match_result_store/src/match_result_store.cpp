#include "kadoka/match_result_store/match_result_store.hpp"

#include "kadoka/json/json_document.hpp"
#include "kadoka/runtime/game_history.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <charconv>
#include <cstdio>
#include <fstream>
#include <initializer_list>
#include <set>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

namespace kadoka::match_result_store {
namespace {

using kadoka::shogi::json::Kind;
using kadoka::shogi::json::Node;

// 保存形式で許すキー（順序は serialize_match_record の出力順と同じ）
constexpr std::string_view kMatchIdKey = "match_id";
constexpr std::string_view kSenteKey = "sente";
constexpr std::string_view kGoteKey = "gote";
constexpr std::string_view kTimeConfigKey = "time_config";
constexpr std::string_view kResultKey = "result";
constexpr std::string_view kRecordReferenceKey = "record_reference";
constexpr std::string_view kMatchRulesKey = "match_rules";
constexpr std::string_view kMatchRulesHashKey = "match_rules_hash";
constexpr std::string_view kMainMsKey = "main_ms";
constexpr std::string_view kByoyomiMsKey = "byoyomi_ms";
constexpr std::string_view kPerMoveMsKey = "per_move_ms";

// {
//   責務: [result_name: MatchResultを保存形式の文字列へ変換する]
//   処理: [1: 列挙値に対応する文字列を選ぶ]
//   引数: [result: 変換する対局結果]
//   戻り値: [win_sente / win_gote / draw / incomplete のいずれか]
//   副作用: [なし]
//   エラー: [なし]
// }
std::string_view result_name(MatchResult result) noexcept {
    switch (result) {
    case MatchResult::win_sente:
        return "win_sente";
    case MatchResult::win_gote:
        return "win_gote";
    case MatchResult::draw:
        return "draw";
    case MatchResult::incomplete:
        break;
    }
    return "incomplete";
}

// {
//   責務: [parse_result_name: 保存形式の文字列をMatchResultへ変換する]
//   処理: [1: 4種類の文字列と比較する]
//   引数: [name: 結果文字列]
//   戻り値: [対応するMatchResult]
//   副作用: [なし]
//   エラー: [std::invalid_argument: 未知の結果文字列のとき]
// }
MatchResult parse_result_name(const std::string& name) {
    if (name == "win_sente")
        return MatchResult::win_sente;
    if (name == "win_gote")
        return MatchResult::win_gote;
    if (name == "draw")
        return MatchResult::draw;
    if (name == "incomplete")
        return MatchResult::incomplete;
    throw std::invalid_argument("unknown match result: " + name);
}

// {
//   責務: [require_non_empty: 必須文字列が空でないことを検査する]
//   処理: [1: 空文字列なら例外にする]
//   引数: [value: 検査する値] [name: エラー表示用の項目名]
//   戻り値: [なし]
//   副作用: [なし]
//   エラー: [std::invalid_argument: 空のとき]
// }
void require_non_empty(const std::string& value, std::string_view name) {
    if (value.empty())
        throw std::invalid_argument(std::string(name) + " must not be empty");
}

// {
//   責務: [append_json_string: UTF-8の文字列をJSONの文字列リテラルとして追記する]
//   処理: [1: UTF-8として正しいか検査する] [2: 引用符・バックスラッシュ・制御文字をエスケープする]
//   引数: [out: 追記先] [value: 書き出す文字列] [name: エラー表示用の項目名]
//   戻り値: [なし]
//   副作用: [outへ文字を追記する]
//   エラー: [std::invalid_argument: UTF-8として不正なとき]
// }
void append_json_string(std::string& out, const std::string& value, std::string_view name) {
    if (kadoka::shogi::json::first_invalid_utf8_offset(value) != std::string_view::npos)
        throw std::invalid_argument(std::string(name) + " must be valid UTF-8");
    out.push_back('"');
    for (const char character : value) {
        const auto byte = static_cast<unsigned char>(character);
        switch (character) {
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
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(byte));
                out += buffer;
            } else {
                out.push_back(character);
            }
            break;
        }
    }
    out.push_back('"');
}

// {
//   責務: [get_object: 親ノードから必須のオブジェクト値を取り出す]
//   処理: [1: キーを探す] [2: 型がObjectか検査する]
//   引数: [parent: 親のObjectノード] [key: 探すキー]
//   戻り値: [見つかったObjectノードへのポインタ]
//   副作用: [なし]
//   エラー: [std::invalid_argument: キー欠落または型違い]
// }
const Node& get_object(const Node& parent, std::string_view key) {
    const Node* node = parent.find(key);
    if (node == nullptr)
        throw std::invalid_argument("missing key: " + std::string(key));
    if (node->kind != Kind::Object)
        throw std::invalid_argument("key must be an object: " + std::string(key));
    return *node;
}

// {
//   責務: [get_string: 親ノードから必須の文字列値を取り出す]
//   処理: [1: キーを探す] [2: 型がStringか検査する]
//   引数: [parent: 親のObjectノード] [key: 探すキー]
//   戻り値: [復号済みの文字列]
//   副作用: [なし]
//   エラー: [std::invalid_argument: キー欠落または型違い]
// }
std::string get_string(const Node& parent, std::string_view key) {
    const Node* node = parent.find(key);
    if (node == nullptr)
        throw std::invalid_argument("missing key: " + std::string(key));
    if (node->kind != Kind::String)
        throw std::invalid_argument("key must be a string: " + std::string(key));
    return node->text;
}

// {
//   責務: [get_uint: JSONの数値ノードを0以上の整数として読む]
//   処理: [1: 数値の型か確かめる] [2: 字句が10進の桁だけか確かめる] [3: 先頭の0を拒否する] [4: uint64へ変換する]
//   引数: [node: 数値ノード] [key: エラー表示用のキー名]
//   戻り値: [変換したuint64の値]
//   副作用: [なし]
//   エラー: [std::invalid_argument: 型違い・負数・小数・指数表記・先頭0・範囲外のとき]
// }
std::uint64_t get_uint(const Node& node, std::string_view key) {
    if (node.kind != Kind::Number)
        throw std::invalid_argument("key must be a number: " + std::string(key));
    const std::string& text = node.text;
    if (text.empty())
        throw std::invalid_argument("number must not be empty: " + std::string(key));
    for (const char character : text) {
        if (character < '0' || character > '9')
            throw std::invalid_argument("number must be a non-negative integer: " + std::string(key));
    }
    // "0" は許すが、"01" のような先頭0は保存形式の表記として拒否する
    if (text.size() > 1 && text.front() == '0')
        throw std::invalid_argument("number must not have leading zeros: " + std::string(key));
    std::uint64_t value = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || ptr != text.data() + text.size())
        throw std::invalid_argument("number is out of range: " + std::string(key));
    return value;
}

// {
//   責務: [require_only_keys: オブジェクトが許すキーだけを持つか検査する]
//   処理: [1: 各キーが許可一覧にあるか調べる]
//   引数: [object: 検査するObjectノード] [allowed: 許すキーの一覧]
//   戻り値: [なし]
//   副作用: [なし]
//   エラー: [std::invalid_argument: 未知のキーがあるとき]
// }
void require_only_keys(const Node& object, std::initializer_list<std::string_view> allowed) {
    for (const std::string& key : object.keys) {
        bool known = false;
        for (const std::string_view candidate : allowed) {
            if (key == candidate)
                known = true;
        }
        if (!known)
            throw std::invalid_argument("unknown key: " + key);
    }
}

// {
//   責務: [parse_time_config: 持ち時間のJSONオブジェクトをTimeConfigへ変換する]
//   処理: [1: 未知のキーを拒否する] [2: main_msを読む] [3: byoyomi_msとper_move_msを読む]（種類の一意性はvalidate_match_recordで検査する）
//   引数: [node: time_configのObjectノード]
//   戻り値: [復元したTimeConfig]
//   副作用: [なし]
//   エラー: [std::invalid_argument: 形式不正のとき]
// }
TimeConfig parse_time_config(const Node& node) {
    require_only_keys(node, {kMainMsKey, kByoyomiMsKey, kPerMoveMsKey});
    TimeConfig config;
    const Node* main_node = node.find(kMainMsKey);
    if (main_node == nullptr)
        throw std::invalid_argument("missing key: main_ms");
    config.main_ms = get_uint(*main_node, kMainMsKey);
    if (const Node* byoyomi = node.find(kByoyomiMsKey))
        config.byoyomi_ms = get_uint(*byoyomi, kByoyomiMsKey);
    if (const Node* per_move = node.find(kPerMoveMsKey))
        config.per_move_ms = get_uint(*per_move, kPerMoveMsKey);
    return config;
}

// {
//   責務: [serialize_time_config: TimeConfigをJSONオブジェクトの文字列へ変換する]
//   処理: [1: main_msを書く] [2: 値があるbyoyomi_msまたはper_move_msだけを書く]
//   引数: [out: 追記先] [config: 変換する持ち時間]
//   戻り値: [なし]
//   副作用: [outへ文字を追記する]
//   エラー: [なし]
// }
void serialize_time_config(std::string& out, const TimeConfig& config) {
    out += "{\"main_ms\":";
    out += std::to_string(config.main_ms);
    if (config.byoyomi_ms.has_value()) {
        out += ",\"byoyomi_ms\":";
        out += std::to_string(*config.byoyomi_ms);
    }
    if (config.per_move_ms.has_value()) {
        out += ",\"per_move_ms\":";
        out += std::to_string(*config.per_move_ms);
    }
    out += "}";
}

// {
//   責務: [needs_leading_newline: 追記の前に改行を補う必要があるか調べる]
//   処理: [1: ファイルが無い、または空なら不要とする] [2: 末尾1バイトを読む] [3: それが改行でなければ必要とする]
//   引数: [path: 保存先ファイルのパス]
//   戻り値: [末尾が改行で終わっていないならtrue]
//   副作用: [ファイルを読み取りで開く]
//   エラー: [std::runtime_error: ファイルを開けないか、末尾を読めないとき]
// }
bool needs_leading_newline(const std::filesystem::path& path) {
    if (!std::filesystem::exists(path))
        return false;
    if (std::filesystem::file_size(path) == 0)
        return false;
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("cannot open match result store for tail check: " + path.string());
    in.seekg(-1, std::ios::end);
    char last = '\0';
    if (!in.get(last))
        throw std::runtime_error("cannot read match result store tail: " + path.string());
    return last != '\n';
}

} // namespace

// {
//   責務: [validate_match_record: 対局レコードの必須項目と整合性を検査する]
//   処理: [1: 必須項目の空を検査する] [2: 先手と後手が異なることを検査する] [3: 持ち時間の種類が一つだけであることを検査する] [4: record_referenceがGameRecordのgame_id（canonical ULID）であることを検査する] [5: 規則の記録と識別子が整合することを検査する]
//   引数: [record: 検査する対局レコード]
//   戻り値: [なし: 違反がなければ何もしない]
//   副作用: [なし]
//   エラー: [std::invalid_argument: 違反があるとき]
// }
void validate_match_record(const MatchRecord& record) {
    require_non_empty(record.match_id, "match_id");
    require_non_empty(record.sente, "sente");
    require_non_empty(record.gote, "gote");
    // 参照は GameRecord の game_id（26文字の canonical ULID）に限る。空や別形式（パスなど）は拒否する
    if (!kadoka::shogi::runtime::is_valid_ulid(record.record_reference))
        throw std::invalid_argument("record_reference must be a GameRecord game_id (ULID)");
    if (record.sente == record.gote)
        throw std::invalid_argument("sente and gote must differ");
    // 秒読みと一手時間は、どちらか一方だけを指定する
    if (record.time_config.byoyomi_ms.has_value() == record.time_config.per_move_ms.has_value())
        throw std::invalid_argument("exactly one of byoyomi_ms or per_move_ms must be set");
    if (record.match_rules.empty() != record.match_rules_hash.empty() ||
        (!record.match_rules.empty() &&
         kadoka::shogi::runtime::hash_match_rules_record(record.match_rules) != record.match_rules_hash))
        throw std::invalid_argument("match_rules and match_rules_hash must match");
}

// {
//   責務: [serialize_match_record: 対局レコードを1行のJSONへ変換する]
//   処理: [1: validate_match_recordで検査する] [2: キー順を固定してJSONを組み立てる] [3: 文字列をエスケープする]
//   引数: [record: 変換する対局レコード]
//   戻り値: [改行を含まない1行のJSON文字列]
//   副作用: [なし]
//   エラー: [std::invalid_argument: 検査に失敗したとき]
// }
std::string serialize_match_record(const MatchRecord& record) {
    validate_match_record(record);
    std::string out = "{\"match_id\":";
    append_json_string(out, record.match_id, kMatchIdKey);
    out += ",\"sente\":";
    append_json_string(out, record.sente, kSenteKey);
    out += ",\"gote\":";
    append_json_string(out, record.gote, kGoteKey);
    out += ",\"time_config\":";
    serialize_time_config(out, record.time_config);
    out += ",\"result\":\"";
    out += result_name(record.result);
    out += "\",\"record_reference\":";
    append_json_string(out, record.record_reference, kRecordReferenceKey);
    if (!record.match_rules.empty()) {
        out += ",\"match_rules\":";
        append_json_string(out, record.match_rules, kMatchRulesKey);
        out += ",\"match_rules_hash\":";
        append_json_string(out, record.match_rules_hash, kMatchRulesHashKey);
    }
    out += "}";
    return out;
}

// {
//   責務: [parse_match_record: 1行のJSONを対局レコードへ変換する]
//   処理: [1: JSONとして解析する] [2: キーと型を検査する] [3: 結果文字列を変換する] [4: validate_match_recordで検査する]
//   引数: [line: 1行のJSON文字列]
//   戻り値: [復元した対局レコード]
//   副作用: [なし]
//   エラー: [std::invalid_argument: 形式不正、未知のキーや結果文字列、検査違反のとき]
// }
MatchRecord parse_match_record(const std::string& line) {
    Node root;
    try {
        root = kadoka::shogi::json::parse(line);
    } catch (const kadoka::shogi::json::ParseError& error) {
        throw std::invalid_argument(std::string("invalid JSON line: ") + error.what());
    }
    if (root.kind != Kind::Object)
        throw std::invalid_argument("match record must be a JSON object");
    require_only_keys(root, {kMatchIdKey, kSenteKey, kGoteKey, kTimeConfigKey, kResultKey, kRecordReferenceKey,
                             kMatchRulesKey, kMatchRulesHashKey});

    MatchRecord record;
    record.match_id = get_string(root, kMatchIdKey);
    record.sente = get_string(root, kSenteKey);
    record.gote = get_string(root, kGoteKey);
    record.time_config = parse_time_config(get_object(root, kTimeConfigKey));
    record.result = parse_result_name(get_string(root, kResultKey));
    record.record_reference = get_string(root, kRecordReferenceKey);
    if (root.find(kMatchRulesKey) != nullptr || root.find(kMatchRulesHashKey) != nullptr) {
        record.match_rules = get_string(root, kMatchRulesKey);
        record.match_rules_hash = get_string(root, kMatchRulesHashKey);
    }
    validate_match_record(record);
    return record;
}

// {
//   責務: [MatchResultStore: 保存先のパスを記録する]
//   引数: [path: JSON Linesの保存先ファイル（無くても良い。append時に作る）]
//   副作用: [なし。ファイルは開かない]
// }
MatchResultStore::MatchResultStore(std::filesystem::path path) : path_(std::move(path)) {}

// {
//   責務: [append: 対局レコードを検証して1行追記する]
//   処理: [1: validate_match_recordで検査する] [2: 既存のmatch_idと重複しないか確かめる] [3: 末尾が改行で終わらなければ改行を先に書く] [4: 1行のJSONとして追記する]
//   引数: [record: 追記する対局レコード]
//   戻り値: [なし]
//   副作用: [保存先ファイルへ1行追記し、無ければ作る。末尾改行が無いときは改行を1つ補う]
//   エラー: [std::invalid_argument: 検査違反、match_id重複、既存内容の形式不正のとき] [std::runtime_error: ファイルを開けないとき]
// }
void MatchResultStore::append(const MatchRecord& record) {
    const std::string line = serialize_match_record(record);
    for (const MatchRecord& existing : load()) {
        if (existing.match_id == record.match_id)
            throw std::invalid_argument("duplicate match_id: " + record.match_id);
    }
    const bool needs_newline = needs_leading_newline(path_);
    std::ofstream out(path_, std::ios::app | std::ios::binary);
    if (!out)
        throw std::runtime_error("cannot open match result store for append: " + path_.string());
    if (needs_newline)
        out << '\n';
    out << line << '\n';
    out.flush();
    if (!out)
        throw std::runtime_error("failed to write match result store: " + path_.string());
}

// {
//   責務: [load: 保存先の全対局レコードを読み込む]
//   処理: [1: ファイルが無ければ空を返す] [2: 行ごとにparse_match_recordする] [3: match_idの重複を検査する]
//   引数: なし
//   戻り値: [保存順の対局レコード一覧]
//   副作用: [なし]
//   エラー: [std::invalid_argument: 形式不正、または重複match_idがあるとき] [std::runtime_error: ファイルを開けないとき]
// }
std::vector<MatchRecord> MatchResultStore::load() const {
    std::vector<MatchRecord> records;
    if (!std::filesystem::exists(path_))
        return records;
    std::ifstream in(path_, std::ios::binary);
    if (!in)
        throw std::runtime_error("cannot open match result store: " + path_.string());

    std::set<std::string> seen_ids;
    std::string line;
    while (std::getline(in, line)) {
        MatchRecord record = parse_match_record(line);
        if (!seen_ids.insert(record.match_id).second)
            throw std::invalid_argument("duplicate match_id in store: " + record.match_id);
        records.push_back(std::move(record));
    }
    return records;
}

} // namespace kadoka::match_result_store
