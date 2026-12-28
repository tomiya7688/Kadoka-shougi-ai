#include "kadoka/sage_meta/adoption.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::sage_meta {

void TechniqueLedger::add(const TechniqueManifest& manifest) {
    for (const std::string* field : {&manifest.id, &manifest.version, &manifest.source, &manifest.contract,
                                     &manifest.scope, &manifest.failure_conditions})
        if (field->empty())
            throw std::invalid_argument("technique: missing manifest field");
    if (manifest.cost_ms < 0.0 || std::find(manifest.dependencies.begin(), manifest.dependencies.end(), manifest.id) !=
                                      manifest.dependencies.end())
        throw std::invalid_argument("technique: invalid cost or dependency");
    if (!techniques_.emplace(manifest.id, Technique{manifest, AdoptionStage::shadow, {}, {}}).second)
        throw std::invalid_argument("technique: duplicate id");
}

const Technique& TechniqueLedger::find(const std::string& id) const {
    return techniques_.at(id);
}

bool TechniqueLedger::pass(const std::string& id, const StageEvidence& evidence) {
    auto& technique = techniques_.at(id);
    if (evidence.stage != technique.stage || technique.stage >= AdoptionStage::ready || evidence.samples == 0 ||
        evidence.evaluation_id.empty() ||
        std::any_of(technique.history.begin(), technique.history.end(),
                    [&](const StageEvidence& old) { return old.evaluation_id == evidence.evaluation_id; }))
        throw std::invalid_argument("technique: invalid stage evidence");
    technique.history.push_back(evidence);
    // NaN も不合格にするため、正であることを条件にする
    if (technique.stage != AdoptionStage::shadow && !(evidence.contribution > 0.0)) {
        technique.stage = AdoptionStage::disabled;
        technique.reason = "no positive contribution: " + evidence.evaluation_id;
        return false;
    }
    technique.stage = static_cast<AdoptionStage>(static_cast<int>(technique.stage) + 1);
    return true;
}

bool TechniqueLedger::promote(const std::vector<std::string>& ids, const Bundle& bundle, BundleStore& store,
                              const best::GateDecision& decision) {
    if (ids.empty())
        return false;
    for (const auto& id : ids) {
        const auto& technique = techniques_.at(id);
        if (technique.stage != AdoptionStage::ready)
            return false;
        for (const auto& needed : technique.manifest.dependencies) {
            const auto found = techniques_.find(needed);
            if (std::find(ids.begin(), ids.end(), needed) == ids.end() &&
                (found == techniques_.end() || found->second.stage != AdoptionStage::promoted))
                return false;
        }
    }
    if (!store.promote(bundle, decision))
        return false;
    for (const auto& id : ids)
        techniques_.at(id).stage = AdoptionStage::promoted;
    return true;
}

std::vector<std::string> TechniqueLedger::reevaluate(const std::string& model_version,
                                                     const std::vector<Ablation>& results) {
    if (model_version.empty())
        throw std::invalid_argument("technique: empty model version");
    std::vector<std::string> disabled;
    const auto disable = [&](Technique& technique, const std::string& reason) {
        technique.stage = AdoptionStage::disabled;
        technique.reason = reason;
        disabled.push_back(technique.manifest.id);
    };
    for (const auto& result : results) {
        const auto found = techniques_.find(result.part);
        if (found != techniques_.end() && found->second.stage == AdoptionStage::promoted &&
            !(result.contribution > 0.0))
            disable(found->second, "negative contribution after update: " + model_version);
    }
    // 依存の連鎖を、追加が無くなるまでたどる
    for (std::size_t next = 0; next < disabled.size(); ++next) {
        const std::string parent = disabled[next];
        for (auto& [id, technique] : techniques_) {
            const auto& needs = technique.manifest.dependencies;
            if (technique.stage != AdoptionStage::disabled &&
                std::find(needs.begin(), needs.end(), parent) != needs.end())
                disable(technique, "dependency disabled: " + parent);
        }
    }
    return disabled;
}

std::vector<ProfileResult> compare_profiles(shogi::Engine& candidate, const std::vector<Opponent>& opponents,
                                            const std::vector<EvaluationProfile>& profiles,
                                            const std::vector<std::string>& start_sfens, const Clock& clock) {
    if (opponents.empty() || profiles.empty() ||
        std::any_of(opponents.begin(), opponents.end(), [](const Opponent& o) { return o.engine == nullptr; }) ||
        std::any_of(profiles.begin(), profiles.end(),
                    [](const EvaluationProfile& p) { return p.games == 0 || p.games % 2 != 0; }))
        throw std::invalid_argument("compare profiles: invalid opponents or profiles");
    std::vector<ProfileResult> results;
    for (const auto& profile : profiles) {
        for (const auto& opponent : opponents) {
            ProfileResult result{profile.name, opponent.name, profile.max_resource, {}, 0.0, {}};
            result.outcomes = play_comparison(candidate, *opponent.engine, profile.games, profile.max_plies,
                                              profile.limits, start_sfens, &result.stats, clock);
            for (const auto& outcome : result.outcomes) {
                const auto win =
                    outcome.model_played_black ? league::GameResult::black_win : league::GameResult::white_win;
                result.score_rate += outcome.result == win                        ? 1.0
                                     : outcome.result == league::GameResult::draw ? 0.5
                                                                                  : 0.0;
            }
            result.score_rate /= static_cast<double>(result.outcomes.size());
            results.push_back(std::move(result));
        }
    }
    return results;
}

const ProfileResult* worst_matchup(const std::vector<ProfileResult>& results) {
    const ProfileResult* worst = nullptr;
    for (const auto& result : results)
        if (!result.max_resource && (worst == nullptr || result.score_rate < worst->score_rate))
            worst = &result;
    return worst;
}

} // namespace kadoka::sage_meta
