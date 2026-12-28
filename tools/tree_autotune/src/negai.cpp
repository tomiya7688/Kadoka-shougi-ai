#include "kadoka/tree/negai.hpp"

#include "kadoka/dataset/dataset_transformer.hpp"
#include "kadoka/json/json_document.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <fstream>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>

namespace kadoka::shogi::tree {
namespace {

namespace json = kadoka::shogi::json;

/* {"責務": {"number": "往復可能な表記にする"}, "引数": {"value": "数値"}, "戻り値": ["文字列"]} */
std::string number(double value) {
    char buffer[64];
    const auto done = std::to_chars(buffer, buffer + sizeof(buffer), value);
    return std::string(buffer, done.ptr);
}

/* {"責務": {"score": "得点率を返す（引分0.5、対局0は0）"}, "引数": {"t": "勝敗数"}, "戻り値": ["得点率"]} */
double score(const MatchTally& t) {
    const auto games = t.wins + t.losses + t.draws;
    return games == 0 ? 0.0 : (static_cast<double>(t.wins) + 0.5 * static_cast<double>(t.draws)) / games;
}

/* {"責務": {"write_file": "ファイルを書く"}, "引数": {"path": "先", "data": "内容"}, "エラー": ["失敗は例外"]} */
void write_file(const std::filesystem::path& path, const std::string& data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << data;
    out.flush();
    if (!out) {
        throw std::runtime_error("cannot write " + path.string());
    }
}

/* {"責務": {"read_file": "ファイル全体を読む"}, "引数": {"path": "元"}, "戻り値": ["内容"], "エラー": ["失敗は例外"]} */
std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("cannot read " + path.string());
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

/* {"責務": {"text_field": "必須の項目の値を文字列で返す"}, "引数": {"node": "object", "key": "名前"}, "戻り値": ["値"], "エラー": ["欠落は例外"]} */
const std::string& text_field(const json::Node& node, std::string_view key) {
    const json::Node* found = node.find(key);
    if (found == nullptr) {
        throw std::invalid_argument("missing field: " + std::string(key));
    }
    return found->text;
}

/* {"責務": {"tuning_to_json": "tuning_state.json を作る。名前は英数字と_のみ受け付ける"}, "引数": {"state": "状態"}, "戻り値": ["JSON"]} */
std::string tuning_to_json(const TuningState& state) {
    const auto quoted = [](const std::string& name) {
        if (name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") !=
            std::string::npos) {
            throw std::invalid_argument("unsupported name in tuning state: " + name);
        }
        return "\"" + name + "\"";
    };
    std::string out = "{\"optimizer\":" + quoted(state.optimizer) + ",\"seed\":" + std::to_string(state.seed) +
                      ",\"generation\":" + std::to_string(state.generation) + ",\"space\":[";
    for (std::size_t i = 0; i < state.space.parameters.size(); ++i) {
        const auto& p = state.space.parameters[i];
        out += (i == 0 ? "{" : ",{") + std::string("\"name\":") + quoted(p.name) + ",\"min\":" + number(p.min) +
               ",\"max\":" + number(p.max) + ",\"steps\":" + std::to_string(p.steps) + "}";
    }
    out += "],\"trials\":[";
    for (std::size_t i = 0; i < state.trials.size(); ++i) {
        const auto& trial = state.trials[i];
        out += (i == 0 ? "{" : ",{") + std::string("\"index\":") + std::to_string(trial.candidate.index) +
               ",\"objective\":" + number(trial.objective) + ",\"values\":{";
        for (std::size_t v = 0; v < trial.candidate.values.size(); ++v) {
            const auto& value = trial.candidate.values[v];
            out += (v == 0 ? "" : ",") + quoted(value.name) + ":" + number(value.value);
        }
        out += "}}";
    }
    return out + "]}";
}

/* {"責務": {"tuning_from_json": "tuning_state.json を復元する"}, "引数": {"text": "JSON"}, "戻り値": ["状態"], "エラー": ["破損は例外"]} */
TuningState tuning_from_json(const std::string& text) {
    const json::Node root = json::parse(text);
    TuningState state{};
    state.optimizer = text_field(root, "optimizer");
    state.seed = std::stoull(text_field(root, "seed"));
    state.generation = std::stoull(text_field(root, "generation"));
    const json::Node* space = root.find("space");
    const json::Node* trials = root.find("trials");
    if (space == nullptr || trials == nullptr) {
        throw std::invalid_argument("tuning state needs space and trials");
    }
    for (const auto& p : space->values) {
        state.space.parameters.push_back({text_field(p, "name"), std::stod(text_field(p, "min")),
                                          std::stod(text_field(p, "max")),
                                          static_cast<std::size_t>(std::stoull(text_field(p, "steps")))});
    }
    for (const auto& t : trials->values) {
        Trial trial{};
        trial.candidate.index = std::stoull(text_field(t, "index"));
        trial.objective = std::stod(text_field(t, "objective"));
        const json::Node* values = t.find("values");
        if (values == nullptr) {
            throw std::invalid_argument("trial needs values");
        }
        for (std::size_t i = 0; i < values->keys.size(); ++i) {
            trial.candidate.values.push_back({values->keys[i], std::stod(values->values[i].text)});
        }
        state.trials.push_back(std::move(trial));
    }
    return state;
}

/* {"責務": {"kFiles": "metadata.json がhashを持つファイル"}} */
constexpr const char* kFiles[] = {"tree.dat",          "source_stats.dat",     "search_config.json",
                                  "tuning_state.json", "training_recipe.json", "evaluation.json"};

} /* namespace */

/* {"責務": {"weights_from_recipe": "Recipe の出所重みを view の重みにする"}} */
SourceWeights weights_from_recipe(const training::OfficialTrainingRecipe& recipe) {
    const auto& w = recipe.source_weights;
    return {w.self, w.league, w.external, w.human, 0.0};
}

/* {"責務": {"records_for_recipe": "Recipe のデータセットだけを選ぶ"}} */
std::vector<GameRecord> records_for_recipe(const std::vector<GameRecord>& pool,
                                           const training::OfficialTrainingRecipe& recipe) {
    std::set<std::string> wanted;
    for (const auto& dataset : recipe.datasets) {
        wanted.insert(dataset.dataset_id);
    }
    std::vector<GameRecord> selected;
    std::copy_if(pool.begin(), pool.end(), std::back_inserter(selected),
                 [&wanted](const GameRecord& record) { return wanted.count(record.dataset_id) != 0; });
    return selected;
}

/* {"責務": {"tree_player": "蓄積木と探索設定から対局者を作る"}} */
MoveChooser tree_player(const TreeGame& game, const TreeTrainingBaseModel& model, const SearchHooks& hooks) {
    auto owned = std::make_shared<const TreeTrainingBaseModel>(model);
    return [&game, owned, hooks](const Line& line, std::uint64_t seed, PlayStats& stats) {
        const auto started = std::chrono::steady_clock::now();
        const SearchLog log = search_tree(game, owned->tree, owned->ledger, line, owned->config, hooks, seed);
        stats.wall_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        ++stats.moves;
        stats.nodes += log.nodes;
        stats.peak_nodes = std::max(stats.peak_nodes, log.nodes);
        const double resign = owned->config.resign_threshold;
        return resign < 1.0 && log.root_value < -resign ? std::string{} : log.move;
    };
}

/* {"責務": {"play_match": "先後を入れ替えて指す"}} */
MatchTally play_match(const TreeGame& game, const MoveChooser& first, const MoveChooser& second,
                      const std::vector<Line>& openings, std::uint64_t seed, std::uint32_t max_plies,
                      PlayStats& stats) {
    MatchTally tally{};
    PlayStats ignored{};
    for (std::size_t o = 0; o < openings.size(); ++o) {
        for (std::size_t side = 0; side < 2; ++side) {
            Line line = openings[o];
            int result = 0; // 先手視点
            while (true) {
                const int sign = line.size() % 2 == 0 ? 1 : -1;
                if (const auto done = game.outcome(line)) {
                    result = sign * *done;
                    break;
                }
                if (line.size() >= max_plies) {
                    break;
                }
                const bool mine = line.size() % 2 == side;
                const std::string move =
                    (mine ? first : second)(line, seed + o * 100003 + line.size(), mine ? stats : ignored);
                if (move.empty()) {
                    result = -sign;
                    break;
                }
                const auto legal = game.legal_moves(line);
                if (std::find(legal.begin(), legal.end(), move) == legal.end()) {
                    throw std::invalid_argument("player returned an illegal move: " + move);
                }
                line.push_back(move);
            }
            const int mine = side == 0 ? result : -result;
            (mine > 0 ? tally.wins : mine < 0 ? tally.losses : tally.draws) += 1;
        }
    }
    return tally;
}

/* {"責務": {"elo_lower_bound": "95%信頼下限を Elo 差にする"}} */
double elo_lower_bound(const MatchTally& t) {
    const auto games = static_cast<double>(t.wins + t.losses + t.draws);
    if (games == 0) {
        return -10000.0;
    }
    const double mean = score(t);
    const double variance =
        (t.wins * std::pow(1.0 - mean, 2) + t.draws * std::pow(0.5 - mean, 2) + t.losses * std::pow(mean, 2)) / games;
    const double floor = 1.0 / (2.0 * games + 2.0);
    const double low = std::clamp(mean - 1.96 * std::sqrt(variance / games), floor, 1.0 - floor);
    return -400.0 * std::log10(1.0 / low - 1.0);
}

/* {"責務": {"evaluate_candidate": "固定評価セットで比べて昇格ゲートへ通す"}} */
Evaluation evaluate_candidate(const TreeGame& game, const TreeTrainingBaseModel& champion,
                              const TreeTrainingBaseModel& candidate, const EvaluationSuite& suite,
                              const training::OfficialTrainingRecipe& recipe, const SearchHooks& hooks) {
    for (const auto& dataset : recipe.datasets) {
        if (dataset.dataset_id == suite.dataset_id) {
            throw std::invalid_argument("evaluation dataset must not be a training dataset");
        }
    }
    for (const auto& [game_id, dataset_id] : candidate.ledger.applied_keys) {
        if (dataset_id == suite.dataset_id) {
            throw std::invalid_argument("evaluation dataset was used for training");
        }
    }
    const MoveChooser old_player = tree_player(game, champion, hooks);
    const MoveChooser new_player = tree_player(game, candidate, hooks);
    PlayStats old_stats{};
    PlayStats new_stats{};
    Evaluation evaluation{};
    evaluation.dataset_id = suite.dataset_id;
    evaluation.versus_champion =
        play_match(game, new_player, old_player, suite.openings, suite.seed, suite.max_plies, new_stats);
    const MatchTally& t = evaluation.versus_champion;
    static_cast<void>(play_match(game, old_player, new_player, suite.openings, suite.seed, suite.max_plies, old_stats));

    best::GateInput input{};
    input.champion.model = {std::string(kNegaiModelId) + ".champion", "1"};
    input.candidate.model = {std::string(kNegaiModelId) + ".candidate", "1"};
    input.champion.games = input.candidate.games = t.wins + t.losses + t.draws;
    input.champion.wins = input.candidate.losses = t.losses;
    input.champion.losses = input.candidate.wins = t.wins;
    input.champion.draws = input.candidate.draws = t.draws;
    input.candidate.rating = input.champion.rating + elo_lower_bound(t);
    input.thresholds.min_games_champion = input.thresholds.min_games_candidate = suite.min_games;
    input.thresholds.min_score_rate = 0.5;
    input.thresholds.min_rating_margin = suite.min_rating_margin;

    const auto add = [&input](const std::string& name, double before, double after, bool higher, double allowed) {
        input.champion.metrics[name] = before;
        input.candidate.metrics[name] = after;
        input.thresholds.safety_rules.push_back(
            {name, higher ? best::MetricDirection::higher_is_better : best::MetricDirection::lower_is_better, allowed});
    };
    const auto per_move = [](const PlayStats& s) {
        return s.moves == 0 ? 0.0 : static_cast<double>(s.nodes) / static_cast<double>(s.moves);
    };
    add("nodes_per_move", per_move(old_stats), per_move(new_stats), false,
        per_move(old_stats) * (suite.max_resource_ratio - 1.0));
    add("peak_nodes", static_cast<double>(old_stats.peak_nodes), static_cast<double>(new_stats.peak_nodes), false,
        static_cast<double>(old_stats.peak_nodes) * (suite.max_resource_ratio - 1.0));

    const auto compare = [&](const std::string& name, const MoveChooser& opponent, const std::vector<Line>& openings) {
        PlayStats unused{};
        const double before =
            score(play_match(game, old_player, opponent, openings, suite.seed, suite.max_plies, unused));
        const double after =
            score(play_match(game, new_player, opponent, openings, suite.seed, suite.max_plies, unused));
        add(name, before, after, true, suite.max_family_regression);
    };
    for (const auto& opponent : suite.others) {
        compare("family_" + opponent.family, opponent.chooser, suite.openings);
    }
    if (!suite.unknown_openings.empty()) {
        compare("unknown_positions", old_player, suite.unknown_openings);
    }

    const best::GateEvaluation gate = best::evaluate_champion_gate(input);
    if (!gate.decision) {
        throw std::invalid_argument(gate.issues.empty() ? "invalid gate input" : gate.issues.front().message);
    }
    evaluation.decision = *gate.decision;
    return evaluation;
}

/* {"責務": {"apply_candidate": "候補値を探索設定へ反映する"}} */
SearchConfig apply_candidate(const SearchConfig& base, const tuning::CandidateConfig& candidate) {
    SearchConfig c = base;
    for (const auto& entry : candidate.values) {
        const std::string& name = entry.name;
        const double v = entry.value;
        if (!std::isfinite(v) || v < 0.0 || v > 1e9) {
            throw std::invalid_argument("tuning value out of range: " + name);
        }
        const auto whole = static_cast<std::uint32_t>(std::llround(v));
        if (name == "exploration") {
            c.exploration = v;
        } else if (name == "simulations") {
            c.simulations = whole;
        } else if (name == "expansion_threshold") {
            c.expansion_threshold = whole;
        } else if (name == "value_mix") {
            c.value_mix = v;
        } else if (name == "resign_threshold") {
            c.resign_threshold = v;
        } else if (name == "sample_plies") {
            c.sample_plies = whole;
        } else if (name.rfind("weight_", 0) == 0) {
            c.weights[static_cast<std::size_t>(parse_tree_source(name.substr(7)))] = v;
        } else {
            throw std::invalid_argument("unknown tuning parameter: " + name);
        }
    }
    validate_search_config(c);
    return c;
}

/* {"責務": {"autotune": "探索設定チューニングフェーズを行う"}} */
TreeTrainingBaseModel autotune(const TreeGame& game, const TreeTrainingBaseModel& base,
                               const tuning::TuningStrategy& optimizer, const std::string& optimizer_name,
                               TuningState& state, std::size_t count, const std::vector<Line>& openings,
                               const SearchHooks& hooks) {
    tuning::validate_space(state.space);
    state.optimizer = optimizer_name;
    state.trials.clear();
    const MoveChooser reference = tree_player(game, base, hooks);
    std::vector<tuning::ObjectiveResult> results;
    for (const auto& candidate : optimizer.generate(state.space, count, state.seed)) {
        TreeTrainingBaseModel trial = base;
        trial.config = apply_candidate(base.config, candidate);
        PlayStats unused{};
        const double objective = score(play_match(game, tree_player(game, trial, hooks), reference, openings,
                                                  state.seed, base.config.max_plies, unused));
        state.trials.push_back({candidate, objective});
        results.push_back({candidate.index, objective});
    }
    TreeTrainingBaseModel best_model = base;
    if (const auto index = tuning::select_best(results)) {
        for (const auto& trial : state.trials) {
            if (trial.candidate.index == *index) {
                best_model.config = apply_candidate(base.config, trial.candidate);
            }
        }
    }
    return best_model;
}

/* {"責務": {"evaluation_to_json": "判定を evaluation.json にする"}} */
std::string evaluation_to_json(const Evaluation& evaluation) {
    const auto& t = evaluation.versus_champion;
    return "{\"dataset_id\":\"" + evaluation.dataset_id + "\",\"wins\":" + std::to_string(t.wins) +
           ",\"losses\":" + std::to_string(t.losses) + ",\"draws\":" + std::to_string(t.draws) +
           ",\"elo_lower_bound\":" + number(elo_lower_bound(t)) +
           ",\"gate\":" + best::serialize_champion_gate_decision(evaluation.decision) + "}";
}

/* {"責務": {"write_package": "候補パッケージを書く"}} */
void write_package(const std::filesystem::path& directory, const NegaiPackage& package) {
    if (std::filesystem::exists(directory)) {
        throw std::invalid_argument("package directory already exists");
    }
    static_cast<void>(json::parse(package.evaluation_json));
    const std::string contents[] = {serialize_pure_tree(package.model.tree),
                                    source_stats_to_json(package.model.ledger),
                                    search_config_to_json(package.model.config),
                                    tuning_to_json(package.tuning),
                                    training::serialize_training_recipe(package.recipe),
                                    package.evaluation_json};
    model_registry::ModelManifest probe{kNegaiModelId, package.model_version, "tree", "negai_package"};
    probe.artifact_sha256 = std::string(64, '0');
    probe.source_kind = "bundled";
    probe.source_reference = "package";
    probe.license = "unspecified";
    probe.runtime_id = "kadoka.tree";
    model_registry::validate_manifest(probe);

    const std::filesystem::path staging = directory.string() + ".tmp";
    std::filesystem::remove_all(staging);
    std::filesystem::create_directories(staging);
    std::string metadata = "{\"format\":\"kadoka.negai.package\",\"version\":1,\"model_id\":\"" +
                           std::string(kNegaiModelId) + "\",\"model_version\":\"" + package.model_version +
                           "\",\"display_name\":\"願いの大樹\",\"seed\":" + std::to_string(package.model.seed) +
                           ",\"games_played\":" + std::to_string(package.model.games_played) + ",\"files\":{";
    for (std::size_t i = 0; i < std::size(kFiles); ++i) {
        write_file(staging / kFiles[i], contents[i]);
        metadata +=
            (i == 0 ? "\"" : ",\"") + std::string(kFiles[i]) + "\":\"" + dataset::sha256_hex(contents[i]) + "\"";
    }
    write_file(staging / "metadata.json", metadata + "}}");
    std::filesystem::rename(staging, directory);
}

/* {"責務": {"load_package": "hashを照合して読み込む"}} */
NegaiPackage load_package(const std::filesystem::path& directory) {
    const json::Node metadata = json::parse(read_file(directory / "metadata.json"));
    const json::Node* files = metadata.find("files");
    if (text_field(metadata, "format") != "kadoka.negai.package" || text_field(metadata, "version") != "1" ||
        text_field(metadata, "model_id") != kNegaiModelId || files == nullptr) {
        throw std::invalid_argument("unsupported package");
    }
    std::vector<std::string> contents;
    for (const char* name : kFiles) {
        contents.push_back(read_file(directory / name));
        if (dataset::sha256_hex(contents.back()) != text_field(*files, name)) {
            throw std::invalid_argument(std::string("package file was modified: ") + name);
        }
    }
    NegaiPackage package{};
    package.model_version = text_field(metadata, "model_version");
    package.model.seed = std::stoull(text_field(metadata, "seed"));
    package.model.games_played = std::stoull(text_field(metadata, "games_played"));
    package.model.tree = deserialize_pure_tree(contents[0]);
    package.model.ledger = source_stats_from_json(contents[1]);
    package.model.config = search_config_from_json(contents[2]);
    package.tuning = tuning_from_json(contents[3]);
    package.recipe = training::deserialize_training_recipe(contents[4]);
    package.evaluation_json = contents[5];
    return package;
}

/* {"責務": {"promote_package": "promote の候補だけを Champion の場所へ移す"}} */
bool promote_package(const std::filesystem::path& candidate, const std::filesystem::path& champion,
                     const best::GateDecision& decision) {
    if (decision.decision != best::GateDecisionKind::promote) {
        return false;
    }
    static_cast<void>(load_package(candidate));
    std::filesystem::path previous;
    if (std::filesystem::exists(champion)) {
        for (std::size_t n = 1; previous.empty() || std::filesystem::exists(previous); ++n) {
            previous = champion.string() + ".prev-" + std::to_string(n);
        }
        std::filesystem::rename(champion, previous);
    }
    try {
        std::filesystem::rename(candidate, champion);
    } catch (...) {
        if (!previous.empty()) {
            std::filesystem::rename(previous, champion);
        }
        throw;
    }
    return true;
}

/* {"責務": {"register_package": "Model Registry へ登録する"}} */
model_registry::ModelManifest register_package(model_registry::LocalModelRegistry& registry,
                                               const std::filesystem::path& directory, const std::string& license,
                                               const std::string& source_kind) {
    const NegaiPackage package = load_package(directory);
    model_registry::ModelManifest manifest{kNegaiModelId, package.model_version, "tree", "negai_package"};
    manifest.artifact_sha256 = dataset::sha256_hex(read_file(directory / "metadata.json"));
    manifest.source_kind = source_kind;
    manifest.source_reference = directory.string();
    manifest.license = license;
    manifest.runtime_id = "kadoka.tree";
    registry.add(manifest);
    return manifest;
}

} /* namespace kadoka::shogi::tree */
