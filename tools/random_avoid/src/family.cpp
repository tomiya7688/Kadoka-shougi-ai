#include "kadoka/random_avoid/family.hpp"

#include "kadoka/usi.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <numeric>
#include <random>
#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::random_avoid {
namespace {

/* 対局単位の抽選（persona・重み・手数）を手ごとの抽選と分ける component の加算値 */
constexpr std::uint64_t kGameComponent = 0x10000;

/* 手ごとの付随値（思考量・着手単位の重み）の component の加算値 */
constexpr std::uint64_t kValueComponent = 0x20000;

/*
{
  "責務": "unit: 乱数から [0, 1) の値を作る（標準の分布は実装差があるため使わない）",
  "引数": { "rng": "乱数源" },
  "戻り値": { "value": "[0, 1)" }
}
*/
double unit(std::mt19937_64& rng) {
    return static_cast<double>(rng() >> 11) * 0x1.0p-53;
}

/*
{
  "責務": "between: 下限と上限を含む整数を抽選する",
  "引数": { "rng": "乱数源", "low": "下限", "high": "上限" },
  "戻り値": { "value": "整数" }
}
*/
std::uint64_t between(std::mt19937_64& rng, const std::uint64_t low, const std::uint64_t high) {
    return low + rng() % (high - low + 1);
}

/*
{
  "責務": "gamma_sample: Gamma(alpha, 1) を Marsaglia-Tsang 法で抽選する",
  "引数": { "rng": "乱数源", "alpha": "形状（正）" },
  "戻り値": { "value": "正の値" }
}
*/
double gamma_sample(std::mt19937_64& rng, const double alpha) {
    if (alpha < 1.0)
        return gamma_sample(rng, alpha + 1.0) * std::pow(1.0 - unit(rng), 1.0 / alpha);
    const double d = alpha - 1.0 / 3.0;
    const double c = 1.0 / std::sqrt(9.0 * d);
    while (true) {
        const double radius = std::sqrt(-2.0 * std::log(1.0 - unit(rng)));
        const double x = radius * std::cos(6.283185307179586 * unit(rng));
        const double v = std::pow(1.0 + c * x, 3.0);
        if (v > 0.0 && std::log(1.0 - unit(rng)) < 0.5 * x * x + d - d * v + d * std::log(v))
            return d * v;
    }
}

/*
{
  "責務": "number_text: 数値を往復変換できる文字列にする",
  "引数": { "value": "数値" },
  "戻り値": { "text": "文字列" }
}
*/
template <typename T> std::string number_text(const T value) {
    std::array<char, 32> buffer{};
    return {buffer.data(), std::to_chars(buffer.data(), buffer.data() + buffer.size(), value).ptr};
}

/*
{
  "責務": "parse_number: 文字列全体を数値にする",
  "引数": { "text": "文字列", "value": "書き込み先" },
  "エラー": { "std::invalid_argument": "数値でない場合" }
}
*/
template <typename T> void parse_number(const std::string& text, T& value) {
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size())
        throw std::invalid_argument("invalid number in random family config: " + text);
}

/*
{
  "責務": "visit_numbers: 数値の設定項目を名前つきで順に処理する（保存と復元で項目を一致させる）",
  "引数": { "config": "設定", "visit": "名前と値を受け取る処理" }
}
*/
template <typename Config, typename Visit> void visit_numbers(Config& config, Visit visit) {
    visit("threshold", config.threshold);
    visit("temperature", config.temperature);
    visit("top_k", config.top_k);
    visit("epsilon", config.epsilon);
    visit("epsilon_decay_games", config.epsilon_decay_games);
    visit("epsilon_middle", config.epsilon_middle);
    visit("epsilon_end", config.epsilon_end);
    visit("opening_end_ply", config.opening_end_ply);
    visit("endgame_ply", config.endgame_ply);
    visit("lambda", config.lambda);
    visit("gap_scale", config.gap_scale);
    visit("budget_min", config.budget_min);
    visit("budget_max", config.budget_max);
    visit("alpha", config.alpha);
    visit("opening_min", config.opening_min);
    visit("opening_max", config.opening_max);
    visit("branch_min", config.branch_min);
    visit("branch_max", config.branch_max);
}

/*
{
  "責務": "persona（棋風）の名前と、特徴量への重み",
  "フィールド": { "name": "名前", "w": "material・king・tactical・mobility・capture・check・replies・rarity の順の重み" }
}
*/
struct Persona {
    std::string_view name;
    std::array<double, 8> w;
};

/* persona の一覧。重みは仮の値 #207 */
constexpr std::array<Persona, 9> kPersonas = {{
    {"aggressive", {-0.3, -0.5, -0.3, 0.0, 0.8, 0.8, 0.0, 0.0}},
    {"defensive", {-0.8, -1.0, -0.8, -0.3, 0.0, 0.0, 0.0, 0.0}},
    {"materialist", {-1.0, -0.3, -0.8, 0.0, 1.0, 0.0, 0.0, 0.0}},
    {"king_safety", {-0.2, -2.0, -0.2, 0.0, 0.0, 0.0, 0.0, 0.0}},
    {"simplifier", {-0.5, -0.5, -0.5, 0.0, 0.5, 0.0, -1.0, 0.0}},
    {"complexity", {-0.3, -0.5, -0.3, 0.0, -0.3, 0.0, 1.0, 0.0}},
    {"fast_win", {-0.2, -0.3, -0.2, 0.0, 0.3, 1.0, -0.5, 0.0}},
    {"long_win", {-0.8, -1.0, -0.8, -0.8, 0.0, 0.0, 0.0, 0.0}},
    {"rare_move", {-0.5, -0.8, -0.5, 0.0, 0.0, 0.0, 0.0, 1.0}},
}};

/*
{
  "責務": "greedy_of: 評価値が最大の位置を返す（同点は先の候補）",
  "引数": { "candidates": "1件以上の候補" },
  "戻り値": { "index": "位置" }
}
*/
std::size_t greedy_of(const std::vector<Candidate>& candidates) {
    std::size_t best_index = 0;
    for (std::size_t i = 1; i < candidates.size(); ++i) {
        if (candidates[i].eval > candidates[best_index].eval)
            best_index = i;
    }
    return best_index;
}

/*
{
  "責務": "ranked: 評価値の降順（同点は入力順）の位置の列を返す",
  "引数": { "candidates": "候補" },
  "戻り値": { "order": "位置の列" }
}
*/
std::vector<std::size_t> ranked(const std::vector<Candidate>& candidates) {
    std::vector<std::size_t> order(candidates.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&](const std::size_t a, const std::size_t b) { return candidates[a].eval > candidates[b].eval; });
    return order;
}

/*
{
  "責務": "epsilon_mix: 確率 epsilon で一様、残りを最善手に置く分布を作る",
  "引数": { "size": "候補数", "best_index": "最善手の位置", "epsilon": "[0, 1]" },
  "戻り値": { "probabilities": "分布" }
}
*/
std::vector<double> epsilon_mix(const std::size_t size, const std::size_t best_index, const double epsilon) {
    std::vector<double> result(size, epsilon / static_cast<double>(size));
    result[best_index] += 1.0 - epsilon;
    return result;
}

/*
{
  "責務": "softmax: 温度つきの分布を作る。温度0は最善手だけにする",
  "引数": { "candidates": "候補", "temperature": "非負" },
  "戻り値": { "probabilities": "分布" }
}
*/
std::vector<double> softmax(const std::vector<Candidate>& candidates, const double temperature) {
    const std::size_t best_index = greedy_of(candidates);
    if (temperature <= 0.0)
        return epsilon_mix(candidates.size(), best_index, 0.0);
    std::vector<double> result;
    double total = 0.0;
    for (const Candidate& candidate : candidates) {
        result.push_back(std::exp((candidate.eval - candidates[best_index].eval) / temperature));
        total += result.back();
    }
    for (double& value : result)
        value /= total;
    return result;
}

/*
{
  "責務": "json_string: 文字列をJSONの文字列にする",
  "引数": { "text": "文字列" },
  "戻り値": { "json": "引用符つきの文字列" }
}
*/
std::string json_string(const std::string_view text) {
    std::string result = "\"";
    for (const char ch : text) {
        if (ch == '"' || ch == '\\')
            result += '\\';
        if (static_cast<unsigned char>(ch) >= 0x20)
            result += ch;
    }
    return result + "\"";
}

/*
{
  "責務": "json_object: 文字列の表をJSONのobjectにする",
  "引数": { "map": "表" },
  "戻り値": { "json": "object" }
}
*/
std::string json_object(const std::map<std::string, std::string>& map) {
    std::string result = "{";
    for (const auto& [name, value] : map) {
        if (result.size() > 1)
            result += ',';
        result += json_string(name) + ':' + json_string(value);
    }
    return result + "}";
}

} /* namespace */

/* { "責務": "mode_name: 方式の識別名を返す（引数・戻り値・エラーは宣言を参照）" } */
std::string_view mode_name(const RandomMode mode) noexcept {
    switch (mode) {
    case RandomMode::uniform:
        return "pure_uniform_random_v1";
    case RandomMode::filtered_uniform:
        return "pure_random_avoid_v1";
    case RandomMode::softmax:
        return "pure_softmax_move_sampling_v1";
    case RandomMode::top_k:
        return "pure_topk_random_v1";
    case RandomMode::epsilon_greedy:
        return "pure_epsilon_greedy_v1";
    case RandomMode::rank:
        return "pure_rank_sampling_v1";
    case RandomMode::confidence:
        return "pure_uncertainty_random_v1";
    case RandomMode::phase:
        return "pure_phase_random_v1";
    case RandomMode::search_budget:
        return "pure_random_search_budget_v1";
    case RandomMode::evaluator_mix:
        return "pure_random_evaluator_mix_v1";
    case RandomMode::persona:
        return "pure_random_persona_v1";
    case RandomMode::opening:
        return "pure_random_opening_then_strong_v1";
    case RandomMode::branch:
        return "pure_random_branch_point_v1";
    }
    return "pure_uniform_random_v1";
}

/* { "責務": "config_to_map: 設定を文字列の表にする（引数・戻り値・エラーは宣言を参照）" } */
std::map<std::string, std::string> config_to_map(const RandomFamilyConfig& config) {
    std::map<std::string, std::string> map = {{"schema", std::string(kFamilySchemaVersion)},
                                              {"mode", std::string(mode_name(config.mode))},
                                              {"variant", std::string(variant_name(config.variant))},
                                              {"feature_set_version", std::string(kFeatureSetVersion)},
                                              {"budget_unit", config.budget_unit}};
    visit_numbers(config, [&](const char* name, const auto& value) { map[name] = number_text(value); });
    return map;
}

/* { "責務": "config_from_map: 表から設定を復元して検査する（引数・戻り値・エラーは宣言を参照）" } */
RandomFamilyConfig config_from_map(const std::map<std::string, std::string>& map) {
    const auto schema = map.find("schema");
    if (schema == map.end() || schema->second != kFamilySchemaVersion)
        throw std::invalid_argument("unsupported random family schema");
    RandomFamilyConfig config;
    std::set<std::string> known = {"schema", "mode", "variant", "feature_set_version", "budget_unit"};
    visit_numbers(config, [&](const char* name, auto& value) {
        known.insert(name);
        if (const auto found = map.find(name); found != map.end())
            parse_number(found->second, value);
    });
    for (const auto& [name, value] : map) {
        if (!known.contains(name))
            throw std::invalid_argument("unknown random family config key: " + name);
        if (name == "variant")
            config.variant = parse_variant(value);
        else if (name == "budget_unit")
            config.budget_unit = value;
        else if (name == "feature_set_version" && value != kFeatureSetVersion)
            throw std::invalid_argument("unsupported feature set version");
    }
    bool found_mode = false;
    for (int i = 0; i <= static_cast<int>(RandomMode::branch); ++i) {
        const auto mode = static_cast<RandomMode>(i);
        if (const auto found = map.find("mode"); found != map.end() && found->second == mode_name(mode)) {
            config.mode = mode;
            found_mode = true;
        }
    }
    if (!found_mode)
        throw std::invalid_argument("random family config needs a known mode");
    validate_config(config);
    return config;
}

/* { "責務": "validate_config: 設定の値域を検査する（引数・戻り値・エラーは宣言を参照）" } */
void validate_config(const RandomFamilyConfig& config) {
    for (const double value : {config.threshold, config.epsilon, config.epsilon_middle, config.epsilon_end}) {
        if (!(value >= 0.0 && value <= 1.0))
            throw std::invalid_argument("threshold and epsilon must be in [0, 1]");
    }
    for (const double value : {config.temperature, config.lambda, config.epsilon_decay_games}) {
        if (!std::isfinite(value) || value < 0.0)
            throw std::invalid_argument("temperature, lambda and decay must be finite and non-negative");
    }
    if (!(config.gap_scale > 0.0) || !std::isfinite(config.alpha) || !(config.alpha > 0.0) || config.top_k == 0)
        throw std::invalid_argument("gap_scale, alpha and top_k must be positive");
    if (config.budget_min > config.budget_max || config.opening_min > config.opening_max ||
        config.branch_min > config.branch_max || config.opening_end_ply > config.endgame_ply)
        throw std::invalid_argument("range minimum must not exceed maximum");
    if (config.budget_unit != "nodes" && config.budget_unit != "depth" && config.budget_unit != "time_ms" &&
        config.budget_unit != "simulations")
        throw std::invalid_argument("unknown budget unit");
}

/* { "責務": "default_candidates: 悪さの符号反転を評価値にした候補を作る（引数・戻り値・エラーは宣言を参照）" } */
std::vector<Candidate> default_candidates(const shogi::Position& position, std::span<const Move> legal_moves,
                                          const VariantWeights& weights) {
    std::vector<Candidate> candidates;
    for (const Move& move : legal_moves)
        candidates.push_back({move, -combined_badness(compute_features(position, move), weights)});
    return candidates;
}

/* { "責務": "sample_family: 方式の分布から1手を抽選する（引数・戻り値・エラーは宣言を参照）" } */
FamilyDecision sample_family(const RandomFamilyConfig& config, const RandomSeedKey& key, const std::uint64_t game_id,
                             const std::uint64_t ply, const shogi::Position& position,
                             std::vector<Candidate> candidates, const std::uint64_t games_played) {
    validate_config(config);
    for (const Candidate& candidate : candidates) {
        if (!std::isfinite(candidate.eval) || !(candidate.confidence >= 0.0 && candidate.confidence <= 1.0) ||
            !(candidate.disagreement >= 0.0 && candidate.disagreement <= 1.0))
            throw std::invalid_argument("candidate eval, confidence or disagreement is invalid");
    }
    FamilyDecision decision;
    decision.seed = derive_seed(key, game_id, ply);
    if (candidates.empty())
        return decision;

    std::mt19937_64 move_rng(decision.seed);
    RandomSeedKey game_key = key;
    game_key.component_id += kGameComponent;
    std::mt19937_64 game_rng(derive_seed(game_key, game_id, 0));
    RandomSeedKey value_key = key;
    value_key.component_id += kValueComponent;
    std::mt19937_64 value_rng(derive_seed(value_key, game_id, ply));

    /* 評価値を差し替える方式（重み混合・persona）は、分布を作る前に評価値を書き換える。 */
    if (config.mode == RandomMode::evaluator_mix) {
        std::array<double, 4> draw{};
        double total = 0.0;
        for (double& value : draw) {
            value = gamma_sample(value_rng, config.alpha);
            total += value;
        }
        if (!(total > 0.0)) {
            draw = {1, 1, 1, 1};
            total = 4;
        }
        const VariantWeights weights{draw[0] / total, draw[1] / total, draw[2] / total, draw[3] / total};
        for (Candidate& candidate : candidates)
            candidate.eval = -combined_badness(compute_features(position, candidate.move), weights);
        decision.sampled["weights"] = weights_text(weights);
    }
    if (config.mode == RandomMode::persona) {
        const Persona& persona = kPersonas[game_rng() % kPersonas.size()];
        for (Candidate& candidate : candidates) {
            const MoveFeatures f = compute_features(position, candidate.move);
            const std::array<double, 8> values = {f.material, f.king,  f.tactical, f.mobility,
                                                  f.capture,  f.check, f.replies,  candidate.rarity};
            candidate.eval = std::inner_product(values.begin(), values.end(), persona.w.begin(), 0.0);
        }
        decision.sampled["persona"] = std::string(persona.name);
    }

    const std::size_t size = candidates.size();
    const std::size_t best_index = greedy_of(candidates);
    std::vector<double> p = epsilon_mix(size, best_index, 0.0);
    switch (config.mode) {
    case RandomMode::uniform:
        p.assign(size, 1.0 / static_cast<double>(size));
        break;
    case RandomMode::filtered_uniform: {
        /* 評価値は悪さの符号反転とみなす（default_candidates の規約）。全部悪手なら least-bad 集合。 */
        std::vector<bool> keep(size);
        std::size_t count = 0;
        for (std::size_t i = 0; i < size; ++i) {
            keep[i] = -candidates[i].eval < config.threshold;
            count += keep[i] ? 1 : 0;
        }
        if (count == 0) {
            for (std::size_t i = 0; i < size; ++i) {
                keep[i] = candidates[i].eval == candidates[best_index].eval;
                count += keep[i] ? 1 : 0;
            }
            decision.sampled["least_bad_fallback"] = "true";
        }
        for (std::size_t i = 0; i < size; ++i)
            p[i] = keep[i] ? 1.0 / static_cast<double>(count) : 0.0;
        break;
    }
    case RandomMode::softmax:
    case RandomMode::evaluator_mix:
    case RandomMode::persona:
        p = softmax(candidates, config.temperature);
        break;
    case RandomMode::top_k: {
        const std::vector<std::size_t> order = ranked(candidates);
        const std::size_t k = std::min<std::size_t>(config.top_k, size);
        p.assign(size, 0.0);
        for (std::size_t i = 0; i < k; ++i)
            p[order[i]] = 1.0 / static_cast<double>(k);
        break;
    }
    case RandomMode::epsilon_greedy: {
        double epsilon = config.epsilon;
        if (config.epsilon_decay_games > 0.0)
            epsilon *= std::exp(-static_cast<double>(games_played) / config.epsilon_decay_games);
        p = epsilon_mix(size, best_index, epsilon);
        break;
    }
    case RandomMode::rank: {
        const std::vector<std::size_t> order = ranked(candidates);
        double total = 0.0;
        for (std::size_t r = 0; r < size; ++r) {
            p[order[r]] = std::exp(-config.lambda * static_cast<double>(r));
            total += p[order[r]];
        }
        for (double& value : p)
            value /= total;
        break;
    }
    case RandomMode::confidence: {
        const std::vector<std::size_t> order = ranked(candidates);
        const double gap = size > 1 ? candidates[order[0]].eval - candidates[order[1]].eval : config.gap_scale;
        const double closeness = std::clamp(1.0 - gap / config.gap_scale, 0.0, 1.0);
        const double uncertainty =
            std::max({1.0 - candidates[best_index].confidence, closeness, candidates[best_index].disagreement});
        decision.sampled["uncertainty"] = number_text(uncertainty);
        p = epsilon_mix(size, best_index, uncertainty);
        break;
    }
    case RandomMode::phase: {
        const double epsilon = ply < config.opening_end_ply ? config.epsilon
                               : ply < config.endgame_ply   ? config.epsilon_middle
                                                            : config.epsilon_end;
        p = epsilon_mix(size, best_index, epsilon);
        break;
    }
    case RandomMode::search_budget:
        /* 着手は評価値どおりに選び、思考量だけを抽選する。適用は呼び出し側の探索が行う。 */
        decision.sampled["budget"] = number_text(between(value_rng, config.budget_min, config.budget_max));
        decision.sampled["budget_unit"] = config.budget_unit;
        break;
    case RandomMode::opening: {
        const std::uint64_t length = between(game_rng, config.opening_min, config.opening_max);
        decision.sampled["opening_plies"] = number_text(length);
        if (ply < length)
            p = softmax(candidates, config.temperature);
        break;
    }
    case RandomMode::branch: {
        const std::uint64_t branch_ply = between(game_rng, config.branch_min, config.branch_max);
        decision.sampled["branch_ply"] = number_text(branch_ply);
        if (ply == branch_ply)
            p = softmax(candidates, config.temperature);
        break;
    }
    }

    const double target = unit(move_rng);
    double cumulative = 0.0;
    std::size_t index = 0;
    for (std::size_t i = 0; i < size; ++i) {
        if (p[i] <= 0.0)
            continue;
        index = i;
        cumulative += p[i];
        if (target < cumulative)
            break;
    }
    decision.selected = candidates[index].move;
    decision.selected_index = index;
    decision.greedy_index = best_index;
    decision.probabilities = std::move(p);
    decision.candidates = std::move(candidates);
    return decision;
}

/* { "責務": "add: 抽選結果を集計に加える（引数・戻り値・エラーは宣言を参照）" } */
void RandomnessBudget::add(const FamilyDecision& decision) noexcept {
    if (!decision.selected)
        return;
    ++decisions;
    std::size_t support = 0;
    for (const double p : decision.probabilities) {
        if (p > 0.0) {
            ++support;
            entropy_sum -= p * std::log(p);
        }
    }
    stochastic_decisions += support > 1 ? 1 : 0;
    const double regret =
        decision.candidates[decision.greedy_index].eval - decision.candidates[decision.selected_index].eval;
    deviations += decision.selected_index != decision.greedy_index ? 1 : 0;
    cumulative_regret += regret;
    surprisal_sum -= std::log(std::max(1e-12, decision.probabilities[decision.greedy_index]));
}

/* { "責務": "provenance_json: 抽選を1行のJSONにする（引数・戻り値・エラーは宣言を参照）" } */
std::string provenance_json(const RandomFamilyConfig& config, const RandomSeedKey& key, const std::uint64_t game_id,
                            const std::uint64_t ply, const shogi::Position& position, const FamilyDecision& decision) {
    const std::map<std::string, std::string> map = config_to_map(config);
    const std::string weights = weights_text(variant_weights(config.variant));
    std::string line = "{\"source_family\":\"random_exploration\",\"filter_family\":\"random_avoid\"";
    line += ",\"random_policy\":" + json_string(mode_name(config.mode));
    line += ",\"evaluator_variant\":" + json_string(variant_name(config.variant));
    line += ",\"feature_set_version\":" + json_string(kFeatureSetVersion);
    line += ",\"weight_vector\":" + json_string(weights);
    line += ",\"weight_hash\":" + json_string(best::compute_config_hash({{"weights", weights}}));
    line += ",\"threshold\":" + number_text(config.threshold);
    line += ",\"config\":" + json_object(map);
    line += ",\"global_seed\":" + number_text(key.global_seed);
    line += ",\"participant_id\":" + number_text(key.participant_id);
    line += ",\"component_id\":" + number_text(key.component_id);
    line += ",\"seed\":" + number_text(decision.seed);
    line += ",\"rng_version\":\"mt19937_64_unit53_v1\"";
    line += ",\"game_id\":" + number_text(game_id) + ",\"ply\":" + number_text(ply);
    line += ",\"sfen\":" + json_string(position.to_sfen());
    line += ",\"sampled\":" + json_object(decision.sampled);
    line += ",\"candidates\":[";
    for (std::size_t i = 0; i < decision.candidates.size(); ++i) {
        if (i > 0)
            line += ',';
        line += "{\"move\":" + json_string(shogi::move_to_usi(decision.candidates[i].move));
        line += ",\"eval\":" + number_text(decision.candidates[i].eval);
        line += ",\"p\":" + number_text(decision.probabilities[i]) + "}";
    }
    line += "],\"played_move\":";
    line += decision.selected ? json_string(shogi::move_to_usi(*decision.selected)) : std::string("null");
    return line + ",\"teacher_label\":null}";
}

/* { "責務": "make_participant: 設定から参加者を作る（引数・戻り値・エラーは宣言を参照）" } */
best::Participant make_participant(const RandomFamilyConfig& config, const std::string& match_config_hash) {
    validate_config(config);
    best::Participant participant;
    participant.kind = best::ParticipantKind::experimental;
    participant.family = "random_exploration";
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(mode_name(config.mode)) + "." + std::string(variant_name(config.variant));
    participant.model_version = std::string(kFeatureSetVersion);
    participant.search_config_hash = best::compute_config_hash(config_to_map(config));
    participant.orchestrator_config_hash = match_config_hash;
    participant.time_control_config_hash = match_config_hash;
    participant.id = best::participant_id(participant);
    return participant;
}

/* { "責務": "register_variant_population: 12個体を登録する（引数・戻り値・エラーは宣言を参照）" } */
std::vector<RandomFamilyConfig> register_variant_population(best::ParticipantRegistry& registry,
                                                            const std::string& match_config_hash) {
    std::vector<RandomFamilyConfig> configs;
    for (const auto variant : {EvaluatorVariant::material, EvaluatorVariant::king_safety, EvaluatorVariant::tactical,
                               EvaluatorVariant::balanced}) {
        for (const auto preset : {AvoidPreset::loose, AvoidPreset::standard, AvoidPreset::strict}) {
            RandomFamilyConfig config;
            config.mode = RandomMode::filtered_uniform;
            config.variant = variant;
            config.threshold = preset_config(preset).unsafe_threshold;
            registry.register_participant(make_participant(config, match_config_hash));
            configs.push_back(config);
        }
    }
    return configs;
}

} /* namespace kadoka::random_avoid */
