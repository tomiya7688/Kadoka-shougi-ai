#include "kadoka/kizuna/dataset.hpp"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <unordered_map>

namespace kadoka::kizuna {
namespace {

/*
{
  "責務": { "number": "有限の実数を、往復で同じ値になる最短の表記にする" },
  "引数": { "v": "対象の値" },
  "戻り値": { "text": "JSON の数値" },
  "エラー": { "std::invalid_argument": "有限でないとき" }
}
*/
std::string number(double v) {
    if (!std::isfinite(v)) {
        throw std::invalid_argument("有限でない数値は記録できません");
    }
    char buffer[64];
    const auto end = std::to_chars(buffer, buffer + sizeof(buffer), v).ptr;
    return std::string(buffer, end);
}

/*
{
  "責務": { "quoted": "文字列を JSON の文字列にする（引用符・逆斜線・制御文字をエスケープする）" },
  "引数": { "s": "対象の文字列（UTF-8）" },
  "戻り値": { "text": "引用符つきの JSON 文字列" }
}
*/
std::string quoted(const std::string& s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 0x20U) {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(c)));
            out += buffer;
        } else {
            out += c;
        }
    }
    return out + "\"";
}

/*
{
  "責務": { "join": "列の各要素を変換して JSON の配列にする" },
  "引数": {
    "items": "要素の列",
    "convert": "要素を JSON にする関数"
  },
  "戻り値": { "text": "JSON の配列" }
}
*/
template <typename Items, typename Convert> std::string join(const Items& items, Convert convert) {
    std::string out = "[";
    for (const auto& item : items) {
        if (out.size() > 1) {
            out += ',';
        }
        out += convert(item);
    }
    return out + "]";
}

/*
{
  "責務": { "organism_json": "個体1体を JSON にする" },
  "引数": { "o": "対象の個体" },
  "戻り値": { "text": "JSON のオブジェクト" }
}
*/
std::string organism_json(const Organism& o) {
    return "{\"id\":" + std::to_string(o.id) + ",\"species\":" + quoted(species_name(o.species)) +
           ",\"genome\":" + join(o.genome.traits, number) + ",\"energy\":" + number(o.energy) +
           ",\"fitness\":" + number(o.fitness_ema) + ",\"age\":" + std::to_string(o.age) +
           ",\"parent_id\":" + (o.parent_id ? std::to_string(*o.parent_id) : "null") +
           ",\"born_turn\":" + std::to_string(o.born_turn) + "}";
}

/*
{
  "責務": { "event_name": "事象の種類の固定名を返す" },
  "引数": { "kind": "事象の種類" },
  "戻り値": { "name": "BIRTH などの固定名" }
}
*/
const char* event_name(EcoEventKind kind) {
    switch (kind) {
    case EcoEventKind::Birth:
        return "BIRTH";
    case EcoEventKind::Death:
        return "DEATH";
    case EcoEventKind::Mutation:
        return "MUTATION";
    case EcoEventKind::Extinction:
        return "EXTINCTION";
    case EcoEventKind::EmergencyRestore:
        return "EMERGENCY_RESTORE";
    case EcoEventKind::EcoCollapse:
        return "ECO_COLLAPSE";
    }
    return "UNKNOWN";
}

/*
{
  "責務": { "config_json": "調整値の全項目を JSON にする（再現用）" },
  "引数": { "c": "調整値" },
  "戻り値": { "text": "JSON のオブジェクト" }
}
*/
std::string config_json(const EcoConfig& c) {
    return std::string("{\"use_safe_floor\":") + (c.use_safe_floor ? "true" : "false") +
           ",\"safe_epsilon\":" + number(c.safe_epsilon) + ",\"population_cap\":" + std::to_string(c.population_cap) +
           ",\"max_candidates\":" + std::to_string(c.max_candidates) +
           ",\"density_penalty\":" + number(c.density_penalty) + ",\"mutation_rate\":" + number(c.mutation_rate) +
           ",\"mutation_strength\":" + number(c.mutation_strength) + ",\"food_rate\":" + number(c.food_rate) +
           ",\"metabolism\":" + number(c.metabolism) + ",\"birth_threshold\":" + number(c.birth_threshold) +
           ",\"birth_cost\":" + number(c.birth_cost) + ",\"energy_cap\":" + number(c.energy_cap) +
           ",\"initial_energy\":" + number(c.initial_energy) + ",\"alpha\":" + number(c.alpha) +
           ",\"max_age\":" + std::to_string(c.max_age) + ",\"grace\":" + std::to_string(c.grace) +
           ",\"death_fitness\":" + number(c.death_fitness) +
           ",\"rare_species_floor\":" + std::to_string(c.rare_species_floor) +
           ",\"quality_scale\":" + number(c.quality_scale) + ",\"td_scale\":" + number(c.td_scale) +
           ",\"monoculture_threshold\":" + number(c.monoculture_threshold) +
           ",\"niche_strength\":" + number(c.niche_strength) + ",\"symbiosis_bonus\":" + number(c.symbiosis_bonus) +
           "}";
}

} // namespace

/*
{
  "責務": { "dataset_header_line": "開始行を作る" },
  "引数": {
    "state": "手番 0 の生態系",
    "manifest": "初期集団の定義",
    "config": "調整値",
    "context": "一局の由来"
  },
  "戻り値": { "line": "JSON 1行" },
  "エラー": { "std::logic_error": "手番が確定済みのとき" }
}
*/
std::string dataset_header_line(const EcosystemState& state, const InitialPopulationManifest& manifest,
                                const EcoConfig& config, const DatasetContext& context) {
    if (state.turn() != 0) {
        throw std::logic_error("開始行は手番の確定前に作ります");
    }
    const auto count = [](std::size_t v) { return std::to_string(v); };
    return "{\"schema\":\"kadoka.kizuna.dataset\",\"version\":1,\"type\":\"header\",\"game_id\":" +
           quoted(context.game_id) + ",\"source\":" + quoted(context.source) +
           ",\"participant_id\":" + quoted(context.participant_id) +
           ",\"manifest\":{\"version\":" + quoted(manifest.version) +
           ",\"seed\":" + quoted(std::to_string(manifest.seed)) +
           ",\"population_size\":" + count(manifest.population_size) +
           ",\"species_minimum\":" + join(manifest.species_minimum, count) + "},\"config\":" + config_json(config) +
           ",\"organisms\":" + join(state.organisms(), organism_json) +
           ",\"state_hash\":" + quoted(std::to_string(state.state_hash())) + "}";
}

/*
{
  "責務": { "dataset_turn_line": "直前に確定した手番の行を作る" },
  "処理": ["1: 入力の整合を確かめる", "2: この手番の事象と系譜だけを取り出して1行にする"],
  "引数": {
    "state": "確定直後の生態系",
    "decision": "この手番の判断",
    "candidates": "この手番の候補",
    "eval_delta": "実際の手の評価の変化"
  },
  "戻り値": { "line": "JSON 1行" },
  "エラー": {
    "std::logic_error": "確定した手番が無い、または選択が要約と違うとき",
    "std::invalid_argument": "候補数と decision が合わないとき"
  }
}
*/
std::string dataset_turn_line(const EcosystemState& state, const EcoDecision& decision,
                              const std::vector<CandidateFeatures>& candidates, double eval_delta) {
    if (state.turn_records().empty() || state.turn_records().back().selected_index != decision.selected_index) {
        throw std::logic_error("判断に対応する確定済みの手番がありません");
    }
    if (decision.eco_vote.size() != candidates.size() || decision.organism_ids.size() != decision.proposals.size()) {
        throw std::invalid_argument("候補と判断が合いません");
    }
    const TurnRecord& r = state.turn_records().back();

    std::vector<std::string> proposals;
    for (std::size_t i = 0; i < decision.organism_ids.size(); ++i) {
        proposals.push_back("{\"organism_id\":" + std::to_string(decision.organism_ids[i]) +
                            ",\"candidate\":" + std::to_string(decision.proposals[i]) + "}");
    }
    std::vector<std::string> events;
    for (const auto& e : state.events()) {
        if (e.turn == r.turn) {
            events.push_back(std::string("{\"kind\":\"") + event_name(e.kind) + "\",\"organism_id\":" +
                             std::to_string(e.organism_id) + ",\"species\":" + quoted(species_name(e.species)) + "}");
        }
    }
    std::vector<std::string> lineage;
    for (const auto& l : state.lineage()) {
        if (l.turn == r.turn) {
            lineage.push_back("{\"parent_id\":" + std::to_string(l.parent_id) +
                              ",\"child_id\":" + std::to_string(l.child_id) + "}");
        }
    }
    const auto same = [](const std::string& s) { return s; };
    const auto candidate_json = [](const CandidateFeatures& c) {
        return "{\"features\":" + join(c.features, number) + ",\"base_score\":" + number(c.base_score) + "}";
    };
    return "{\"type\":\"turn\",\"turn\":" + std::to_string(r.turn) +
           ",\"candidates\":" + join(candidates, candidate_json) + ",\"eco_vote\":" + join(decision.eco_vote, number) +
           ",\"selected_index\":" + std::to_string(r.selected_index) + ",\"eval_delta\":" + number(eval_delta) +
           ",\"proposals\":" + join(proposals, same) + ",\"organisms\":" + join(state.organisms(), organism_json) +
           ",\"metrics\":{\"richness\":" + std::to_string(r.metrics.richness) +
           ",\"shannon\":" + number(r.metrics.shannon) + ",\"genome_diversity\":" + number(r.metrics.genome_diversity) +
           ",\"dominance\":" + number(r.metrics.dominance) +
           "},\"symbiosis_pairs\":" + std::to_string(r.symbiosis_pairs) + ",\"events\":" + join(events, same) +
           ",\"lineage\":" + join(lineage, same) + ",\"state_hash\":" + quoted(std::to_string(state.state_hash())) +
           "}";
}

/*
{
  "責務": { "dataset_result_line": "結果行を作る" },
  "処理": ["1: 系譜から子ごとの親を引き、生存個体の初代の祖先をたどる"],
  "引数": {
    "state": "終局時の生態系",
    "result": "対局の結果"
  },
  "戻り値": { "line": "JSON 1行" }
}
*/
std::string dataset_result_line(const EcosystemState& state, GameResult result) {
    std::unordered_map<std::uint64_t, std::uint64_t> parents;
    for (const auto& l : state.lineage()) {
        parents.emplace(l.child_id, l.parent_id);
    }
    const auto survivor = [&parents](const Organism& o) {
        std::uint64_t root = o.id;
        for (auto it = parents.find(root); it != parents.end(); it = parents.find(root)) {
            root = it->second;
        }
        return "{\"id\":" + std::to_string(o.id) + ",\"root_id\":" + std::to_string(root) + "}";
    };
    const char* name = result == GameResult::Win ? "win" : result == GameResult::Loss ? "loss" : "draw";
    return std::string("{\"type\":\"result\",\"result\":\"") + name + "\",\"turns\":" + std::to_string(state.turn()) +
           ",\"survivors\":" + join(state.organisms(), survivor) + "}";
}

} // namespace kadoka::kizuna
