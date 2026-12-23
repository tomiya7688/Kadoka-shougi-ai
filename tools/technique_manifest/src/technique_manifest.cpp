#include "kadoka/technique_manifest/technique_manifest.hpp"

#include "kadoka/json/json_document.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <initializer_list>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::technique {
namespace {

namespace json = ::kadoka::shogi::json;

// 仮の値: 入力全体の上限（バイト）。安全側の既定値（#209）
constexpr std::size_t kMaxInputBytes = std::size_t{1} << 20;

// 形式の識別子。変更は v2 として扱う
constexpr std::string_view kFormatName = "kadoka.technique_manifest.v1";

/*
{
  "責務": { "NameEntry": "列挙値と manifest 上の名前の対応を1行保持する" },
  "フィールド": { "value": "列挙値", "name": "manifest 上の名前" }
}
*/
template <typename Enum> struct NameEntry {
    Enum value;
    std::string_view name;
};

// 仮の値: 列挙値の名前は manifest の JSON と一致させる（#209）
constexpr std::array<NameEntry<Game>, 5> kGameNames{{{Game::shogi, "shogi"},
                                                     {Game::othello, "othello"},
                                                     {Game::mahjong, "mahjong"},
                                                     {Game::chess, "chess"},
                                                     {Game::tetris, "tetris"}}};
constexpr std::array<NameEntry<InformationType>, 2> kInformationNames{
    {{InformationType::perfect, "perfect"}, {InformationType::imperfect, "imperfect"}}};
constexpr std::array<NameEntry<Role>, 9> kRoleNames{{{Role::policy, "policy"},
                                                     {Role::value, "value"},
                                                     {Role::q, "q"},
                                                     {Role::search, "search"},
                                                     {Role::evaluator, "evaluator"},
                                                     {Role::trainer, "trainer"},
                                                     {Role::router, "router"},
                                                     {Role::orchestrator, "orchestrator"},
                                                     {Role::data, "data"}}};
constexpr std::array<NameEntry<Layer>, 4> kLayerNames{
    {{Layer::raw, "raw"}, {Layer::integrated, "integrated"}, {Layer::full, "full"}, {Layer::any, "any"}}};
constexpr std::array<NameEntry<Classification>, 3> kClassificationNames{
    {{Classification::pure, "pure"}, {Classification::reference, "reference"}, {Classification::learning, "learning"}}};
constexpr std::array<NameEntry<LearningMode>, 2> kLearningNames{
    {{LearningMode::none, "none"}, {LearningMode::carry_over, "carry_over"}}};
constexpr std::array<NameEntry<Cost>, 4> kCostNames{
    {{Cost::none, "none"}, {Cost::low, "low"}, {Cost::medium, "medium"}, {Cost::high, "high"}}};
constexpr std::array<NameEntry<Device>, 2> kDeviceNames{{{Device::cpu, "cpu"}, {Device::gpu, "gpu"}}};
constexpr std::array<NameEntry<Weight>, 2> kWeightNames{{{Weight::light, "light"}, {Weight::heavy, "heavy"}}};
constexpr std::array<NameEntry<Stochasticity>, 2> kStochasticityNames{
    {{Stochasticity::deterministic, "deterministic"}, {Stochasticity::stochastic, "stochastic"}}};
// 仮の値: 審査状態の名前は英語の識別子とする（#209）
constexpr std::array<NameEntry<ReviewStatus>, 4> kReviewNames{{{ReviewStatus::unreviewed, "unreviewed"},
                                                               {ReviewStatus::adopted, "adopted"},
                                                               {ReviewStatus::rejected, "rejected"},
                                                               {ReviewStatus::on_hold, "on_hold"}}};

// 仮の値: io_contract.input の固定集合。#205 4.2 の DecisionRequest に合わせる（#209）
constexpr std::array<std::string_view, 5> kInputItems{"state", "legal_moves", "limits", "history", "seed"};
// 仮の値: io_contract.output の固定集合。#205 4.2 の Decision に合わせる（#209）
constexpr std::array<std::string_view, 6> kOutputItems{"move", "score", "confidence", "nodes", "depth", "info"};
// 仮の値: adapter_capabilities の固定集合。#205 4.3 の Game Adapter に合わせる（#209）
constexpr std::array<std::string_view, 6> kCapabilityItems{"legal_moves",  "apply",     "outcome",
                                                           "side_to_move", "state_key", "features"};

// 読み込みで許す項目名（manifest の最上位）
constexpr std::array<std::string_view, 24> kTopLevelKeys{"format",
                                                         "technique_id",
                                                         "version",
                                                         "applicable_games",
                                                         "information_type",
                                                         "roles",
                                                         "layer",
                                                         "classification",
                                                         "learning",
                                                         "trainer_ref",
                                                         "training_required",
                                                         "training_cost",
                                                         "inference_cost",
                                                         "variants",
                                                         "stochasticity",
                                                         "confidence_support",
                                                         "checkpoint_support",
                                                         "io_contract",
                                                         "strengths",
                                                         "failure_modes",
                                                         "adapter_capabilities",
                                                         "source",
                                                         "experiment_evidence",
                                                         "cross_game_review_status"};
constexpr std::array<std::string_view, 3> kVariantKeys{"name", "device", "weight"};
constexpr std::array<std::string_view, 2> kCheckpointKeys{"supported", "required"};
constexpr std::array<std::string_view, 2> kIoKeys{"input", "output"};
constexpr std::array<std::string_view, 3> kSourceKeys{"project", "license", "reference"};
constexpr std::array<std::string_view, 2> kEvidenceKeys{"id", "summary"};

/*
{
  "責務": { "name_of": "列挙値を manifest 上の名前へ変換する" },
  "処理": ["表を先頭から照合する", "一致した名前を返す"],
  "引数": { "table": "列挙値と名前の対応表", "value": "変換する列挙値" },
  "戻り値": { "name": "manifest 上の名前。表に無ければ空" }
}
*/
template <typename Enum, std::size_t N>
std::string_view name_of(const std::array<NameEntry<Enum>, N>& table, const Enum value) {
    for (const auto& entry : table) {
        if (entry.value == value)
            return entry.name;
    }
    return {};
}

/*
{
  "責務": { "parse_name": "manifest 上の名前を列挙値へ変換する" },
  "処理": ["表を先頭から照合する", "一致した列挙値を返す"],
  "引数": { "table": "列挙値と名前の対応表", "text": "manifest 上の名前" },
  "戻り値": { "value": "一致した列挙値。無ければ empty" }
}
*/
template <typename Enum, std::size_t N>
std::optional<Enum> parse_name(const std::array<NameEntry<Enum>, N>& table, const std::string_view text) {
    for (const auto& entry : table) {
        if (entry.name == text)
            return entry.value;
    }
    return std::nullopt;
}

/*
{
  "責務": { "is_lower": "ASCII の小文字か判定する" },
  "引数": { "c": "判定する文字" },
  "戻り値": { "result": "a から z のいずれかなら true" }
}
*/
bool is_lower(const char c) {
    return c >= 'a' && c <= 'z';
}

/*
{
  "責務": { "is_digit": "ASCII の数字か判定する" },
  "引数": { "c": "判定する文字" },
  "戻り値": { "result": "0 から 9 のいずれかなら true" }
}
*/
bool is_digit(const char c) {
    return c >= '0' && c <= '9';
}

/*
{
  "責務": { "is_snake_identifier": "[a-z][a-z0-9_]* の形式か判定する" },
  "引数": { "part": "判定する文字列" },
  "戻り値": { "result": "形式に合えば true" }
}
*/
bool is_snake_identifier(const std::string_view part) {
    if (part.empty() || !is_lower(part.front()))
        return false;
    return std::all_of(part.begin(), part.end(), [](const char c) { return is_lower(c) || is_digit(c) || c == '_'; });
}

/*
{
  "責務": { "is_technique_id": "family.technique の形式か判定する（#209 仮の値）" },
  "処理": ["ドットをちょうど1つ含むか確認する", "両側が snake 形式か確認する"],
  "引数": { "id": "判定する technique_id" },
  "戻り値": { "result": "形式に合えば true" }
}
*/
bool is_technique_id(const std::string_view id) {
    const auto dot = id.find('.');
    if (dot == std::string_view::npos)
        return false;
    const auto family = id.substr(0, dot);
    const auto technique = id.substr(dot + 1);
    if (technique.find('.') != std::string_view::npos)
        return false;
    return is_snake_identifier(family) && is_snake_identifier(technique);
}

/*
{
  "責務": { "is_version": "major.minor.patch（各部は数字1つ以上）の形式か判定する（#209 仮の値）" },
  "処理": ["ドットで区切る", "区切りが3つで、各部が数字だけかを確認する"],
  "引数": { "version": "判定する版" },
  "戻り値": { "result": "形式に合えば true" }
}
*/
bool is_version(const std::string_view version) {
    std::size_t parts = 0;
    std::size_t start = 0;
    for (std::size_t index = 0; index <= version.size(); ++index) {
        if (index == version.size() || version[index] == '.') {
            const auto part = version.substr(start, index - start);
            if (part.empty() || !std::all_of(part.begin(), part.end(), is_digit))
                return false;
            ++parts;
            start = index + 1;
        }
    }
    return parts == 3;
}

/*
{
  "責務": { "is_variant_name": "実行形態の名前が [a-z0-9][a-z0-9_-]* の形式か判定する（#209 仮の値）" },
  "引数": { "name": "判定する名前" },
  "戻り値": { "result": "形式に合えば true" }
}
*/
bool is_variant_name(const std::string_view name) {
    if (name.empty() || !(is_lower(name.front()) || is_digit(name.front())))
        return false;
    return std::all_of(name.begin(), name.end(),
                       [](const char c) { return is_lower(c) || is_digit(c) || c == '_' || c == '-'; });
}

/*
{
  "責務": { "has_duplicate": "一覧に同じ値が2つ以上あるか判定する" },
  "処理": ["集合に入れて要素数の差を見る"],
  "引数": { "items": "判定する一覧" },
  "戻り値": { "result": "重複があれば true" }
}
*/
template <typename T> bool has_duplicate(const std::vector<T>& items) {
    const std::set<T> unique(items.begin(), items.end());
    return unique.size() != items.size();
}

/*
{
  "責務": { "all_in": "一覧の全要素が固定集合に含まれるか判定する" },
  "引数": { "items": "判定する一覧", "allowed": "固定集合" },
  "戻り値": { "result": "全要素が含まれれば true" }
}
*/
template <std::size_t N>
bool all_in(const std::vector<std::string>& items, const std::array<std::string_view, N>& allowed) {
    return std::all_of(items.begin(), items.end(), [&allowed](const std::string& item) {
        return std::find(allowed.begin(), allowed.end(), std::string_view(item)) != allowed.end();
    });
}

/*
{
  "責務": { "check_utf8": "文字列が妥当な UTF-8 か検査し、違反を一覧へ追加する" },
  "引数": { "errors": "違反を追加する一覧", "field": "項目名", "text": "検査する文字列" }
}
*/
void check_utf8(std::vector<std::string>& errors, const std::string_view field, const std::string_view text) {
    if (json::first_invalid_utf8_offset(text) != std::string_view::npos)
        errors.push_back(std::string(field) + ": UTF-8 として不正です");
}

/*
{
  "責務": { "check_choice_list": "固定集合から選ぶ一覧を検査する（1件以上、重複なし、所属）" },
  "引数": { "errors": "違反を追加する一覧", "field": "項目名", "items": "検査する一覧", "allowed": "固定集合" }
}
*/
template <std::size_t N>
void check_choice_list(std::vector<std::string>& errors, const std::string_view field,
                       const std::vector<std::string>& items, const std::array<std::string_view, N>& allowed) {
    if (items.empty())
        errors.push_back(std::string(field) + ": 1件以上必要です");
    if (has_duplicate(items))
        errors.push_back(std::string(field) + ": 重複した項目があります");
    if (!all_in(items, allowed))
        errors.push_back(std::string(field) + ": 固定集合に無い項目があります");
}

/*
{
  "責務": { "check_enum_list": "列挙値の一覧を検査する（1件以上、重複なし）" },
  "引数": { "errors": "違反を追加する一覧", "field": "項目名", "items": "検査する一覧" }
}
*/
template <typename Enum>
void check_enum_list(std::vector<std::string>& errors, const std::string_view field, const std::vector<Enum>& items) {
    if (items.empty())
        errors.push_back(std::string(field) + ": 1件以上必要です");
    if (has_duplicate(items))
        errors.push_back(std::string(field) + ": 重複した項目があります");
}

/*
{
  "責務": { "join_errors": "違反の一覧を1つの文へ連結する" },
  "引数": { "errors": "違反の一覧" },
  "戻り値": { "text": "「; 」で連結した文" }
}
*/
std::string join_errors(const std::vector<std::string>& errors) {
    std::string text;
    for (std::size_t index = 0; index < errors.size(); ++index) {
        if (index > 0)
            text += "; ";
        text += errors[index];
    }
    return text;
}

/*
{
  "責務": { "json_string": "文字列を JSON の文字列リテラルへ escape する" },
  "処理": ["引用符と逆スラッシュを escape する", "制御文字を escape する", "それ以外はそのまま写す"],
  "引数": { "text": "escape する文字列" },
  "戻り値": { "literal": "両側を引用符で囲んだ JSON の文字列" }
}
*/
std::string json_string(const std::string_view text) {
    std::string literal = "\"";
    for (const char raw : text) {
        const auto c = static_cast<unsigned char>(raw);
        switch (c) {
        case '"':
            literal += "\\\"";
            break;
        case '\\':
            literal += "\\\\";
            break;
        case '\n':
            literal += "\\n";
            break;
        case '\r':
            literal += "\\r";
            break;
        case '\t':
            literal += "\\t";
            break;
        case '\b':
            literal += "\\b";
            break;
        case '\f':
            literal += "\\f";
            break;
        default:
            if (c < 0x20U) {
                // 制御文字は \u00XX の形で書く
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(c));
                literal += buffer;
            } else {
                literal.push_back(raw);
            }
            break;
        }
    }
    literal.push_back('"');
    return literal;
}

/*
{
  "責務": { "json_bool": "真偽値を JSON の真偽リテラルへ変換する" },
  "引数": { "value": "変換する真偽値" },
  "戻り値": { "literal": "true または false" }
}
*/
std::string json_bool(const bool value) {
    return value ? "true" : "false";
}

/*
{
  "責務": { "json_object": "項目の一覧を固定順の JSON オブジェクトへ組み立てる" },
  "処理": ["各キーを escape して値と組にする", "カンマで連結して波括弧で囲む"],
  "引数": { "fields": "キーと、すでに JSON 化した値の組の一覧（順序を保つ）" },
  "戻り値": { "object": "JSON オブジェクトの文字列" }
}
*/
std::string json_object(const std::vector<std::pair<std::string_view, std::string>>& fields) {
    std::string object = "{";
    for (std::size_t index = 0; index < fields.size(); ++index) {
        if (index > 0)
            object.push_back(',');
        object += json_string(fields[index].first);
        object.push_back(':');
        object += fields[index].second;
    }
    object.push_back('}');
    return object;
}

/*
{
  "責務": { "json_string_array": "文字列の一覧を JSON 配列へ変換する" },
  "引数": { "items": "変換する文字列の一覧" },
  "戻り値": { "array": "JSON 配列の文字列" }
}
*/
std::string json_string_array(const std::vector<std::string>& items) {
    std::string array = "[";
    for (std::size_t index = 0; index < items.size(); ++index) {
        if (index > 0)
            array.push_back(',');
        array += json_string(items[index]);
    }
    array.push_back(']');
    return array;
}

/*
{
  "責務": { "json_enum_array": "列挙値の一覧を manifest の名前の JSON 配列へ変換する" },
  "引数": { "table": "列挙値と名前の対応表", "items": "変換する列挙値の一覧" },
  "戻り値": { "array": "JSON 配列の文字列" }
}
*/
template <typename Enum, std::size_t N>
std::string json_enum_array(const std::array<NameEntry<Enum>, N>& table, const std::vector<Enum>& items) {
    std::vector<std::string> names;
    names.reserve(items.size());
    for (const auto item : items)
        names.emplace_back(name_of(table, item));
    return json_string_array(names);
}

/*
{
  "責務": { "require_keys": "オブジェクトの項目名が許された集合に含まれるか検査する" },
  "処理": ["オブジェクトであることを確かめる", "未知の項目名があれば拒否する"],
  "引数": { "node": "検査する JSON 値", "name": "エラー表示用の項目名", "allowed": "許す項目名の集合" },
  "エラー": { "std::runtime_error": "オブジェクトでない、または未知の項目がある" }
}
*/
template <std::size_t N>
void require_keys(const json::Node& node, const std::string_view name, const std::array<std::string_view, N>& allowed) {
    if (node.kind != json::Kind::Object)
        throw std::runtime_error(std::string(name) + ": オブジェクトが必要です");
    for (const auto& key : node.keys) {
        if (std::find(allowed.begin(), allowed.end(), std::string_view(key)) == allowed.end())
            throw std::runtime_error(std::string(name) + ": 未知の項目です: " + key);
    }
}

/*
{
  "責務": { "member": "オブジェクトから必須の項目を取り出す" },
  "引数": { "object": "探す JSON オブジェクト", "key": "項目名" },
  "戻り値": { "node": "項目の値への参照" },
  "エラー": { "std::runtime_error": "項目が無い" }
}
*/
const json::Node& member(const json::Node& object, const std::string_view key) {
    const json::Node* node = object.find(key);
    if (node == nullptr)
        throw std::runtime_error("欠けている項目があります: " + std::string(key));
    return *node;
}

/*
{
  "責務": { "read_string": "JSON 値を文字列として読む" },
  "引数": { "node": "読む JSON 値", "name": "エラー表示用の項目名" },
  "戻り値": { "text": "復号済みの文字列" },
  "エラー": { "std::runtime_error": "文字列でない" }
}
*/
std::string read_string(const json::Node& node, const std::string_view name) {
    if (node.kind != json::Kind::String)
        throw std::runtime_error(std::string(name) + ": 文字列が必要です");
    return node.text;
}

/*
{
  "責務": { "read_optional_string": "文字列または null を読む" },
  "引数": { "node": "読む JSON 値", "name": "エラー表示用の項目名" },
  "戻り値": { "text": "文字列。null なら empty" },
  "エラー": { "std::runtime_error": "文字列でも null でもない" }
}
*/
std::optional<std::string> read_optional_string(const json::Node& node, const std::string_view name) {
    if (node.kind == json::Kind::Null)
        return std::nullopt;
    return read_string(node, name);
}

/*
{
  "責務": { "read_bool": "JSON 値を真偽値として読む" },
  "引数": { "node": "読む JSON 値", "name": "エラー表示用の項目名" },
  "戻り値": { "value": "真偽値" },
  "エラー": { "std::runtime_error": "真偽値でない" }
}
*/
bool read_bool(const json::Node& node, const std::string_view name) {
    if (node.kind != json::Kind::Boolean)
        throw std::runtime_error(std::string(name) + ": 真偽値が必要です");
    return node.boolean;
}

/*
{
  "責務": { "read_string_array": "JSON 配列を文字列の一覧として読む" },
  "引数": { "node": "読む JSON 値", "name": "エラー表示用の項目名" },
  "戻り値": { "items": "文字列の一覧" },
  "エラー": { "std::runtime_error": "配列でない、または要素が文字列でない" }
}
*/
std::vector<std::string> read_string_array(const json::Node& node, const std::string_view name) {
    if (node.kind != json::Kind::Array)
        throw std::runtime_error(std::string(name) + ": 配列が必要です");
    std::vector<std::string> items;
    for (const auto& child : node.values)
        items.push_back(read_string(child, name));
    return items;
}

/*
{
  "責務": { "read_enum": "文字列を列挙値へ変換して読む" },
  "引数": { "node": "読む JSON 値", "name": "エラー表示用の項目名", "table": "列挙値と名前の対応表" },
  "戻り値": { "value": "列挙値" },
  "エラー": { "std::runtime_error": "文字列でない、または表に無い名前" }
}
*/
template <typename Enum, std::size_t N>
Enum read_enum(const json::Node& node, const std::string_view name, const std::array<NameEntry<Enum>, N>& table) {
    const auto text = read_string(node, name);
    const auto value = parse_name(table, text);
    if (!value)
        throw std::runtime_error(std::string(name) + ": 未知の値です: " + text);
    return *value;
}

/*
{
  "責務": { "read_enum_array": "文字列の配列を列挙値の一覧として読む" },
  "引数": { "node": "読む JSON 値", "name": "エラー表示用の項目名", "table": "列挙値と名前の対応表" },
  "戻り値": { "items": "列挙値の一覧" },
  "エラー": { "std::runtime_error": "配列でない、または表に無い名前" }
}
*/
template <typename Enum, std::size_t N>
std::vector<Enum> read_enum_array(const json::Node& node, const std::string_view name,
                                  const std::array<NameEntry<Enum>, N>& table) {
    if (node.kind != json::Kind::Array)
        throw std::runtime_error(std::string(name) + ": 配列が必要です");
    std::vector<Enum> items;
    for (const auto& child : node.values)
        items.push_back(read_enum(child, name, table));
    return items;
}

/*
{
  "責務": { "read_variant": "実行形態の1件を読む" },
  "引数": { "node": "読む JSON オブジェクト" },
  "戻り値": { "variant": "読んだ実行形態" },
  "エラー": { "std::runtime_error": "項目の欠落・未知の項目・型や値の違い" }
}
*/
Variant read_variant(const json::Node& node) {
    require_keys(node, "variants[]", kVariantKeys);
    Variant variant;
    variant.name = read_string(member(node, "name"), "variants[].name");
    variant.device = read_enum(member(node, "device"), "variants[].device", kDeviceNames);
    variant.weight = read_enum(member(node, "weight"), "variants[].weight", kWeightNames);
    return variant;
}

/*
{
  "責務": { "read_experiment_evidence": "実験の証拠の1件を読む" },
  "引数": { "node": "読む JSON オブジェクト" },
  "戻り値": { "evidence": "読んだ実験の証拠" },
  "エラー": { "std::runtime_error": "項目の欠落・未知の項目・型の違い" }
}
*/
ExperimentEvidence read_experiment_evidence(const json::Node& node) {
    require_keys(node, "experiment_evidence[]", kEvidenceKeys);
    ExperimentEvidence evidence;
    evidence.id = read_string(member(node, "id"), "experiment_evidence[].id");
    evidence.summary = read_string(member(node, "summary"), "experiment_evidence[].summary");
    return evidence;
}

} // namespace

/*
{
  "責務": { "validate_manifest": "Manifest の制約（検査規則 V1〜V13）を検査し、違反の一覧を返す" },
  "処理": [
    "形式・識別子・版の形式を検査する",
    "一覧の空・重複と固定集合への所属を検査する",
    "分類・学習・checkpoint・コストの組み合わせを検査する",
    "出典・実験の証拠・審査状態を検査する",
    "文字列の UTF-8 を検査する"
  ],
  "引数": { "manifest": "検査する Manifest" },
  "戻り値": { "errors": "違反の説明（フィールド名つき）。空なら問題なし" }
}
*/
std::vector<std::string> validate_manifest(const TechniqueManifest& manifest) {
    std::vector<std::string> errors;

    // V1・V2: 形式と識別子
    if (manifest.format != kFormatName)
        errors.push_back("format: kadoka.technique_manifest.v1 である必要があります");
    if (!is_technique_id(manifest.technique_id))
        errors.push_back("technique_id: family.technique の形式が必要です");
    if (!is_version(manifest.version))
        errors.push_back("version: major.minor.patch の数字が必要です");
    check_utf8(errors, "technique_id", manifest.technique_id);
    check_utf8(errors, "version", manifest.version);

    // V3: 列挙値の一覧
    check_enum_list(errors, "applicable_games", manifest.applicable_games);
    check_enum_list(errors, "roles", manifest.roles);
    check_choice_list(errors, "io_contract.input", manifest.io_contract.input, kInputItems);
    check_choice_list(errors, "io_contract.output", manifest.io_contract.output, kOutputItems);
    check_choice_list(errors, "adapter_capabilities", manifest.adapter_capabilities, kCapabilityItems);

    // V4: 実行形態の名前
    if (manifest.variants.empty())
        errors.push_back("variants: 1件以上必要です");
    std::vector<std::string> variant_names;
    for (const auto& variant : manifest.variants) {
        if (!is_variant_name(variant.name))
            errors.push_back("variants.name: 形式に合いません: " + variant.name);
        check_utf8(errors, "variants.name", variant.name);
        variant_names.push_back(variant.name);
    }
    if (has_duplicate(variant_names))
        errors.push_back("variants.name: 重複した名前があります");

    // 自由記述の一覧と出典
    for (const auto& item : manifest.strengths) {
        if (item.empty())
            errors.push_back("strengths: 空の項目があります");
        check_utf8(errors, "strengths", item);
    }
    for (const auto& item : manifest.failure_modes) {
        if (item.empty())
            errors.push_back("failure_modes: 空の項目があります");
        check_utf8(errors, "failure_modes", item);
    }
    if (manifest.source.project.empty())
        errors.push_back("source.project: 空にできません");
    if (manifest.source.license.empty())
        errors.push_back("source.license: 空にできません");
    check_utf8(errors, "source.project", manifest.source.project);
    check_utf8(errors, "source.license", manifest.source.license);
    check_utf8(errors, "source.reference", manifest.source.reference);

    // V11: 実験の証拠
    std::vector<std::string> evidence_ids;
    for (const auto& evidence : manifest.experiment_evidence) {
        if (evidence.id.empty() || evidence.summary.empty())
            errors.push_back("experiment_evidence: id と summary は空にできません");
        check_utf8(errors, "experiment_evidence.id", evidence.id);
        check_utf8(errors, "experiment_evidence.summary", evidence.summary);
        evidence_ids.push_back(evidence.id);
    }
    if (has_duplicate(evidence_ids))
        errors.push_back("experiment_evidence.id: 重複した識別子があります");

    // V7: Trainer の参照
    if (manifest.trainer_ref && !is_technique_id(*manifest.trainer_ref))
        errors.push_back("trainer_ref: family.technique の形式が必要です");
    if (manifest.trainer_ref)
        check_utf8(errors, "trainer_ref", *manifest.trainer_ref);

    // V5: 分類と持ち越しの対応
    const bool carries_over = manifest.learning == LearningMode::carry_over;
    const bool is_learning = manifest.classification == Classification::learning;
    if (!carries_over && is_learning)
        errors.push_back("classification: learning は learning が carry_over の時だけ使えます");
    if (carries_over && !is_learning)
        errors.push_back("classification: learning が carry_over の時は learning にする必要があります");

    // V6: 持ち越しを行う手法に必要な条件
    if (carries_over) {
        if (!manifest.trainer_ref)
            errors.push_back("trainer_ref: carry_over の手法では必要です");
        if (!manifest.training_required)
            errors.push_back("training_required: carry_over の手法では真である必要があります");
        if (!manifest.checkpoint_support.supported)
            errors.push_back("checkpoint_support.supported: carry_over の手法では真である必要があります");
        if (manifest.training_cost == Cost::none)
            errors.push_back("training_cost: carry_over の手法では none にできません");
    }

    // V8: 学習が不要なら学習コストは無い
    if (!manifest.training_required && manifest.training_cost != Cost::none)
        errors.push_back("training_cost: training_required が偽なら none である必要があります");

    // V9: 必須の checkpoint は対応している
    if (manifest.checkpoint_support.required && !manifest.checkpoint_support.supported)
        errors.push_back("checkpoint_support: required が真なら supported も真である必要があります");

    // V12: 採用は移植先の証拠が無ければ成立しない（#205 4.7）
    if (manifest.cross_game_review_status == ReviewStatus::adopted && manifest.experiment_evidence.empty())
        errors.push_back("cross_game_review_status: adopted には experiment_evidence が1件以上必要です");

    return errors;
}

/*
{
  "責務": { "serialize_manifest": "検査済みの Manifest を固定順序の JSON 文字列へ変換する" },
  "処理": ["validate_manifest で検査する", "固定の項目順で JSON を組み立てる", "文字列を JSON の規則で escape する"],
  "引数": { "manifest": "JSON にする Manifest" },
  "戻り値": { "json": "Manifest の JSON 文字列" },
  "エラー": { "std::invalid_argument": "検査に違反する Manifest" }
}
*/
std::string serialize_manifest(const TechniqueManifest& manifest) {
    const auto errors = validate_manifest(manifest);
    if (!errors.empty())
        throw std::invalid_argument(join_errors(errors));

    std::string trainer = "null";
    if (manifest.trainer_ref)
        trainer = json_string(*manifest.trainer_ref);

    std::string variants = "[";
    for (std::size_t index = 0; index < manifest.variants.size(); ++index) {
        const auto& variant = manifest.variants[index];
        if (index > 0)
            variants.push_back(',');
        variants += json_object({{"name", json_string(variant.name)},
                                 {"device", json_string(name_of(kDeviceNames, variant.device))},
                                 {"weight", json_string(name_of(kWeightNames, variant.weight))}});
    }
    variants.push_back(']');

    std::string evidence = "[";
    for (std::size_t index = 0; index < manifest.experiment_evidence.size(); ++index) {
        const auto& item = manifest.experiment_evidence[index];
        if (index > 0)
            evidence.push_back(',');
        evidence += json_object({{"id", json_string(item.id)}, {"summary", json_string(item.summary)}});
    }
    evidence.push_back(']');

    const auto checkpoint = json_object({{"supported", json_bool(manifest.checkpoint_support.supported)},
                                         {"required", json_bool(manifest.checkpoint_support.required)}});
    const auto io = json_object({{"input", json_string_array(manifest.io_contract.input)},
                                 {"output", json_string_array(manifest.io_contract.output)}});
    const auto source = json_object({{"project", json_string(manifest.source.project)},
                                     {"license", json_string(manifest.source.license)},
                                     {"reference", json_string(manifest.source.reference)}});

    return json_object({
        {"format", json_string(manifest.format)},
        {"technique_id", json_string(manifest.technique_id)},
        {"version", json_string(manifest.version)},
        {"applicable_games", json_enum_array(kGameNames, manifest.applicable_games)},
        {"information_type", json_string(name_of(kInformationNames, manifest.information_type))},
        {"roles", json_enum_array(kRoleNames, manifest.roles)},
        {"layer", json_string(name_of(kLayerNames, manifest.layer))},
        {"classification", json_string(name_of(kClassificationNames, manifest.classification))},
        {"learning", json_string(name_of(kLearningNames, manifest.learning))},
        {"trainer_ref", trainer},
        {"training_required", json_bool(manifest.training_required)},
        {"training_cost", json_string(name_of(kCostNames, manifest.training_cost))},
        {"inference_cost", json_string(name_of(kCostNames, manifest.inference_cost))},
        {"variants", variants},
        {"stochasticity", json_string(name_of(kStochasticityNames, manifest.stochasticity))},
        {"confidence_support", json_bool(manifest.confidence_support)},
        {"checkpoint_support", checkpoint},
        {"io_contract", io},
        {"strengths", json_string_array(manifest.strengths)},
        {"failure_modes", json_string_array(manifest.failure_modes)},
        {"adapter_capabilities", json_string_array(manifest.adapter_capabilities)},
        {"source", source},
        {"experiment_evidence", evidence},
        {"cross_game_review_status", json_string(name_of(kReviewNames, manifest.cross_game_review_status))},
    });
}

/*
{
  "責務": { "deserialize_manifest": "JSON 文字列から Manifest を読み込み、検査する" },
  "処理": [
    "JSON 構文と入力サイズを検査する（上限は 1 MiB。#209 仮の値）",
    "未知のキーと型の違いを拒否しながら項目を読む",
    "列挙値を名前から変換する",
    "validate_manifest で検査する"
  ],
  "引数": { "json": "読み込む JSON 文字列" },
  "戻り値": { "manifest": "読み込んで検査済みの Manifest" },
  "エラー": { "std::runtime_error": "構文・上限・未知のキー・型の違い・未知の列挙値・検査違反のいずれか" }
}
*/
TechniqueManifest deserialize_manifest(const std::string_view text) {
    json::ParseOptions options;
    options.max_input_bytes = kMaxInputBytes;
    const json::Node root = json::parse(text, options);
    require_keys(root, "manifest", kTopLevelKeys);

    TechniqueManifest manifest;
    manifest.format = read_string(member(root, "format"), "format");
    manifest.technique_id = read_string(member(root, "technique_id"), "technique_id");
    manifest.version = read_string(member(root, "version"), "version");
    manifest.applicable_games = read_enum_array(member(root, "applicable_games"), "applicable_games", kGameNames);
    manifest.information_type = read_enum(member(root, "information_type"), "information_type", kInformationNames);
    manifest.roles = read_enum_array(member(root, "roles"), "roles", kRoleNames);
    manifest.layer = read_enum(member(root, "layer"), "layer", kLayerNames);
    manifest.classification = read_enum(member(root, "classification"), "classification", kClassificationNames);
    manifest.learning = read_enum(member(root, "learning"), "learning", kLearningNames);
    manifest.trainer_ref = read_optional_string(member(root, "trainer_ref"), "trainer_ref");
    manifest.training_required = read_bool(member(root, "training_required"), "training_required");
    manifest.training_cost = read_enum(member(root, "training_cost"), "training_cost", kCostNames);
    manifest.inference_cost = read_enum(member(root, "inference_cost"), "inference_cost", kCostNames);

    const auto& variants = member(root, "variants");
    if (variants.kind != json::Kind::Array)
        throw std::runtime_error("variants: 配列が必要です");
    for (const auto& item : variants.values)
        manifest.variants.push_back(read_variant(item));

    manifest.stochasticity = read_enum(member(root, "stochasticity"), "stochasticity", kStochasticityNames);
    manifest.confidence_support = read_bool(member(root, "confidence_support"), "confidence_support");

    const auto& checkpoint = member(root, "checkpoint_support");
    require_keys(checkpoint, "checkpoint_support", kCheckpointKeys);
    manifest.checkpoint_support.supported = read_bool(member(checkpoint, "supported"), "checkpoint_support.supported");
    manifest.checkpoint_support.required = read_bool(member(checkpoint, "required"), "checkpoint_support.required");

    const auto& io = member(root, "io_contract");
    require_keys(io, "io_contract", kIoKeys);
    manifest.io_contract.input = read_string_array(member(io, "input"), "io_contract.input");
    manifest.io_contract.output = read_string_array(member(io, "output"), "io_contract.output");

    manifest.strengths = read_string_array(member(root, "strengths"), "strengths");
    manifest.failure_modes = read_string_array(member(root, "failure_modes"), "failure_modes");
    manifest.adapter_capabilities = read_string_array(member(root, "adapter_capabilities"), "adapter_capabilities");

    const auto& source = member(root, "source");
    require_keys(source, "source", kSourceKeys);
    manifest.source.project = read_string(member(source, "project"), "source.project");
    manifest.source.license = read_string(member(source, "license"), "source.license");
    manifest.source.reference = read_string(member(source, "reference"), "source.reference");

    const auto& evidence = member(root, "experiment_evidence");
    if (evidence.kind != json::Kind::Array)
        throw std::runtime_error("experiment_evidence: 配列が必要です");
    for (const auto& item : evidence.values)
        manifest.experiment_evidence.push_back(read_experiment_evidence(item));

    manifest.cross_game_review_status =
        read_enum(member(root, "cross_game_review_status"), "cross_game_review_status", kReviewNames);

    const auto errors = validate_manifest(manifest);
    if (!errors.empty())
        throw std::runtime_error(join_errors(errors));
    return manifest;
}

} // namespace kadoka::technique
