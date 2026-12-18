#include "kadoka/evaluation_program/official_manifest.hpp"

#include "kadoka/evaluation_program/reference_fit.hpp"

#include <cstdio>
#include <map>
#include <sstream>
#include <stdexcept>

namespace kadoka::evaluation_program {

namespace {

/*
{
  "責務": {"num": "浮動小数を往復できる表記にする"},
  "引数": {"value": "値"},
  "戻り値": {"text": "17桁有効数字"},
  "副作用": {},
  "エラー": {}
}
*/
std::string num(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return buffer;
}

/*
{
  "責務": {"json_string": "文字列を JSON の文字列リテラルにする"},
  "引数": {"text": "対象"},
  "戻り値": {"literal": "引用符つきの文字列"},
  "副作用": {},
  "エラー": {}
}
*/
std::string json_string(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\')
            out += '\\';
        out += c;
    }
    return out + "\"";
}

/*
{
  "責務": {"json_list": "文字列の列を JSON の配列にする"},
  "引数": {"items": "要素"},
  "戻り値": {"literal": "配列"},
  "副作用": {},
  "エラー": {}
}
*/
std::string json_list_int(const std::vector<int>& items) {
    std::string text = "[";
    for (std::size_t i = 0; i < items.size(); ++i)
        text += (i == 0 ? "" : ", ") + std::to_string(items[i]);
    return text + "]";
}

std::string summary_json(const ScoreSummary& summary) {
    std::ostringstream text;
    text.precision(17);
    text << "{\"mean\": " << summary.mean << ", \"standard_error\": " << summary.standard_error
         << ", \"games\": " << summary.games << "}";
    return text.str();
}

std::string json_list(const std::vector<std::string>& items) {
    std::string out = "[";
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i > 0)
            out += ", ";
        out += json_string(items[i]);
    }
    return out + "]";
}

/*
{
  "責務": {"participant_of": "実行記録から競技個体（experimental・full）を作る"},
  "処理": ["探索・対局・時間制御の設定を hash にする", "式の identity を model_id に入れる", "ID を作り、検査する"],
  "引数": {"run": "実行記録", "library": "特徴量の表"},
  "戻り値": {"participant": "検査済みの個体"},
  "副作用": {},
  "エラー": {},
  "補足": ["検査に通らなければ std::invalid_argument"]
}
*/
kadoka::best::Participant participant_of(const OfficialRun& run, const FeatureLibrary& library) {
    const auto& champion = run.selected;
    const std::map<std::string, std::string> search_config = {
        {"seed", std::to_string(run.config.seed)},
        {"population_size", std::to_string(run.config.population_size)},
        {"generations", std::to_string(run.config.generations)},
        {"offspring_per_generation", std::to_string(run.config.offspring_per_generation)},
        {"max_depth", std::to_string(run.config.limits.max_depth)},
        {"max_nodes", std::to_string(run.config.limits.max_nodes)},
        {"max_ops", std::to_string(run.config.limits.max_ops)},
        {"complexity_penalty", num(run.config.complexity_penalty)},
        {"fitness", "match_score"},
        {"search_depth", std::to_string(run.settings.search_depth)},
        {"node_limit", std::to_string(run.settings.node_limit)},
        {"max_plies", std::to_string(run.settings.max_plies)},
        {"feature_library", std::string(kFeatureLibraryVersion)},
        {"dsl", std::string(kDslVersion)},
    };
    const std::map<std::string, std::string> time_control = {
        {"mode", "fixed_depth_and_node_limit"},
        {"depth", std::to_string(run.settings.search_depth)},
        {"node_limit", std::to_string(run.settings.node_limit)},
    };
    const std::map<std::string, std::string> orchestrator = {{"orchestrator", "none"}};

    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::experimental;
    participant.family = "fushigi_tane";
    participant.layer = kadoka::best::LayerType::full;
    participant.model_id = "evaluation_program_" + champion.hash;
    participant.model_version = std::string(kFeatureLibraryVersion) + "_" + std::string(kDslVersion);
    participant.search_config_hash = kadoka::best::compute_config_hash(search_config);
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash(orchestrator);
    participant.time_control_config_hash = kadoka::best::compute_config_hash(time_control);
    participant.id = kadoka::best::participant_id(participant);
    const auto errors = kadoka::best::validate_participant(participant);
    if (!errors.empty())
        throw std::invalid_argument("競技個体の検査に失敗しました: " + errors.front());
    (void)library;
    return participant;
}

} // namespace

std::string build_manifest_json(const OfficialRun& run, const FeatureLibrary& library) {
    const auto& champion = run.selected;
    const kadoka::best::Participant participant = participant_of(run, library);
    std::ostringstream out;
    out << "{\n";
    out << "  \"format\": \"kadoka.evaluation_program_manifest.v1\",\n";
    out << "  \"name\": \"不気味な種\",\n";
    out << "  \"issue\": \"#319\",\n";
    out << "  \"program\": {\"canonical\": " << json_string(champion.canonical_text)
        << ", \"hash\": " << json_string(champion.hash) << ", \"generation\": " << champion.generation
        << ", \"fitness\": " << num(champion.fitness) << "},\n";
    out << "  \"versions\": {\"feature_library\": " << json_string(std::string(kFeatureLibraryVersion))
        << ", \"dsl\": " << json_string(std::string(kDslVersion)) << "},\n";
    out << "  \"search\": {\"seed\": " << run.config.seed << ", \"population_size\": " << run.config.population_size
        << ", \"generations\": " << run.config.generations
        << ", \"offspring_per_generation\": " << run.config.offspring_per_generation
        << ", \"evaluations\": " << run.result.evaluations << "},\n";
    out << "  \"limits\": {\"max_depth\": " << run.config.limits.max_depth
        << ", \"max_nodes\": " << run.config.limits.max_nodes << ", \"max_ops\": " << run.config.limits.max_ops
        << "},\n";
    out << "  \"fitness\": {\"kind\": \"match_score\", \"reference\": \"" << kPieceCountReferenceName << "\", "
        << "\"reference_coefficients\": " << json_list_int(run.reference_coefficients) << ", "
        << "\"search_depth\": " << run.settings.search_depth << ", \"node_limit\": " << run.settings.node_limit
        << ", \"max_plies\": " << run.settings.max_plies << ", \"train_openings\": " << json_list(run.train_openings)
        << ", \"heldout_openings\": " << json_list(run.heldout_openings)
        << ", \"reference_train\": " << num(run.reference_train)
        << ", \"reference_heldout\": " << num(run.reference_heldout) << "},\n";
    out << "  \"anti_overfit\": {\"min_margin\": " << num(run.policy.min_margin)
        << ", \"max_gap\": " << num(run.policy.max_gap) << ", \"train\": " << num(run.heldout.train_fitness)
        << ", \"heldout\": " << num(run.heldout.heldout_score) << ", \"gap\": " << num(run.heldout.gap)
        << ", \"passes\": " << (run.heldout.passes ? "true" : "false") << "},\n";
    out << "  \"measurement\": {\"fit_openings\": " << json_list(run.fit_openings)
        << ", \"selected_train\": " << summary_json(run.champion_train)
        << ", \"selected_heldout\": " << summary_json(run.champion_heldout)
        << ", \"reference_heldout\": " << summary_json(run.reference_heldout_summary) << "},\n";
    out << "  \"selection\": {\"seeds\": [" << run.config.seed << ", " << run.second_seed
        << "], \"validation_openings\": " << json_list(run.validation_openings)
        << ", \"candidates\": " << run.candidate_count << ", \"selected_hash\": " << json_string(run.selected.hash)
        << ", \"selected_validation\": " << num(run.selected_validation)
        << ", \"first_champion_hash\": " << json_string(run.result.champion.hash)
        << ", \"first_champion_heldout\": {\"heldout\": " << num(run.first_heldout.heldout_score)
        << ", \"gap\": " << num(run.first_heldout.gap)
        << ", \"passes\": " << (run.first_heldout.passes ? "true" : "false") << "}},\n";
    out << "  \"league\": {\"status\": \"not_registered\", \"depends_on\": \"#302\"},\n";
    out << "  \"participant\": {\"id\": " << json_string(participant.id.value)
        << ", \"kind\": \"experimental\", \"family\": \"fushigi_tane\", \"layer\": \"full\", \"model_id\": "
        << json_string(participant.model_id) << ", \"model_version\": " << json_string(participant.model_version)
        << ", \"search_config_hash\": " << json_string(participant.search_config_hash)
        << ", \"orchestrator_config_hash\": " << json_string(participant.orchestrator_config_hash)
        << ", \"time_control_config_hash\": " << json_string(participant.time_control_config_hash) << "}\n";
    out << "}\n";
    return out.str();
}

std::string build_registry_text(const OfficialRun& run, const FeatureLibrary& library) {
    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(participant_of(run, library));
    return kadoka::best::serialize_registry(registry);
}

} // namespace kadoka::evaluation_program
