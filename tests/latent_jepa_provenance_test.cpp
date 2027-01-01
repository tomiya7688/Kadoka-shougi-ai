/* {
  "責務": {"latent_jepa_provenance_test": "JEPA型潜在予測器の recipe 正規化・設定 hash・seed の記録・照合の一致と不一致を検証する"},
  "依存": ["kadoka_shogi_latent_jepa_provenance"]
} */

#include "kadoka/latent_jepa/jepa_provenance.hpp"

#include <cstddef>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace {

using kadoka::latent_jepa::LatentJepaConfig;
using kadoka::latent_jepa::LatentJepaProvenance;
using kadoka::latent_jepa::LatentJepaRecipe;

int failures = 0;

/* 条件が偽なら失敗を数えて表示する */
void expect(bool condition, const std::string& message) {
    if (!condition) {
        ++failures;
        std::printf("FAIL: %s\n", message.c_str());
    }
}

/* 検査に使う標準の recipe を作る */
LatentJepaRecipe make_recipe() {
    LatentJepaConfig config;
    config.input_dim = 12;
    config.latent_dim = 4;
    config.action_dim = 4;
    config.seed = 7;
    LatentJepaRecipe recipe;
    recipe.recipe_id = "JEPA_LINEAR_V1";
    recipe.config = config;
    recipe.steps = 300;
    return recipe;
}

/* 同じ構成は同じ正規化 JSON と hash になり、キー順が固定されていることを確かめる */
void test_canonical_form_is_stable() {
    const LatentJepaRecipe recipe = make_recipe();
    const std::string json = kadoka::latent_jepa::canonical_config_json(recipe.config);
    expect(json == kadoka::latent_jepa::canonical_config_json(recipe.config), "同じ構成で正規化 JSON が一致する");
    expect(json.find("{\"action_dim\":4,") == 0, "正規化 JSON が action_dim から始まる（キー順）");
    expect(json.find("\"seed\":7") != std::string::npos, "正規化 JSON に seed が含まれる");
    expect(json.find(' ') == std::string::npos, "正規化 JSON に空白が無い");

    const std::string hash = kadoka::latent_jepa::config_hash(recipe.config);
    expect(hash.rfind("sha256:", 0) == 0, "設定 hash が sha256: で始まる");
    expect(hash.size() == std::string("sha256:").size() + 64, "設定 hash の digest が64桁");
    expect(hash == kadoka::latent_jepa::config_hash(recipe.config), "同じ構成で hash が一致する");
}

/* 構成の一項目（学習率・seed）が変わると hash も変わる */
void test_hash_reacts_to_config_changes() {
    LatentJepaRecipe recipe = make_recipe();
    const std::string base = kadoka::latent_jepa::config_hash(recipe.config);

    LatentJepaConfig other_rate = recipe.config;
    other_rate.learning_rate = 0.02;
    expect(base != kadoka::latent_jepa::config_hash(other_rate), "学習率が変わると hash が変わる");

    LatentJepaConfig other_seed = recipe.config;
    other_seed.seed = 8;
    expect(base != kadoka::latent_jepa::config_hash(other_seed), "seed が変わると hash が変わる");
}

/* provenance に recipe 名・hash・seed・step 数が記録される */
void test_provenance_records_fields() {
    const LatentJepaRecipe recipe = make_recipe();
    const LatentJepaProvenance provenance = kadoka::latent_jepa::make_provenance(recipe);
    expect(provenance.recipe_id == "JEPA_LINEAR_V1", "provenance に recipe_id が記録される");
    expect(provenance.seed == 7, "provenance に固定 seed が記録される");
    expect(provenance.steps == 300, "provenance に step 数が記録される");
    expect(provenance.config_hash == kadoka::latent_jepa::config_hash(recipe.config),
           "provenance の hash が設定 hash と一致する");
    expect(provenance.schema_version == "latent_jepa_provenance/v1", "provenance のスキーマ版が現行の値");
}

/* 保存された記録と recipe が一致すれば true、どれか一つでも違えば false */
void test_verify_detects_mismatch() {
    const LatentJepaRecipe recipe = make_recipe();
    const LatentJepaProvenance saved = kadoka::latent_jepa::make_provenance(recipe);
    expect(kadoka::latent_jepa::verify_provenance(recipe, saved), "同じ recipe の記録は一致する");

    LatentJepaProvenance bad_hash = saved;
    bad_hash.config_hash = "sha256:" + std::string(64, '0');
    expect(!kadoka::latent_jepa::verify_provenance(recipe, bad_hash), "hash が違えば不一致");

    LatentJepaProvenance bad_seed = saved;
    bad_seed.seed = 8;
    expect(!kadoka::latent_jepa::verify_provenance(recipe, bad_seed), "seed が違えば不一致");

    LatentJepaProvenance bad_steps = saved;
    bad_steps.steps = 301;
    expect(!kadoka::latent_jepa::verify_provenance(recipe, bad_steps), "step 数が違えば不一致");

    LatentJepaRecipe changed = recipe;
    changed.config.learning_rate = 0.5;
    expect(!kadoka::latent_jepa::verify_provenance(changed, saved), "構成が変われば保存記録と不一致");
}

/* 空の recipe_id・step 0・値域外の構成は invalid_argument で拒否する */
void test_invalid_recipes_are_rejected() {
    LatentJepaRecipe no_id = make_recipe();
    no_id.recipe_id.clear();
    bool threw = false;
    try {
        (void)kadoka::latent_jepa::make_provenance(no_id);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "recipe_id が空なら invalid_argument");

    LatentJepaRecipe zero_steps = make_recipe();
    zero_steps.steps = 0;
    threw = false;
    try {
        (void)kadoka::latent_jepa::make_provenance(zero_steps);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "steps が0なら invalid_argument");

    LatentJepaRecipe bad_config = make_recipe();
    bad_config.config.latent_dim = 1;
    threw = false;
    try {
        (void)kadoka::latent_jepa::make_provenance(bad_config);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "潜在次元が1なら invalid_argument");
}

} // namespace

int main() {
    test_canonical_form_is_stable();
    test_hash_reacts_to_config_changes();
    test_provenance_records_fields();
    test_verify_detects_mismatch();
    test_invalid_recipes_are_rejected();
    if (failures != 0) {
        std::printf("latent_jepa_provenance_test: %d 件失敗\n", failures);
        return 1;
    }
    std::printf("latent_jepa_provenance_test: すべて成功\n");
    return 0;
}
