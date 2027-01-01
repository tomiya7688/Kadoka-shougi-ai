#include "kadoka/latent_jepa/jepa_provenance.hpp"

#include "kadoka/dataset/dataset_transformer.hpp"

#include <cstdio>
#include <stdexcept>
#include <string>

namespace kadoka::latent_jepa {
namespace {

/* 出自の記録のスキーマ版。項目を変えたら番号を上げる */
constexpr const char* kProvenanceSchemaVersion = "latent_jepa_provenance/v1";

/* 実数を %.17g で書く。同じ値なら同じ文字列になる */
std::string format_double(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return std::string(buffer);
}

} // namespace

std::string canonical_config_json(const LatentJepaConfig& config) {
    // キーは辞書順に並べる。項目を増やす時はこの並びも直すこと
    std::string json = "{";
    json += "\"action_dim\":" + std::to_string(config.action_dim);
    json += ",\"covariance_weight\":" + format_double(config.covariance_weight);
    json += ",\"ema_momentum\":" + format_double(config.ema_momentum);
    json += ",\"input_dim\":" + std::to_string(config.input_dim);
    json += ",\"invariance_weight\":" + format_double(config.invariance_weight);
    json += ",\"latent_dim\":" + std::to_string(config.latent_dim);
    json += ",\"learning_rate\":" + format_double(config.learning_rate);
    json += ",\"seed\":" + std::to_string(config.seed);
    json += ",\"variance_target\":" + format_double(config.variance_target);
    json += ",\"variance_weight\":" + format_double(config.variance_weight);
    json += "}";
    return json;
}

std::string config_hash(const LatentJepaConfig& config) {
    return "sha256:" + kadoka::dataset::sha256_hex(canonical_config_json(config));
}

LatentJepaProvenance make_provenance(const LatentJepaRecipe& recipe) {
    if (recipe.recipe_id.empty()) {
        throw std::invalid_argument("recipe_id が空です");
    }
    if (recipe.steps == 0) {
        throw std::invalid_argument("steps は1以上が必要です");
    }
    // 構成の値域検査は LatentJepa の構成検査に任せる（違反は invalid_argument）
    LatentJepa validated(recipe.config);
    (void)validated;

    LatentJepaProvenance provenance;
    provenance.schema_version = kProvenanceSchemaVersion;
    provenance.recipe_id = recipe.recipe_id;
    provenance.config_hash = config_hash(recipe.config);
    provenance.seed = recipe.config.seed;
    provenance.steps = recipe.steps;
    return provenance;
}

bool verify_provenance(const LatentJepaRecipe& recipe, const LatentJepaProvenance& saved) {
    const LatentJepaProvenance expected = make_provenance(recipe);
    return expected.schema_version == saved.schema_version && expected.recipe_id == saved.recipe_id &&
           expected.config_hash == saved.config_hash && expected.seed == saved.seed && expected.steps == saved.steps;
}

} // namespace kadoka::latent_jepa
