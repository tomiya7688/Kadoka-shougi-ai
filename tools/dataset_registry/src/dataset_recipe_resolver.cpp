#include "kadoka/dataset/dataset_recipe_resolver.hpp"

#include "kadoka/dataset/dataset_transformer.hpp"
#include "kadoka/json/json_document.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace kadoka::dataset {
namespace {

/* { "責務": { "kShareTolerance": "正規化重みの照合と上限判定で許す丸め誤差" } } */
constexpr double kShareTolerance = 1e-9;

/* { "責務": { "is_positive_finite": "値が有限かつ0より大きいかを判定する" }, "戻り値": { "result": "有限かつ正ならtrue"
 } } */
bool is_positive_finite(double value) noexcept {
    // NaNは比較が常に偽になるため有限性の判定と併用する
    return std::isfinite(value) && value > 0.0;
}

/* { "責務": { "sum_weights": "エントリ列の重みを先頭から順に加算する" }, "処理":
 ["順序を固定し直列化と読み戻しの合計を一致させる"] } */
double sum_weights(const std::vector<ResolvedDatasetEntry>& entries) {
    double total = 0.0;
    for (const auto& entry : entries) {
        total += entry.weight;
    }
    return total;
}

/*
{
  "責務": {
    "validate_plan": "解決済み計画の版・値・並び順・合計を検証する"
  },
  "処理": [
    "版が1であることを確認する",
    "エントリが空でなく、識別子と重みと正規化重みが妥当か確認する",
    "dataset_idが昇順で重複しないことを確認する",
    "合計件数と合計重みをエントリから再計算した値と照合する",
    "正規化重みが weight / total_weight と誤差1e-9以内で一致し、合計が1になることを確認する"
  ],
  "引数": {
    "plan": "検証する計画"
  },
  "エラー": {
    "不整合": "std::invalid_argumentを送出する"
  }
}
*/
void validate_plan(const ResolvedDatasetPlan& plan) {
    if (plan.schema_version != kResolvedPlanSchemaVersion) {
        throw std::invalid_argument("未対応の計画versionです");
    }
    if (plan.entries.empty()) {
        throw std::invalid_argument("計画のentriesが空です");
    }
    std::uint64_t total_records = 0;
    for (std::size_t i = 0; i < plan.entries.size(); ++i) {
        const auto& entry = plan.entries[i];
        if (entry.dataset_id.empty() || entry.digest.empty()) {
            throw std::invalid_argument("dataset_idとdigestは空にできません");
        }
        if (!is_positive_finite(entry.weight)) {
            throw std::invalid_argument("重みは有限かつ正である必要があります");
        }
        if (!std::isfinite(entry.normalized_weight) || entry.normalized_weight < 0.0 || entry.normalized_weight > 1.0) {
            throw std::invalid_argument("正規化重みは0以上1以下である必要があります");
        }
        // 昇順かつ重複なしであることを確認する
        if (i > 0 && !(plan.entries[i - 1].dataset_id < entry.dataset_id)) {
            throw std::invalid_argument("entriesはdataset_idの昇順で重複があってはいけません");
        }
        if (entry.record_count > std::numeric_limits<std::uint64_t>::max() - total_records) {
            throw std::invalid_argument("合計件数がオーバーフローしています");
        }
        total_records += entry.record_count;
    }
    if (total_records != plan.total_record_count) {
        throw std::invalid_argument("total_record_countがentriesの合計と一致しません");
    }
    if (sum_weights(plan.entries) != plan.total_weight) {
        throw std::invalid_argument("total_weightがentriesの合計と一致しません");
    }

    // 正規化重みは weight / total_weight と一致し、全体の合計が1になる必要がある。
    // 改ざんされた重みを通さないため、各値を再計算して許容誤差1e-9で照合する
    double normalized_sum = 0.0;
    for (const auto& entry : plan.entries) {
        const double expected = entry.weight / plan.total_weight;
        if (!(std::fabs(entry.normalized_weight - expected) <= kShareTolerance)) {
            throw std::invalid_argument("正規化重みがweight/total_weightと一致しません");
        }
        normalized_sum += entry.normalized_weight;
    }
    if (!(std::fabs(normalized_sum - 1.0) <= kShareTolerance)) {
        throw std::invalid_argument("正規化重みの合計が1になりません");
    }
}

/* { "責務": { "json_quote": "文字列をJSONの文字列リテラルに変換する" }, "処理":
 ["二重引用符と反斜線と制御文字を退避する"] } */
std::string json_quote(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (c == '"') {
            out += "\\\"";
        } else if (c == '\\') {
            out += "\\\\";
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else if (c == '\t') {
            out += "\\t";
        } else if (byte < 0x20) {
            char buf[16];
            std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned int>(byte));
            out += buf;
        } else {
            out.push_back(c);
        }
    }
    out.push_back('"');
    return out;
}

/*
{
  "責務": {
    "format_double": "実数を読み戻しで同じ値になる十進表記にする"
  },
  "処理": [
    "17桁の有効数字で書式化する"
  ]
}
*/
std::string format_double(double value) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.17g", value);
    return std::string(buf);
}

/*
{
  "責務": {
    "JsonValue": "解析済みJSONの1値を保持する"
  },
  "フィールド": {
    "kind": "値の種類",
    "boolean": "真偽値",
    "text": "文字列値、または数値の元の表記",
    "items": "配列の要素",
    "keys": "オブジェクトのキー。valuesと同じ位置に対応する",
    "values": "オブジェクトの値"
  }
}
*/
struct JsonValue {
    enum class Kind : std::uint8_t { null_value, boolean, number, string, array, object };
    Kind kind{Kind::null_value};
    bool boolean{false};
    std::string text;
    std::vector<JsonValue> items;
    std::vector<std::string> keys;
    std::vector<JsonValue> values;
};

/*
{
  "責務": "共通JSONコアの解析結果を、このファイルの JsonValue へ変換する",
  "引数": {
    "node": "共通コアが返した解析結果"
  },
  "戻り値": {
    "value": "同じ内容の JsonValue"
  },
  "補足": "数値は原文のまま text に入れる。Object のキーは共通コアが重複を拒否済み"
}
*/
JsonValue to_json_value(const kadoka::shogi::json::Node& node) {
    JsonValue value;
    switch (node.kind) {
    case kadoka::shogi::json::Kind::Null:
        value.kind = JsonValue::Kind::null_value;
        break;
    case kadoka::shogi::json::Kind::Boolean:
        value.kind = JsonValue::Kind::boolean;
        value.boolean = node.boolean;
        break;
    case kadoka::shogi::json::Kind::Number:
        value.kind = JsonValue::Kind::number;
        value.text = node.text;
        break;
    case kadoka::shogi::json::Kind::String:
        value.kind = JsonValue::Kind::string;
        value.text = node.text;
        break;
    case kadoka::shogi::json::Kind::Array:
        value.kind = JsonValue::Kind::array;
        for (const auto& child : node.values) {
            value.items.push_back(to_json_value(child));
        }
        break;
    case kadoka::shogi::json::Kind::Object:
        value.kind = JsonValue::Kind::object;
        value.keys = node.keys;
        for (const auto& child : node.values) {
            value.values.push_back(to_json_value(child));
        }
        break;
    }
    return value;
}

/*
{
  "責務": "読み込むJSON文字列を共通コアで厳格に解析し、JsonValue として返す",
  "引数": {
    "text": "解析するJSON文字列"
  },
  "戻り値": {
    "value": "解析したJSON値"
  },
  "エラー": {
    "構文エラー": "std::invalid_argument を送出する。メッセージは 'JSON解析エラー: 理由 位置=N' の形式"
  },
  "補足": "入れ子は32段まで、\\u の ASCII 以外は拒否する。重複キーと末尾の余分な文字も共通コアが拒否する"
}
*/
JsonValue parse_json_document(std::string_view text) {
    kadoka::shogi::json::ParseOptions options;
    options.max_depth = 32;
    options.ascii_unicode_escapes_only = true;
    try {
        return to_json_value(kadoka::shogi::json::parse(text, options));
    } catch (const kadoka::shogi::json::ParseError& error) {
        throw std::invalid_argument(std::string("JSON解析エラー: ") + error.message() +
                                    " 位置=" + std::to_string(error.offset()));
    }
}

/* { "責務": { "required_member": "オブジェクトから必須キーの値を取り出す" }, "エラー": { "キーが無い":
 "std::invalid_argumentを送出する" } } */
const JsonValue& required_member(const JsonValue& object, std::string_view key) {
    for (std::size_t i = 0; i < object.keys.size(); ++i) {
        if (object.keys[i] == key) {
            return object.values[i];
        }
    }
    throw std::invalid_argument("必須キーがありません: " + std::string(key));
}

/* { "責務": { "expect_object": "値がオブジェクトで、許可外のキーが無いことを確認する" }, "エラー": {
 "型違い・未知のキー": "std::invalid_argumentを送出する" } } */
void expect_object(const JsonValue& value, std::initializer_list<std::string_view> allowed) {
    if (value.kind != JsonValue::Kind::object) {
        throw std::invalid_argument("オブジェクトである必要があります");
    }
    for (const auto& key : value.keys) {
        if (std::find(allowed.begin(), allowed.end(), std::string_view(key)) == allowed.end()) {
            throw std::invalid_argument("未知のキーです: " + key);
        }
    }
}

/* { "責務": { "as_string": "JSON値が文字列であることを確認して取り出す" }, "エラー": { "型違い":
 "std::invalid_argumentを送出する" } } */
const std::string& as_string(const JsonValue& value, std::string_view name) {
    if (value.kind != JsonValue::Kind::string) {
        throw std::invalid_argument(std::string(name) + "は文字列である必要があります");
    }
    return value.text;
}

/* { "責務": { "as_uint64": "JSON数値を非負の整数として完全に読む" }, "エラー": { "整数でない・範囲外":
 "std::invalid_argumentを送出する" } } */
std::uint64_t as_uint64(const JsonValue& value, std::string_view name) {
    std::uint64_t number = 0;
    const char* first = value.text.data();
    const char* last = first + value.text.size();
    if (value.kind != JsonValue::Kind::number) {
        throw std::invalid_argument(std::string(name) + "は数値である必要があります");
    }
    const auto result = std::from_chars(first, last, number);
    if (result.ec != std::errc{} || result.ptr != last) {
        throw std::invalid_argument(std::string(name) + "は非負の整数である必要があります");
    }
    return number;
}

/* { "責務": { "as_double": "JSON数値を有限の実数として完全に読む" }, "エラー": { "範囲外・型違い":
 "std::invalid_argumentを送出する" } } */
double as_double(const JsonValue& value, std::string_view name) {
    double number = 0.0;
    const char* first = value.text.data();
    const char* last = first + value.text.size();
    if (value.kind != JsonValue::Kind::number) {
        throw std::invalid_argument(std::string(name) + "は数値である必要があります");
    }
    const auto result = std::from_chars(first, last, number);
    if (result.ec != std::errc{} || result.ptr != last || !std::isfinite(number)) {
        throw std::invalid_argument(std::string(name) + "は有限の実数である必要があります");
    }
    return number;
}

} // namespace

std::string_view dataset_role_name(DatasetRole role) noexcept {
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
    return "unknown";
}

std::optional<DatasetRole> parse_dataset_role(std::string_view name) noexcept {
    // 大文字小文字や前後の空白は別名として扱わない
    if (name == "training") {
        return DatasetRole::training;
    }
    if (name == "validation") {
        return DatasetRole::validation;
    }
    if (name == "benchmark") {
        return DatasetRole::benchmark;
    }
    if (name == "league_eval") {
        return DatasetRole::league_eval;
    }
    return std::nullopt;
}

/* { "責務": { "dataset_resolve_error_name": "エラー種別を安定した名前に変換する" }, "引数": { "code": "エラー種別" },
 "戻り値": { "name": "snake_caseの名前" } } */
std::string_view dataset_resolve_error_name(DatasetResolveErrorCode code) noexcept {
    switch (code) {
    case DatasetResolveErrorCode::empty_recipe:
        return "empty_recipe";
    case DatasetResolveErrorCode::invalid_identifier:
        return "invalid_identifier";
    case DatasetResolveErrorCode::missing_source:
        return "missing_source";
    case DatasetResolveErrorCode::role_mismatch:
        return "role_mismatch";
    case DatasetResolveErrorCode::invalid_weight:
        return "invalid_weight";
    case DatasetResolveErrorCode::invalid_weight_sum:
        return "invalid_weight_sum";
    case DatasetResolveErrorCode::duplicate_source:
        return "duplicate_source";
    case DatasetResolveErrorCode::digest_mismatch:
        return "digest_mismatch";
    case DatasetResolveErrorCode::digest_unpinned:
        return "digest_unpinned";
    case DatasetResolveErrorCode::filter_rejected:
        return "filter_rejected";
    case DatasetResolveErrorCode::duplicate_catalog_entry:
        return "duplicate_catalog_entry";
    case DatasetResolveErrorCode::record_count_overflow:
        return "record_count_overflow";
    case DatasetResolveErrorCode::invalid_source_limit:
        return "invalid_source_limit";
    case DatasetResolveErrorCode::source_limit_exceeded:
        return "source_limit_exceeded";
    }
    return "unknown";
}

/*
{
  "責務": { "resolve_dataset_recipe": "recipeをcatalogと照合し決定的な解決済み計画を作る" },
  "処理": ["識別子・重複・重みを検査する", "用途・digest・件数範囲・上限を照合する", "エラーが無ければ計画を作る"],
  "引数": { "recipe": "解決対象", "catalog": "dataset pool上の一覧" },
  "戻り値": { "result": "計画またはエラー一覧" }
}
*/
DatasetResolveResult resolve_dataset_recipe(const DatasetRecipe& recipe, std::span<const DatasetCatalogEntry> catalog) {
    std::vector<DatasetResolveError> errors;
    const auto add_error = [&errors](DatasetResolveErrorCode code, const std::string& id, const char* message) {
        errors.push_back(DatasetResolveError{code, id, message});
    };

    if (recipe.sources.empty()) {
        add_error(DatasetResolveErrorCode::empty_recipe, "", "sourcesが空です");
    }

    // poolを識別子で索引化する。空の識別子と重複は解決対象から外す
    std::map<std::string, const DatasetCatalogEntry*> index;
    std::set<std::string> ambiguous;
    for (const auto& entry : catalog) {
        if (entry.dataset_id.empty() || entry.digest.empty()) {
            add_error(DatasetResolveErrorCode::invalid_identifier, entry.dataset_id,
                      "poolのdataset_idとdigestは空にできません");
            continue;
        }
        if (index.contains(entry.dataset_id)) {
            // 同じIDの実体がどれか決められないため、一度だけ報告する
            if (ambiguous.insert(entry.dataset_id).second) {
                add_error(DatasetResolveErrorCode::duplicate_catalog_entry, entry.dataset_id,
                          "poolに同じdataset_idが複数あります");
            }
            continue;
        }
        index.emplace(entry.dataset_id, &entry);
    }
    for (const auto& id : ambiguous) {
        index.erase(id);
    }

    // dataset_idで並べ、同じIDの塊を見つける。入力順に依存しないための処理
    std::vector<const DatasetRecipeSource*> sorted;
    sorted.reserve(recipe.sources.size());
    for (const auto& source : recipe.sources) {
        sorted.push_back(&source);
    }
    std::stable_sort(sorted.begin(), sorted.end(), [](const DatasetRecipeSource* lhs, const DatasetRecipeSource* rhs) {
        return lhs->dataset_id < rhs->dataset_id;
    });

    // 重複していない宣言だけを代表として残す
    std::vector<const DatasetRecipeSource*> representatives;
    for (std::size_t begin = 0; begin < sorted.size();) {
        std::size_t end = begin + 1;
        while (end < sorted.size() && sorted[end]->dataset_id == sorted[begin]->dataset_id) {
            ++end;
        }
        const DatasetRecipeSource* first = sorted[begin];
        if (first->dataset_id.empty()) {
            add_error(DatasetResolveErrorCode::invalid_identifier, "", "recipeのdataset_idは空にできません");
        } else if (end - begin > 1) {
            add_error(DatasetResolveErrorCode::duplicate_source, first->dataset_id,
                      "同じdataset_idが複数回宣言されています");
        } else {
            representatives.push_back(first);
        }
        begin = end;
    }

    // 重みを検査する。1件でも不正なら合計の検査は行わない
    bool weights_valid = true;
    for (const auto* source : representatives) {
        if (!is_positive_finite(source->weight)) {
            add_error(DatasetResolveErrorCode::invalid_weight, source->dataset_id,
                      "重みは有限かつ正である必要があります");
            weights_valid = false;
        }
    }
    double weight_sum = 0.0;
    if (weights_valid && !representatives.empty()) {
        double sum = 0.0;
        for (const auto* source : representatives) {
            sum += source->weight;
        }
        if (!std::isfinite(sum) || !(sum > 0.0)) {
            add_error(DatasetResolveErrorCode::invalid_weight_sum, "", "重み合計は有限かつ正である必要があります");
        } else if (representatives.size() == recipe.sources.size()) {
            // 上限の比率は全宣言が有効な場合だけ定まる。重複などがあれば超過判定をしない
            weight_sum = sum;
        }
    }

    // 用途・固定digest・件数範囲・poolの有無を順に照合する
    std::vector<ResolvedDatasetEntry> entries;
    entries.reserve(representatives.size());
    for (const auto* source : representatives) {
        const std::string& id = source->dataset_id;
        if (!is_positive_finite(source->weight)) {
            continue; // 重みの誤りは上で報告済み
        }
        const std::size_t before = errors.size();
        if (source->role != recipe.split_policy.role) {
            add_error(DatasetResolveErrorCode::role_mismatch, id, "recipeの用途が分割方針と一致しません");
        }
        if (recipe.split_policy.require_pinned_digest && source->expected_digest.empty()) {
            add_error(DatasetResolveErrorCode::digest_unpinned, id, "分割方針によりdigestの固定が必要です");
        }
        // 上限はrecipeだけで決まるため、poolの有無に関係なく検査する
        if (!(source->max_share > 0.0 && source->max_share <= 1.0)) {
            add_error(DatasetResolveErrorCode::invalid_source_limit, id, "max_shareは0より大きく1以下が必要です");
        } else if (weight_sum > 0.0 && source->weight / weight_sum > source->max_share + kShareTolerance) {
            add_error(DatasetResolveErrorCode::source_limit_exceeded, id, "正規化重みがsourceの上限を超えています");
        }
        if (ambiguous.contains(id)) {
            continue; // poolの重複は上で報告済み
        }
        const auto found = index.find(id);
        if (found == index.end()) {
            add_error(DatasetResolveErrorCode::missing_source, id, "poolに存在しません");
            continue;
        }
        const DatasetCatalogEntry& entry = *found->second;
        if (entry.role != source->role) {
            add_error(DatasetResolveErrorCode::role_mismatch, id, "poolの用途がrecipeの用途と一致しません");
        }
        if (!source->expected_digest.empty() && entry.digest != source->expected_digest) {
            add_error(DatasetResolveErrorCode::digest_mismatch, id, "固定digestとpoolのdigestが一致しません");
        }
        const auto& filter = source->filter;
        const bool bad_range = filter.max_record_count != 0 && filter.min_record_count > filter.max_record_count;
        const bool out_of_range = entry.record_count < filter.min_record_count ||
                                  (filter.max_record_count != 0 && entry.record_count > filter.max_record_count);
        if (bad_range) {
            add_error(DatasetResolveErrorCode::filter_rejected, id, "件数範囲の最小値が最大値を超えています");
        } else if (out_of_range) {
            add_error(DatasetResolveErrorCode::filter_rejected, id, "件数が採用範囲の外にあります");
        }
        // この宣言に新しいエラーが無ければ採用する
        if (errors.size() == before) {
            entries.push_back(
                ResolvedDatasetEntry{id, entry.digest, entry.role, entry.record_count, source->weight, 0.0});
        }
    }

    // 合計件数をオーバーフロー検査付きで求める
    std::uint64_t total_records = 0;
    for (const auto& entry : entries) {
        if (entry.record_count > std::numeric_limits<std::uint64_t>::max() - total_records) {
            add_error(DatasetResolveErrorCode::record_count_overflow, "", "合計件数がオーバーフローしています");
            break;
        }
        total_records += entry.record_count;
    }

    // エラーを dataset_id と種別の順に並べ、結果を決定的にする
    std::stable_sort(errors.begin(), errors.end(), [](const DatasetResolveError& lhs, const DatasetResolveError& rhs) {
        if (lhs.dataset_id != rhs.dataset_id) {
            return lhs.dataset_id < rhs.dataset_id;
        }
        return lhs.code < rhs.code;
    });

    DatasetResolveResult result;
    if (errors.empty()) {
        ResolvedDatasetPlan plan;
        plan.schema_version = kResolvedPlanSchemaVersion;
        plan.entries = std::move(entries);
        plan.total_record_count = total_records;
        plan.total_weight = sum_weights(plan.entries);
        // 合計は検査済みで有限かつ正なので、そのまま割って正規化する
        for (auto& entry : plan.entries) {
            entry.normalized_weight = entry.weight / plan.total_weight;
        }
        result.plan = std::move(plan);
    }
    result.errors = std::move(errors);
    return result;
}

std::string serialize_dataset_resolved_plan(const ResolvedDatasetPlan& plan) {
    validate_plan(plan);

    // キー順を固定して組み立てる。読み戻し側の検証と対になる形
    std::string out = "{\"schema\":" + json_quote(kResolvedPlanSchemaName);
    out += ",\"version\":" + std::to_string(kResolvedPlanSchemaVersion);
    out += ",\"total_record_count\":" + std::to_string(plan.total_record_count);
    out += ",\"total_weight\":" + format_double(plan.total_weight);
    out += ",\"entries\":[";
    for (std::size_t i = 0; i < plan.entries.size(); ++i) {
        const auto& entry = plan.entries[i];
        if (i > 0) {
            out += ',';
        }
        out += "{\"dataset_id\":" + json_quote(entry.dataset_id);
        out += ",\"digest\":" + json_quote(entry.digest);
        out += ",\"role\":" + json_quote(dataset_role_name(entry.role));
        out += ",\"record_count\":" + std::to_string(entry.record_count);
        out += ",\"weight\":" + format_double(entry.weight);
        out += ",\"normalized_weight\":" + format_double(entry.normalized_weight);
        out += '}';
    }
    out += "]}";
    return out;
}

ResolvedDatasetPlan deserialize_dataset_resolved_plan(std::string_view json) {
    const JsonValue root = parse_json_document(json);
    expect_object(root, {"schema", "version", "total_record_count", "total_weight", "entries"});

    // schemaとversionを先に確認し、未対応の形式を早く拒否する
    if (as_string(required_member(root, "schema"), "schema") != kResolvedPlanSchemaName) {
        throw std::invalid_argument("未対応のschemaです");
    }
    const JsonValue& version = required_member(root, "version");
    if (version.kind != JsonValue::Kind::number || version.text != "1") {
        throw std::invalid_argument("未対応のversionです");
    }

    ResolvedDatasetPlan plan;
    plan.schema_version = kResolvedPlanSchemaVersion;
    plan.total_record_count = as_uint64(required_member(root, "total_record_count"), "total_record_count");
    plan.total_weight = as_double(required_member(root, "total_weight"), "total_weight");

    const JsonValue& entries = required_member(root, "entries");
    if (entries.kind != JsonValue::Kind::array) {
        throw std::invalid_argument("entriesは配列である必要があります");
    }
    for (const auto& item : entries.items) {
        expect_object(item, {"dataset_id", "digest", "role", "record_count", "weight", "normalized_weight"});
        ResolvedDatasetEntry entry;
        entry.dataset_id = as_string(required_member(item, "dataset_id"), "dataset_id");
        entry.digest = as_string(required_member(item, "digest"), "digest");
        const auto role = parse_dataset_role(as_string(required_member(item, "role"), "role"));
        if (!role) {
            throw std::invalid_argument("未知の用途です");
        }
        entry.role = *role;
        entry.record_count = as_uint64(required_member(item, "record_count"), "record_count");
        entry.weight = as_double(required_member(item, "weight"), "weight");
        entry.normalized_weight = as_double(required_member(item, "normalized_weight"), "normalized_weight");
        plan.entries.push_back(std::move(entry));
    }

    // 並び順・合計・値の範囲を確認して返す
    validate_plan(plan);
    return plan;
}

/* { "責務": { "canonical_dataset_recipe_json": "recipeを宣言順に依存しないJSONにする" }, "引数": { "recipe": "直列化する宣言" },
 "戻り値": { "json": "max_shareを含む正準形" } } */
std::string canonical_dataset_recipe_json(const DatasetRecipe& recipe) {
    // 各sourceを固定キー順の断片にし、断片の文字列順に並べて宣言順の影響を消す
    std::vector<std::string> fragments;
    fragments.reserve(recipe.sources.size());
    for (const auto& source : recipe.sources) {
        std::string fragment = "{\"dataset_id\":" + json_quote(source.dataset_id) +
                               ",\"expected_digest\":" + json_quote(source.expected_digest) +
                               ",\"role\":" + json_quote(dataset_role_name(source.role)) +
                               ",\"weight\":" + format_double(source.weight) +
                               ",\"filter\":{\"min_record_count\":" + std::to_string(source.filter.min_record_count) +
                               ",\"max_record_count\":" + std::to_string(source.filter.max_record_count) +
                               "},\"max_share\":" + format_double(source.max_share) + "}";
        fragments.push_back(std::move(fragment));
    }
    std::sort(fragments.begin(), fragments.end());

    std::string out =
        "{\"schema\":\"kadoka.dataset_recipe\",\"schema_version\":" + std::to_string(recipe.schema_version) +
        ",\"split_policy\":{\"role\":" + json_quote(dataset_role_name(recipe.split_policy.role)) +
        ",\"require_pinned_digest\":" + (recipe.split_policy.require_pinned_digest ? "true" : "false") +
        "},\"sources\":[";
    for (std::size_t i = 0; i < fragments.size(); ++i) {
        if (i > 0) {
            out.push_back(',');
        }
        out += fragments[i];
    }
    out += "]}";
    return out;
}

std::string dataset_recipe_hash(const DatasetRecipe& recipe) {
    // 正準形のバイト列をSHA-256で要約する（既存の sha256_hex を共通基盤として使う）
    return sha256_hex(canonical_dataset_recipe_json(recipe));
}

namespace {

/*
{
  "責務": {
    "next_splitmix64": "splitmix64の状態を1歩進め、64ビットの擬似乱数を返す"
  },
  "処理": [
    "定数の加算と3段の乗算・xorシフトで混ぜる（標準の乱数分布は使わず、結果を実装に依存させない）"
  ],
  "引数": {
    "state": "乱数の状態。呼び出しごとに更新される"
  },
  "戻り値": {
    "value": "64ビットの擬似乱数"
  }
}
*/
std::uint64_t next_splitmix64(std::uint64_t& state) noexcept {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

} // namespace

std::vector<std::size_t> select_weighted_dataset_stream(const ResolvedDatasetPlan& plan, std::uint64_t seed,
                                                        std::size_t draw_count) {
    // 空のentriesはvalidate_planが拒否する
    validate_plan(plan);

    // 正規化重みの累積和を作る。抽選はこの区間へ一様乱数を写像して行う
    std::vector<double> cumulative;
    cumulative.reserve(plan.entries.size());
    double running = 0.0;
    for (const auto& entry : plan.entries) {
        running += entry.normalized_weight;
        cumulative.push_back(running);
    }

    // 重みが正の最後のエントリを求める。末尾の重み0のエントリを丸め誤差時の退避先にしないため
    std::size_t last_positive = cumulative.size() - 1;
    while (last_positive > 0 && !(plan.entries[last_positive].normalized_weight > 0.0)) {
        --last_positive;
    }

    std::vector<std::size_t> indices;
    indices.reserve(draw_count);
    std::uint64_t state = seed;
    for (std::size_t i = 0; i < draw_count; ++i) {
        // 上位53ビットを2^-53倍して、[0,1)の一様な値にする
        const double u = static_cast<double>(next_splitmix64(state) >> 11) * 0x1.0p-53;
        // 累積和がuを初めて超える位置を選ぶ。丸め誤差で届かない場合は重みが正の最後のエントリに寄せる
        const auto it = std::upper_bound(cumulative.begin(), cumulative.end(), u);
        const std::size_t index =
            (it == cumulative.end()) ? last_positive : static_cast<std::size_t>(it - cumulative.begin());
        indices.push_back(index);
    }
    return indices;
}

} // namespace kadoka::dataset
