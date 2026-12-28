// dataset_recipe_resolver の決定性・エラー検出・直列化を確かめる単体テスト。
// 外部フレームワークを使わず、失敗件数を集計して終了コードに反映する。

#include "kadoka/dataset/dataset_recipe_resolver.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::dataset;

namespace {

int g_checks = 0;
int g_failures = 0;

// 条件を1件確認し、失敗時は式の文字列と行番号を表示する
/*
{
  "責務": {
    "check": "1件の検査を記録し、失敗なら報告する"
  }
}
*/
void check(bool ok, const char* expression, int line) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::cerr << "FAIL line " << line << ": " << expression << "\n";
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

/*
{
  "責務": {
    "entry": "カタログの1件を作る"
  }
}
*/
DatasetCatalogEntry entry(std::string id, std::string digest, DatasetRole role, std::uint64_t count) {
    return DatasetCatalogEntry{std::move(id), std::move(digest), role, count};
}

DatasetRecipeSource source(std::string id, double weight, DatasetRole role = DatasetRole::training,
                           std::string digest = "") {
    DatasetRecipeSource out;
    out.dataset_id = std::move(id);
    out.weight = weight;
    out.role = role;
    out.expected_digest = std::move(digest);
    return out;
}

/*
{
  "責務": {
    "recipe_of": "データセット計画の入力を作る"
  }
}
*/
DatasetRecipe recipe_of(std::vector<DatasetRecipeSource> sources, SplitPolicy policy = {}) {
    DatasetRecipe recipe;
    recipe.split_policy = policy;
    recipe.sources = std::move(sources);
    return recipe;
}

/*
{
  "責務": {
    "standard_catalog": "標準のカタログを作る"
  }
}
*/
std::vector<DatasetCatalogEntry> standard_catalog() {
    return {
        entry("a", "digest-a", DatasetRole::training, 100),
        entry("b", "digest-b", DatasetRole::training, 300),
        entry("v", "digest-v", DatasetRole::validation, 50),
    };
}

// 指定した種別・datasetのエラーがあるかを返す。idが空なら種別のみで照合する
/*
{
  "責務": {
    "has_error": "指定の種別の問題が含まれるかを判定する"
  }
}
*/
bool has_error(const DatasetResolveResult& result, DatasetResolveErrorCode code, const std::string& id = "") {
    for (const auto& error : result.errors) {
        if (error.code == code && (id.empty() || error.dataset_id == id)) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": {
    "count_errors": "指定の種別と識別子の問題の件数を数える"
  }
}
*/
std::size_t count_errors(const DatasetResolveResult& result, DatasetResolveErrorCode code, const std::string& id) {
    std::size_t count = 0;
    for (const auto& error : result.errors) {
        if (error.code == code && error.dataset_id == id) {
            ++count;
        }
    }
    return count;
}

// 関数が std::invalid_argument を送出した場合に true を返す
/*
{
  "責務": {
    "throws_invalid": "関数が invalid_argument を投げるかを判定する"
  }
}
*/
template <typename Fn> bool throws_invalid(Fn fn) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

// 文字列を全て置換する。JSON改変テストの補助
/*
{
  "責務": {
    "replace_all": "文字列中の全ての部分文字列を置き換える"
  }
}
*/
std::string replace_all(std::string text, const std::string& from, const std::string& to) {
    std::size_t pos = 0;
    while ((pos = text.find(from, pos)) != std::string::npos) {
        text.replace(pos, from.size(), to);
        pos += to.size();
    }
    return text;
}

const std::string kGoldenJson =
    "{\"schema\":\"kadoka.dataset_resolved_plan\",\"version\":1,\"total_record_count\":400,"
    "\"total_weight\":4,\"entries\":[{\"dataset_id\":\"a\",\"digest\":\"digest-a\",\"role\":\"training\","
    "\"record_count\":100,\"weight\":1,\"normalized_weight\":0.25},{\"dataset_id\":\"b\","
    "\"digest\":\"digest-b\",\"role\":\"training\",\"record_count\":300,\"weight\":3,"
    "\"normalized_weight\":0.75}]}";

/*
{
  "責務": {
    "resolved_ab": "解決済みの計画（AとB）を作る"
  }
}
*/
ResolvedDatasetPlan resolved_ab() {
    const auto result = resolve_dataset_recipe(recipe_of({source("a", 1.0), source("b", 3.0)}), standard_catalog());
    return *result.plan;
}

} // namespace

/* { "責務": { "main": "resolverの各検査を実行し失敗件数を終了コードにする" }, "戻り値": { "code": "失敗が無ければ0" } } */
int main() {
    const auto catalog = standard_catalog();

    // 正常系: 並び順・件数・正規化重み
    {
        const auto result = resolve_dataset_recipe(recipe_of({source("b", 3.0), source("a", 1.0)}), catalog);
        CHECK(result.ok());
        CHECK(result.plan.has_value() && result.plan->entries.size() == 2);
        CHECK(result.plan->entries[0].dataset_id == "a" && result.plan->entries[1].dataset_id == "b");
        CHECK(result.plan->entries[0].digest == "digest-a");
        CHECK(result.plan->total_record_count == 400);
        CHECK(result.plan->total_weight == 4.0);
        CHECK(std::fabs(result.plan->entries[0].normalized_weight - 0.25) < 1e-12);
        CHECK(std::fabs(result.plan->entries[1].normalized_weight - 0.75) < 1e-12);
        const double sum = result.plan->entries[0].normalized_weight + result.plan->entries[1].normalized_weight;
        CHECK(std::fabs(sum - 1.0) < 1e-12);
    }

    // 決定性: 宣言順を変えても直列化結果が同じ
    {
        const auto forward = resolve_dataset_recipe(recipe_of({source("a", 1.0), source("b", 3.0)}), catalog);
        const auto backward = resolve_dataset_recipe(recipe_of({source("b", 3.0), source("a", 1.0)}), catalog);
        CHECK(serialize_dataset_resolved_plan(*forward.plan) == serialize_dataset_resolved_plan(*backward.plan));
    }

    // 固定digestの一致と不一致
    {
        const auto matched =
            resolve_dataset_recipe(recipe_of({source("a", 1.0, DatasetRole::training, "digest-a")}), catalog);
        CHECK(matched.ok());
        const auto mismatch =
            resolve_dataset_recipe(recipe_of({source("a", 1.0, DatasetRole::training, "other")}), catalog);
        CHECK(!mismatch.ok() && has_error(mismatch, DatasetResolveErrorCode::digest_mismatch, "a"));
        SplitPolicy pinned{DatasetRole::training, true};
        const auto unpinned = resolve_dataset_recipe(recipe_of({source("a", 1.0)}, pinned), catalog);
        CHECK(has_error(unpinned, DatasetResolveErrorCode::digest_unpinned, "a"));
    }

    // 欠落・用途不一致
    {
        const auto missing = resolve_dataset_recipe(recipe_of({source("zz", 1.0)}), catalog);
        CHECK(!missing.plan.has_value() && has_error(missing, DatasetResolveErrorCode::missing_source, "zz"));
        const auto split_mismatch =
            resolve_dataset_recipe(recipe_of({source("a", 1.0)}, {DatasetRole::validation, false}), catalog);
        CHECK(has_error(split_mismatch, DatasetResolveErrorCode::role_mismatch, "a"));
        const auto catalog_mismatch = resolve_dataset_recipe(
            recipe_of({source("a", 1.0, DatasetRole::validation)}, {DatasetRole::validation, false}), catalog);
        CHECK(has_error(catalog_mismatch, DatasetResolveErrorCode::role_mismatch, "a"));
        CHECK(count_errors(catalog_mismatch, DatasetResolveErrorCode::role_mismatch, "a") == 1);
    }

    // 重みの検査: 0、負、NaN、無限大
    {
        const double bad_weights[] = {0.0, -1.0, std::numeric_limits<double>::quiet_NaN(),
                                      std::numeric_limits<double>::infinity()};
        for (const double weight : bad_weights) {
            const auto result = resolve_dataset_recipe(recipe_of({source("a", weight)}), catalog);
            CHECK(has_error(result, DatasetResolveErrorCode::invalid_weight, "a"));
            CHECK(!result.plan.has_value());
        }
        // 個々は有限でも合計が溢れる場合は重み合計の誤り
        const auto overflow = resolve_dataset_recipe(recipe_of({source("a", 1e308), source("b", 1e308)}), catalog);
        CHECK(has_error(overflow, DatasetResolveErrorCode::invalid_weight_sum));
        CHECK(!overflow.ok());
    }

    // 重複宣言は1回だけ報告する
    {
        const auto result = resolve_dataset_recipe(recipe_of({source("a", 1.0), source("a", 2.0)}), catalog);
        CHECK(count_errors(result, DatasetResolveErrorCode::duplicate_source, "a") == 1);
        CHECK(!result.plan.has_value());
    }

    // 件数範囲による採用条件
    {
        DatasetRecipeSource low = source("a", 1.0);
        low.filter.min_record_count = 200;
        CHECK(has_error(resolve_dataset_recipe(recipe_of({low}), catalog), DatasetResolveErrorCode::filter_rejected,
                        "a"));
        DatasetRecipeSource high = source("b", 1.0);
        high.filter.max_record_count = 250;
        CHECK(has_error(resolve_dataset_recipe(recipe_of({high}), catalog), DatasetResolveErrorCode::filter_rejected,
                        "b"));
        DatasetRecipeSource inverted = source("a", 1.0);
        inverted.filter = {50, 10};
        CHECK(has_error(resolve_dataset_recipe(recipe_of({inverted}), catalog),
                        DatasetResolveErrorCode::filter_rejected, "a"));
        DatasetRecipeSource unlimited = source("b", 1.0);
        unlimited.filter = {300, 0};
        CHECK(resolve_dataset_recipe(recipe_of({unlimited}), catalog).ok());
    }

    // sourceごとの上限: a=0.25、b=0.75。超過は拒否し、境界の一致は許す
    {
        DatasetRecipeSource capped = source("b", 3.0);
        capped.max_share = 0.75;
        CHECK(resolve_dataset_recipe(recipe_of({source("a", 1.0), capped}), catalog).ok());
        capped.max_share = 0.5;
        const auto exceeded = resolve_dataset_recipe(recipe_of({source("a", 1.0), capped}), catalog);
        CHECK(!exceeded.plan.has_value() && exceeded.errors.size() == 1);
        CHECK(has_error(exceeded, DatasetResolveErrorCode::source_limit_exceeded, "b"));
        CHECK(dataset_recipe_hash(recipe_of({source("a", 1.0), capped})) !=
              dataset_recipe_hash(recipe_of({source("a", 1.0), source("b", 3.0)})));

        for (const double bad : {0.0, -0.1, 1.5, std::numeric_limits<double>::quiet_NaN()}) {
            DatasetRecipeSource invalid = source("a", 1.0);
            invalid.max_share = bad;
            const auto result = resolve_dataset_recipe(recipe_of({invalid}), catalog);
            CHECK(!result.plan.has_value() && has_error(result, DatasetResolveErrorCode::invalid_source_limit, "a"));
        }

        // poolに無いsourceの重みも比率の分母に含める
        DatasetRecipeSource half = source("a", 1.0);
        half.max_share = 0.5;
        const auto with_missing = resolve_dataset_recipe(recipe_of({half, source("zz", 1.0)}), catalog);
        CHECK(!has_error(with_missing, DatasetResolveErrorCode::source_limit_exceeded));
        CHECK(dataset_resolve_error_name(DatasetResolveErrorCode::source_limit_exceeded) == "source_limit_exceeded");
        CHECK(dataset_resolve_error_name(DatasetResolveErrorCode::invalid_source_limit) == "invalid_source_limit");
    }

    // recipe全体・pool側の異常
    {
        CHECK(has_error(resolve_dataset_recipe(recipe_of({}), catalog), DatasetResolveErrorCode::empty_recipe));
        CHECK(has_error(resolve_dataset_recipe(recipe_of({source("", 1.0)}), catalog),
                        DatasetResolveErrorCode::invalid_identifier));

        std::vector<DatasetCatalogEntry> duplicated = catalog;
        duplicated.push_back(entry("a", "digest-a2", DatasetRole::training, 5));
        const auto dup = resolve_dataset_recipe(recipe_of({source("a", 1.0)}), duplicated);
        CHECK(count_errors(dup, DatasetResolveErrorCode::duplicate_catalog_entry, "a") == 1);
        CHECK(!has_error(dup, DatasetResolveErrorCode::missing_source, "a"));

        std::vector<DatasetCatalogEntry> blank_digest = {entry("c", "", DatasetRole::training, 1)};
        CHECK(has_error(resolve_dataset_recipe(recipe_of({source("c", 1.0)}), blank_digest),
                        DatasetResolveErrorCode::invalid_identifier));

        std::vector<DatasetCatalogEntry> huge = {
            entry("a", "d", DatasetRole::training, std::numeric_limits<std::uint64_t>::max()),
            entry("b", "e", DatasetRole::training, 1)};
        CHECK(has_error(resolve_dataset_recipe(recipe_of({source("a", 1.0), source("b", 1.0)}), huge),
                        DatasetResolveErrorCode::record_count_overflow));
    }

    // エラーは dataset_id 順に並ぶ
    {
        const auto result = resolve_dataset_recipe(recipe_of({source("zz", 1.0), source("aa", 1.0)}), catalog);
        CHECK(result.errors.size() == 2 && result.errors[0].dataset_id == "aa" && result.errors[1].dataset_id == "zz");
    }

    // 名前の安定性
    CHECK(dataset_resolve_error_name(DatasetResolveErrorCode::missing_source) == "missing_source");
    CHECK(dataset_role_name(DatasetRole::league_eval) == "league_eval");
    CHECK(!parse_dataset_role("Training").has_value());
    CHECK(parse_dataset_role("validation") == DatasetRole::validation);

    // 直列化: 固定形式と読み戻し
    const auto plan = resolved_ab();
    CHECK(serialize_dataset_resolved_plan(plan) == kGoldenJson);
    const auto restored = deserialize_dataset_resolved_plan(kGoldenJson);
    CHECK(restored.total_record_count == 400 && restored.entries.size() == 2);
    CHECK(serialize_dataset_resolved_plan(restored) == kGoldenJson);
    CHECK(deserialize_dataset_resolved_plan(replace_all(kGoldenJson, ",", " ,\n  ")).entries[1].weight == 3.0);

    // 文字列のエスケープ往復
    {
        ResolvedDatasetPlan odd = plan;
        odd.entries = {plan.entries[0]};
        odd.entries[0].dataset_id = "a\"b\\c\n";
        odd.total_record_count = 100;
        odd.total_weight = 1.0;
        odd.entries[0].normalized_weight = 1.0;
        const auto text = serialize_dataset_resolved_plan(odd);
        CHECK(deserialize_dataset_resolved_plan(text).entries[0].dataset_id == "a\"b\\c\n");
    }

    // RFC 8259 の文法: 先頭ゼロの整数と ASCII 以外の \u エスケープは拒否する
    CHECK(throws_invalid(
        [] { (void)deserialize_dataset_resolved_plan(replace_all(kGoldenJson, "\"version\":1", "\"version\":01")); }));
    CHECK(throws_invalid(
        [] { (void)deserialize_dataset_resolved_plan(replace_all(kGoldenJson, "\"version\":1", "\"version\":-01")); }));
    // ASCII の \u は受理し、ASCII 以外の \u は拒否する（エスケープの範囲を検査するため、schema の一部に置く）
    CHECK(!throws_invalid([] {
        (void)deserialize_dataset_resolved_plan(
            replace_all(kGoldenJson, "kadoka.dataset_resolved_plan", "\\u006badoka.dataset_resolved_plan"));
    }));
    CHECK(throws_invalid([] {
        (void)deserialize_dataset_resolved_plan(
            replace_all(kGoldenJson, "kadoka.dataset_resolved_plan", "\\u00e9adoka.dataset_resolved_plan"));
    }));

    // 未対応の版・schemaは拒否する
    CHECK(throws_invalid(
        [] { (void)deserialize_dataset_resolved_plan(replace_all(kGoldenJson, "\"version\":1", "\"version\":2")); }));
    CHECK(throws_invalid([] {
        (void)deserialize_dataset_resolved_plan(replace_all(kGoldenJson, "kadoka.dataset_resolved_plan", "other"));
    }));
    {
        ResolvedDatasetPlan future = plan;
        future.schema_version = 2;
        CHECK(throws_invalid([&future] { (void)serialize_dataset_resolved_plan(future); }));
    }

    // 形式・整合性違反は拒否する
    CHECK(throws_invalid([] { (void)deserialize_dataset_resolved_plan(kGoldenJson.substr(0, 40)); }));
    CHECK(throws_invalid([] {
        (void)deserialize_dataset_resolved_plan(
            replace_all(kGoldenJson, "\"total_weight\":4", "\"total_weight\":4,\"total_weight\":4"));
    }));
    CHECK(throws_invalid([] {
        (void)deserialize_dataset_resolved_plan(
            replace_all(kGoldenJson, "\"total_weight\":4,", "\"total_weight\":4,\"extra\":1,"));
    }));
    CHECK(throws_invalid([] {
        (void)deserialize_dataset_resolved_plan(
            replace_all(kGoldenJson, "\"total_record_count\":400", "\"total_record_count\":401"));
    }));
    CHECK(throws_invalid([] {
        (void)deserialize_dataset_resolved_plan(
            replace_all(kGoldenJson, "\"dataset_id\":\"a\"", "\"dataset_id\":\"c\""));
    }));
    CHECK(throws_invalid(
        [] { (void)deserialize_dataset_resolved_plan(replace_all(kGoldenJson, "\"weight\":3", "\"weight\":0")); }));
    CHECK(throws_invalid(
        [] { (void)deserialize_dataset_resolved_plan(replace_all(kGoldenJson, "\"training\"", "\"unknown\"")); }));

    // 正規化重みは weight / total_weight と一致し、合計1になる必要がある（改ざんは拒否）
    // 合計は1のまま、各値だけを一様な0.5へ改ざんした文書は重みと一致しないため拒否する
    CHECK(throws_invalid([] {
        (void)deserialize_dataset_resolved_plan(
            replace_all(replace_all(kGoldenJson, "\"normalized_weight\":0.25", "\"normalized_weight\":0.5"),
                        "\"normalized_weight\":0.75", "\"normalized_weight\":0.5"));
    }));
    // 1件だけの改ざんは、合計1の検査と個別の照合の両方で拒否する
    CHECK(throws_invalid([] {
        (void)deserialize_dataset_resolved_plan(
            replace_all(kGoldenJson, "\"normalized_weight\":0.75", "\"normalized_weight\":0.7"));
    }));
    // 許容誤差1e-9より十分小さな丸め差は受理する
    CHECK(deserialize_dataset_resolved_plan(
              replace_all(kGoldenJson, "\"normalized_weight\":0.25", "\"normalized_weight\":0.2500000000001"))
              .entries[0]
              .normalized_weight > 0.25);
    // 正規化重みを計画から直接改ざんした場合も検証関数で拒否する
    {
        ResolvedDatasetPlan tampered = plan;
        tampered.entries[0].normalized_weight = 0.5;
        tampered.entries[1].normalized_weight = 0.5;
        CHECK(throws_invalid([&tampered] { (void)serialize_dataset_resolved_plan(tampered); }));
    }
    CHECK(throws_invalid([] { (void)serialize_dataset_resolved_plan(ResolvedDatasetPlan{}); }));

    // 重み付き選択: 正規化重みは a=0.25、b=0.75 の計画を使う
    {
        const ResolvedDatasetPlan golden = deserialize_dataset_resolved_plan(kGoldenJson);

        // 同じ計画と同じseedからは同じ列になり、件数は draw_count と一致する
        const auto first = select_weighted_dataset_stream(golden, 12345, 1000);
        const auto second = select_weighted_dataset_stream(golden, 12345, 1000);
        CHECK(first.size() == 1000);
        CHECK(first == second);
        CHECK(select_weighted_dataset_stream(golden, 12345, 0).empty());

        // 添字は entries の範囲内で、seedが違えば列も変わる
        bool in_range = true;
        for (const auto index : first) {
            in_range = in_range && index < golden.entries.size();
        }
        CHECK(in_range);
        CHECK(select_weighted_dataset_stream(golden, 99999, 1000) != first);

        // 長い列では出現比が正規化重み（0.25 / 0.75）に近づく（seed固定なので結果も固定）
        const auto long_run = select_weighted_dataset_stream(golden, 2024, 200000);
        std::size_t count_b = 0;
        for (const auto index : long_run) {
            count_b += (index == 1) ? 1 : 0;
        }
        const double ratio_b = static_cast<double>(count_b) / static_cast<double>(long_run.size());
        CHECK(std::fabs(ratio_b - 0.75) < 0.01);

        // 宣言順を変えて解決した計画でも、同じseedで同じ選択列になる（entriesは dataset_id 順）
        const auto forward = resolve_dataset_recipe(
            recipe_of({source("a", 1.0), source("b", 3.0)}),
            std::vector<DatasetCatalogEntry>{entry("a", "digest-a", DatasetRole::training, 100),
                                             entry("b", "digest-b", DatasetRole::training, 300)});
        const auto backward = resolve_dataset_recipe(
            recipe_of({source("b", 3.0), source("a", 1.0)}),
            std::vector<DatasetCatalogEntry>{entry("b", "digest-b", DatasetRole::training, 300),
                                             entry("a", "digest-a", DatasetRole::training, 100)});
        CHECK(forward.ok() && backward.ok());
        CHECK(select_weighted_dataset_stream(*forward.plan, 7, 500) ==
              select_weighted_dataset_stream(*backward.plan, 7, 500));

        // 不正な計画（空のentries、改ざんされた正規化重み）は例外で拒否する
        CHECK(throws_invalid([] { (void)select_weighted_dataset_stream(ResolvedDatasetPlan{}, 1, 10); }));
        {
            ResolvedDatasetPlan tampered = golden;
            tampered.entries[0].normalized_weight = 0.5;
            tampered.entries[1].normalized_weight = 0.5;
            CHECK(throws_invalid([&tampered] { (void)select_weighted_dataset_stream(tampered, 1, 10); }));
        }
    }

    // recipe hash: 宣言順に依存せず、内容が変わると値が変わる。固定値は別実装（Python hashlib）で求めた値
    {
        const std::string golden_canonical =
            "{\"schema\":\"kadoka.dataset_recipe\",\"schema_version\":1,\"split_policy\":{\"role\":\"training\","
            "\"require_pinned_digest\":false},\"sources\":[{\"dataset_id\":\"a\",\"expected_digest\":\"\","
            "\"role\":\"training\",\"weight\":1,\"filter\":{\"min_record_count\":0,\"max_record_count\":0},\"max_"
            "share\":1},"
            "{\"dataset_id\":\"b\",\"expected_digest\":\"digest-b\",\"role\":\"training\",\"weight\":3,"
            "\"filter\":{\"min_record_count\":0,\"max_record_count\":0},\"max_share\":1}]}";
        const auto forward = recipe_of({source("a", 1.0), source("b", 3.0, DatasetRole::training, "digest-b")});
        const auto backward = recipe_of({source("b", 3.0, DatasetRole::training, "digest-b"), source("a", 1.0)});
        CHECK(canonical_dataset_recipe_json(forward) == golden_canonical);
        CHECK(canonical_dataset_recipe_json(backward) == golden_canonical);
        CHECK(dataset_recipe_hash(forward) == "5adfcbcf8a1642d745eb985864b81fa7ac60aefb86bc12fafb8df51397ecdf3a");
        CHECK(dataset_recipe_hash(backward) == dataset_recipe_hash(forward));

        // 重み・固定digest・件数範囲・用途・分割方針の変更は値を変える
        CHECK(dataset_recipe_hash(recipe_of({source("a", 1.0), source("b", 3.5, DatasetRole::training, "digest-b")})) !=
              dataset_recipe_hash(forward));
        CHECK(dataset_recipe_hash(recipe_of({source("a", 1.0), source("b", 3.0, DatasetRole::training, "other")})) !=
              dataset_recipe_hash(forward));
        auto filtered = forward;
        filtered.sources[0].filter.max_record_count = 500;
        CHECK(dataset_recipe_hash(filtered) != dataset_recipe_hash(forward));
        CHECK(dataset_recipe_hash(recipe_of({source("a", 1.0), source("b", 3.0, DatasetRole::training, "digest-b")},
                                            {DatasetRole::validation, false})) != dataset_recipe_hash(forward));
    }

    std::cout << "dataset_recipe_resolver_test: " << g_checks << " checks, " << g_failures << " failures\n";
    if (g_failures == 0) {
        std::cout << "PASS\n";
        return 0;
    }
    return 1;
}
