#include "kadoka/pure_reference/technique_manifest.hpp"

#include <algorithm>
#include <cstdio>
#include <set>
#include <stdexcept>

namespace kadoka::pure_reference {

namespace {

/*
{
  "責務": "join_sorted: 文字列列を並びに依存しない1文字列へまとめる",
  "引数": "values: 対象",
  "戻り値": "ソート後にカンマで連結した文字列"
}
*/
std::string join_sorted(std::vector<std::string> values) {
    std::sort(values.begin(), values.end());
    std::string out;
    for (const auto& value : values) {
        if (!out.empty())
            out += ',';
        out += value;
    }
    return out;
}

/*
{
  "責務": "is_token: 空白・タブ・改行を含まない非空文字列か判定する",
  "引数": "value: 対象",
  "戻り値": "tokenならtrue"
}
*/
bool is_token(const std::string& value) {
    if (value.empty())
        return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) { return c > 0x20 && c < 0x7f; });
}

/*
{
  "責務": "win_rate: 引分を0.5勝として勝率を計算する",
  "引数": "wins: 勝ち / draws: 引分 / games: 総局数",
  "戻り値": "勝率。0局なら0"
}
*/
double win_rate(int wins, int draws, int games) {
    return games > 0 ? (wins + 0.5 * draws) / games : 0.0;
}

} /* namespace */

/*
{
  "責務": "tier_name: TechniqueTierを保存名へ変換する",
  "引数": "tier: 層",
  "戻り値": "保存名"
}
*/
std::string_view tier_name(TechniqueTier tier) noexcept {
    switch (tier) {
    case TechniqueTier::minimal:
        return "minimal";
    case TechniqueTier::reference:
        return "reference";
    case TechniqueTier::tuned_pure:
        return "tuned_pure";
    }
    return "invalid";
}

/*
{
  "責務": "stage_name: RegistryStageを保存名へ変換する",
  "引数": "stage: 登録段階",
  "戻り値": "段階名"
}
*/
std::string_view stage_name(RegistryStage stage) noexcept {
    switch (stage) {
    case RegistryStage::research_only:
        return "research_only";
    case RegistryStage::minimal_available:
        return "minimal_available";
    case RegistryStage::reference_available:
        return "reference_available";
    case RegistryStage::trained_checkpoint_available:
        return "trained_checkpoint_available";
    case RegistryStage::league_registered:
        return "league_registered";
    case RegistryStage::tuned_pure_available:
        return "tuned_pure_available";
    }
    return "invalid";
}

/*
{
  "責務": "validate_technique_manifest: 必須項目・Pure規約を検査する",
  "引数": "manifest: 検査対象",
  "戻り値": "エラー一覧",
  "処理": "1: tokenと接頭辞 2: helper・disabledの重複 3: 非決定時のseed"
}
*/
std::vector<std::string> validate_technique_manifest(const TechniqueManifest& manifest) {
    std::vector<std::string> errors;
    if (!is_token(manifest.technique_id) || manifest.technique_id.rfind("pure_", 0) != 0)
        errors.emplace_back("technique_id must be a token starting with pure_");
    const std::pair<const char*, const std::string*> required[] = {
        {"implementation_version", &manifest.implementation_version},
        {"game", &manifest.game},
        {"backend", &manifest.backend},
        {"compute_class", &manifest.compute_class},
        {"inference_budget", &manifest.inference_budget},
        {"training_source", &manifest.training_source},
        {"lineage", &manifest.lineage},
    };
    for (const auto& [name, value] : required) {
        if (value->empty() || value->find_first_of("\t\r\n") != std::string::npos)
            errors.emplace_back(std::string(name) + " must be non-empty single-line text");
    }
    if (tier_name(manifest.tier) == "invalid")
        errors.emplace_back("tier is invalid");
    if (stage_name(manifest.stage) == "invalid")
        errors.emplace_back("stage is invalid");
    const std::set<std::string> disabled(manifest.disabled_components.begin(), manifest.disabled_components.end());
    for (const auto& helper : manifest.helper_components) {
        if (disabled.count(helper) != 0)
            errors.emplace_back("helper component is also disabled: " + helper);
    }
    if (!manifest.deterministic && manifest.seed.empty())
        errors.emplace_back("non-deterministic manifest must record a seed");
    return errors;
}

/*
{
  "責務": "manifest_config: manifestの同一性を決める項目を正規化mapへ変換する",
  "引数": "manifest: 変換元",
  "戻り値": "正規化map"
}
*/
std::map<std::string, std::string> manifest_config(const TechniqueManifest& manifest) {
    return {
        {"technique_id", manifest.technique_id},
        {"implementation_version", manifest.implementation_version},
        {"game", manifest.game},
        {"backend", manifest.backend},
        {"tier", std::string(tier_name(manifest.tier))},
        {"helper_components", join_sorted(manifest.helper_components)},
        {"disabled_components", join_sorted(manifest.disabled_components)},
        {"training_source", manifest.training_source},
        {"checkpoint", manifest.checkpoint},
        {"compute_class", manifest.compute_class},
        {"inference_budget", manifest.inference_budget},
        {"deterministic", manifest.deterministic ? "true" : "false"},
        {"seed", manifest.seed},
        {"lineage", manifest.lineage},
        {"training_only", manifest.training_only ? "true" : "false"},
    };
}

/*
{
  "責務": "manifest_hash: manifest全体の安定hashを返す",
  "引数": "manifest: 対象",
  "戻り値": "hash文字列"
}
*/
std::string manifest_hash(const TechniqueManifest& manifest) {
    return best::compute_config_hash(manifest_config(manifest));
}

/*
{
  "責務": "make_participant: manifestから表示名に依存しない競技個体を作る",
  "引数": "manifest: 検証対象のmanifest",
  "戻り値": "個体。不正ならinvalid_argument"
}
*/
best::Participant make_participant(const TechniqueManifest& manifest) {
    const auto errors = validate_technique_manifest(manifest);
    if (!errors.empty())
        throw std::invalid_argument("invalid technique manifest: " + errors.front());
    best::Participant participant;
    participant.kind =
        manifest.checkpoint.empty() ? best::ParticipantKind::classical : best::ParticipantKind::experimental;
    participant.family = manifest.technique_id;
    participant.layer = best::LayerType::raw;
    participant.model_id = manifest.technique_id;
    participant.model_version = manifest.implementation_version;
    participant.search_config_hash = manifest_hash(manifest);
    participant.orchestrator_config_hash =
        best::compute_config_hash({{"helper_components", join_sorted(manifest.helper_components)},
                                   {"disabled_components", join_sorted(manifest.disabled_components)},
                                   {"tier", std::string(tier_name(manifest.tier))}});
    participant.time_control_config_hash = best::compute_config_hash(
        {{"inference_budget", manifest.inference_budget}, {"compute_class", manifest.compute_class}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": "make_provenance: 対局Datasetへ保存する出自を作る",
  "引数": "manifest: 対象",
  "戻り値": "出自"
}
*/
TechniqueProvenance make_provenance(const TechniqueManifest& manifest) {
    return {std::string(kSourceFamilyTechniqueReference), manifest.technique_id, manifest_hash(manifest)};
}

/*
{
  "責務": "validate_provenance: 出自の必須項目と固定値を検査する",
  "引数": "provenance: 対象",
  "戻り値": "エラー一覧"
}
*/
std::vector<std::string> validate_provenance(const TechniqueProvenance& provenance) {
    std::vector<std::string> errors;
    if (provenance.source_family != kSourceFamilyTechniqueReference)
        errors.emplace_back("source_family must be technique_reference");
    if (!is_token(provenance.technique_id))
        errors.emplace_back("technique_id must be a token");
    if (!is_token(provenance.config_hash))
        errors.emplace_back("config_hash must be a token");
    return errors;
}

/*
{
  "責務": "register_for_league: League登録契約を検査して共通Registryへ登録する",
  "引数": "registry: 登録先 / manifest: 対象manifest",
  "戻り値": "登録した個体",
  "エラー": "invalid_argument: 契約違反または重複"
}
*/
best::Participant register_for_league(best::ParticipantRegistry& registry, const TechniqueManifest& manifest) {
    if (manifest.tier == TechniqueTier::minimal)
        throw std::invalid_argument("minimal tier is benchmark only and is not registered to the league");
    if (manifest.stage < RegistryStage::reference_available)
        throw std::invalid_argument("stage must be reference_available or later for league registration");
    best::Participant participant = make_participant(manifest);
    registry.register_participant(participant);
    return participant;
}

/*
{
  "責務": "validate_fair_compute: 計算条件の一致を検査する",
  "引数": "treatment: Technique側 / control: 対照側",
  "戻り値": "不一致項目のエラー一覧"
}
*/
std::vector<std::string> validate_fair_compute(const FairComputeSpec& treatment, const FairComputeSpec& control) {
    std::vector<std::string> errors;
    const auto check = [&](const char* name, const std::string& a, const std::string& b) {
        if (a.empty() || b.empty())
            errors.emplace_back(std::string(name) + " must be specified on both sides");
        else if (a != b)
            errors.emplace_back(std::string(name) + " differs between treatment and control");
    };
    check("architecture", treatment.architecture, control.architecture);
    check("dataset_budget", treatment.dataset_budget, control.dataset_budget);
    check("train_compute", treatment.train_compute, control.train_compute);
    check("inference_time_ms", treatment.inference_time_ms, control.inference_time_ms);
    check("hardware", treatment.hardware, control.hardware);
    return errors;
}

/*
{
  "責務": "validate_training_only_pair: training-only Techniqueの比較規約を検査する",
  "引数": "treatment: Technique個体 / control: 対照個体 / treatment_spec・control_spec: 計算条件",
  "戻り値": "エラー一覧"
}
*/
std::vector<std::string> validate_training_only_pair(const TechniqueManifest& treatment,
                                                     const TechniqueManifest& control,
                                                     const FairComputeSpec& treatment_spec,
                                                     const FairComputeSpec& control_spec) {
    std::vector<std::string> errors;
    if (!treatment.training_only)
        errors.emplace_back("treatment must be a training_only technique");
    if (control.training_only)
        errors.emplace_back("control must be trained normally (training_only=false)");
    if (treatment.checkpoint.empty() || control.checkpoint.empty())
        errors.emplace_back("both sides must reference a checkpoint");
    if (treatment.game != control.game || treatment.backend != control.backend)
        errors.emplace_back("game and backend must match");
    if (treatment.inference_budget != control.inference_budget)
        errors.emplace_back("inference_budget must match");
    const auto compute = validate_fair_compute(treatment_spec, control_spec);
    errors.insert(errors.end(), compute.begin(), compute.end());
    return errors;
}

/*
{
  "責務": "build_dashboard: 対戦成績をPure個体ごとの比較行へ集計する",
  "引数": "results: 対戦成績",
  "戻り値": "pure_id順の行"
}
*/
std::vector<DashboardRow> build_dashboard(const std::vector<MatchSummary>& results) {
    struct Acc {
        int official_games = 0, official_wins = 0, official_draws = 0;
        int pure_games = 0, pure_wins = 0, pure_draws = 0;
    };
    std::map<std::string, Acc> acc;
    for (const auto& r : results) {
        const int games = r.wins + r.losses + r.draws;
        auto& a = acc[r.pure_id];
        if (r.opponent_is_official) {
            a.official_games += games;
            a.official_wins += r.wins;
            a.official_draws += r.draws;
        } else {
            a.pure_games += games;
            a.pure_wins += r.wins;
            a.pure_draws += r.draws;
        }
    }
    std::vector<DashboardRow> rows;
    for (const auto& [id, a] : acc) {
        rows.push_back({id, a.official_games, win_rate(a.official_wins, a.official_draws, a.official_games),
                        a.pure_games, win_rate(a.pure_wins, a.pure_draws, a.pure_games)});
    }
    return rows;
}

/*
{
  "責務": "render_dashboard: dashboard行をタブ区切りテキストにする",
  "引数": "rows: 行",
  "戻り値": "テキスト"
}
*/
std::string render_dashboard(const std::vector<DashboardRow>& rows) {
    std::string out = "pure_id\tofficial_games\tofficial_win_rate\tpure_games\tpure_win_rate\n";
    char buf[128];
    for (const auto& r : rows) {
        std::snprintf(buf, sizeof(buf), "\t%d\t%.4f\t%d\t%.4f\n", r.official_games, r.official_win_rate, r.pure_games,
                      r.pure_win_rate);
        out += r.pure_id + buf;
    }
    return out;
}

/*
{
  "責務": "detect_regression: 勝率低下がregressionか判定する",
  "引数": "baseline_rate: 基準 / current_rate: 現在 / games: 対局数 / tolerance: 許容低下幅 / min_games: 最小対局数",
  "戻り値": "regressionならtrue"
}
*/
bool detect_regression(double baseline_rate, double current_rate, int games, double tolerance, int min_games) noexcept {
    return games >= min_games && (baseline_rate - current_rate) > tolerance;
}

/*
{
  "責務": "initial_pure_batch: mainに実装がある単体Pure AIの初期投入manifestを返す",
  "戻り値": "Reference層のmanifest一覧"
}
*/
std::vector<TechniqueManifest> initial_pure_batch() {
    struct Entry {
        const char* id;
        const char* lineage;
    };
    const Entry entries[] = {
        {"pure_best_first_search", "best-first search (Pearl 1984)"},
        {"pure_flat_monte_carlo", "flat Monte Carlo move selection"},
        {"pure_simulated_annealing", "simulated annealing (Kirkpatrick 1983)"},
        {"pure_tabu_search", "tabu search (Glover 1986)"},
        {"pure_thompson_sampling", "Thompson sampling (Thompson 1933)"},
    };
    std::vector<TechniqueManifest> batch;
    for (const auto& e : entries) {
        TechniqueManifest m;
        m.technique_id = e.id;
        m.implementation_version = "v1";
        m.game = "shogi";
        m.backend = "kadoka_core_cpu";
        m.tier = TechniqueTier::reference;
        m.stage = RegistryStage::league_registered;
        m.helper_components = {"game_adapter", "legal_move_generator", "standard_evaluator"};
        m.disabled_components = {"opening_book", "neural_network", "other_technique_mixing"};
        m.training_source = "none";
        m.compute_class = "cpu_light";
        m.inference_budget = "fixed_node_budget";
        m.deterministic = true;
        m.seed = "fixed";
        m.lineage = e.lineage;
        batch.push_back(std::move(m));
    }
    return batch;
}

/*
{
  "責務": "register_initial_batch: 初期バッチを共通Registryへ一括登録する",
  "引数": "registry: 登録先",
  "戻り値": "登録した個体一覧"
}
*/
std::vector<best::Participant> register_initial_batch(best::ParticipantRegistry& registry) {
    std::vector<best::Participant> out;
    for (const auto& manifest : initial_pure_batch())
        out.push_back(register_for_league(registry, manifest));
    return out;
}

} /* namespace kadoka::pure_reference */
