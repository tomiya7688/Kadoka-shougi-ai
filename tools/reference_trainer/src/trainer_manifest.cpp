#include "kadoka/training/trainer_manifest.hpp"

#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::training {

namespace {

/*
{
  "責務": { "join_errors": "検査結果の一覧を1つの説明文へまとめる" },
  "引数": { "errors": "検査結果の一覧（空でないこと）" },
  "戻り値": { "text": "'; ' で連結した説明文" }
}
*/
std::string join_errors(const std::vector<std::string>& errors) {
    std::string text;
    for (const std::string& error : errors) {
        if (!text.empty()) {
            text += "; ";
        }
        text += error;
    }
    return text;
}

} /* namespace */

std::map<std::string, std::string> to_manifest_config(const TrainerContractSpec& spec) {
    validate_contract_spec(spec);
    std::ostringstream rate;
    rate.imbue(std::locale::classic());
    rate << std::setprecision(17) << spec.learning_rate;
    return {
        {"trainer_family", learning_family_name(spec.family)},
        {"feature_count", std::to_string(spec.feature_count)},
        {"learning_rate", rate.str()},
        {"seed", std::to_string(spec.seed)},
        {"trainer_config_hash", spec.config_hash},
        {"dataset_version", spec.dataset_version},
    };
}

kadoka::best::KadokaBestManifest make_trainer_manifest(kadoka::best::LayerType layer,
                                                       kadoka::best::ArtifactReference model,
                                                       std::optional<kadoka::best::ArtifactReference> checkpoint,
                                                       const std::string& package_version,
                                                       const TrainerContractSpec& spec) {
    if (layer == kadoka::best::LayerType::full) {
        throw std::invalid_argument("trainer manifest layer must be raw or integrated");
    }
    kadoka::best::KadokaBestManifest manifest;
    manifest.layer = layer;
    manifest.package_version = package_version;
    manifest.model = std::move(model);
    manifest.checkpoint = std::move(checkpoint);
    manifest.config = to_manifest_config(spec);
    kadoka::best::refresh_config_hash(manifest);
    const std::vector<std::string> errors = kadoka::best::validate_manifest(manifest);
    if (!errors.empty()) {
        throw std::invalid_argument("trainer manifest is invalid: " + join_errors(errors));
    }
    return manifest;
}

} /* namespace kadoka::training */
