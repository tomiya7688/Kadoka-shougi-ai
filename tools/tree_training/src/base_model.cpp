#include "kadoka/tree/base_model.hpp"

#include "kadoka/dataset/dataset_registry.hpp"
#include "kadoka/dataset/dataset_transformer.hpp"
#include "kadoka/json/json_document.hpp"
#include "kadoka/tree_strategy/tree_search_strategy.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <memory>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace kadoka::shogi::tree {
namespace {

namespace json = kadoka::shogi::json;
namespace strategy = kadoka::tree_strategy;

/* {"責務": {"quote": "JSON文字列として引用する"}, "引数": {"value": "文字列"}, "戻り値": ["引用済み文字列"]} */
std::string quote(std::string_view value) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out = "\"";
    for (const char c : value) {
        const auto u = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (u < 0x20) {
            out += "\\u00";
            out += kHex[u >> 4];
            out += kHex[u & 15];
        } else {
            out += c;
        }
    }
    return out + "\"";
}

/* {"責務": {"number": "往復可能な最短表記にする"}, "引数": {"value": "数値"}, "戻り値": ["文字列"]} */
std::string number(double value) {
    char buffer[64];
    const auto done = std::to_chars(buffer, buffer + sizeof(buffer), value);
    return std::string(buffer, done.ptr);
}

/* {"責務": {"field": "必須の項目を型を確かめて返す"}, "引数": {"node": "object", "key": "項目名", "kind": "型"}, "戻り値": ["項目"], "エラー": ["欠落・型違いは std::invalid_argument"]} */
const json::Node& field(const json::Node& node, std::string_view key, json::Kind kind) {
    const json::Node* found = node.find(key);
    if (found == nullptr || found->kind != kind) {
        throw std::invalid_argument("missing or mistyped field: " + std::string(key));
    }
    return *found;
}

/* {"責務": {"to_double": "数値の節を倍精度にする"}, "引数": {"node": "数値の節"}, "戻り値": ["値"], "エラー": ["数値でなければ例外"]} */
double to_double(const json::Node& node) {
    if (node.kind != json::Kind::Number) {
        throw std::invalid_argument("expected a number");
    }
    return std::stod(node.text);
}

/* {"責務": {"to_unsigned": "数値の節を符号なし整数にする"}, "引数": {"node": "数値の節"}, "戻り値": ["値"], "エラー": ["整数でなければ例外"]} */
std::uint64_t to_unsigned(const json::Node& node) {
    std::uint64_t value = 0;
    const char* end = node.text.data() + node.text.size();
    const auto done = std::from_chars(node.text.data(), end, value);
    if (node.kind != json::Kind::Number || done.ec != std::errc{} || done.ptr != end) {
        throw std::invalid_argument("expected an unsigned integer");
    }
    return value;
}

/* {"責務": {"write_file": "ファイルを書く"}, "引数": {"path": "先", "data": "内容"}, "エラー": ["失敗は std::runtime_error"]} */
void write_file(const std::filesystem::path& path, const std::string& data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << data;
    out.flush();
    if (!out) {
        throw std::runtime_error("cannot write " + path.string());
    }
}

/* {"責務": {"read_file": "ファイル全体を読む"}, "引数": {"path": "元"}, "戻り値": ["内容"], "エラー": ["失敗は std::runtime_error"]} */
std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("cannot read " + path.string());
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

/* {"責務": {"mix_seed": "seed と通し番号から別の seed を作る（splitmix64）"}, "引数": {"seed": "元", "index": "番号"}, "戻り値": ["seed"]} */
std::uint64_t mix_seed(std::uint64_t seed, std::uint64_t index) {
    std::uint64_t z = seed + 0x9E3779B97F4A7C15ULL * (index + 1);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/* {"責務": {"node_id": "着手列から木の節IDを作る"}, "引数": {"line": "着手列", "length": "使う手数"}, "戻り値": ["ID"]} */
std::string node_id(const Line& line, std::size_t length) {
    std::string id = "r";
    for (std::size_t i = 0; i < length; ++i) {
        id += "/" + line[i];
    }
    return id;
}

/* {"責務": {"SearchNode": "探索中の節。統計は節の手番側の視点で子ごとに持つ"}} */
struct SearchNode {
    std::vector<std::string> moves{};
    std::vector<strategy::ChildStats> stats{};
    std::vector<std::unique_ptr<SearchNode>> children{};
    std::uint32_t visits{0};
    bool expanded{false};
};

/* {"責務": {"Searcher": "1回の探索の文脈を保持する"}} */
struct Searcher {
    const TreeGame& game;
    const PureTree& tree;
    const TrainingLedger& ledger;
    const SearchConfig& config;
    const SearchHooks& hooks;
    std::mt19937_64 rng;
    std::unordered_map<std::string, const PureTreeEdge*> edges{};
    std::unordered_map<std::string, const PureTreeNode*> nodes{};
    std::size_t created{0};

    /* {"責務": {"view": "節・辺の重み付き view を返す"}, "引数": {"key": "二乗和の鍵", "table": "出所別統計"}, "戻り値": ["view"]} */
    WeightedStats view(const std::string& key, const SourceStatsTable& table) const {
        const auto found = ledger.value_square_sums.find(key);
        return weighted_view(table, found == ledger.value_square_sums.end() ? nullptr : &found->second, config.weights);
    }

    /* {"責務": {"expand": "合法手を seed 順に並べ、蓄積した辺の統計を初期値にする"}, "引数": {"node": "節", "line": "着手列"}} */
    void expand(SearchNode& node, const Line& line) {
        node.expanded = true;
        node.moves = game.legal_moves(line);
        std::shuffle(node.moves.begin(), node.moves.end(), rng);
        node.stats.resize(node.moves.size());
        node.children.resize(node.moves.size());
        const std::string id = node_id(line, line.size());
        for (std::size_t i = 0; i < node.moves.size(); ++i) {
            auto& child = node.stats[i];
            child.prior = hooks.prior ? hooks.prior(line, node.moves[i]) : 1.0 / static_cast<double>(node.moves.size());
            const auto edge = edges.find(id + "/" + node.moves[i]);
            if (edge != edges.end()) {
                const WeightedStats known = view("edge:" + edge->second->id, edge->second->source_stats);
                child.visits = static_cast<std::uint32_t>(std::min(std::llround(known.visits), 1000000LL));
                child.value_sum = known.mean_value * child.visits;
            }
        }
    }

    /* {"責務": {"leaf_value": "葉の手番側の価値を、評価 hook と木の実測値の混合で返す"}, "引数": {"line": "着手列"}, "戻り値": ["価値"], "エラー": ["範囲外の評価値は例外"]} */
    double leaf_value(const Line& line) const {
        double empirical = 0.0;
        const auto found = nodes.find(node_id(line, line.size()));
        if (found != nodes.end()) {
            empirical = -view("node:" + found->second->id, found->second->source_stats).mean_value;
        }
        if (!hooks.evaluate) {
            return empirical;
        }
        const double learned = hooks.evaluate(line);
        if (!std::isfinite(learned) || learned < -1.0 || learned > 1.0) {
            throw std::invalid_argument("evaluator value must be finite and in [-1, 1]");
        }
        return config.value_mix * learned + (1.0 - config.value_mix) * empirical;
    }

    /* {"責務": {"simulate": "1回のシミュレーションを行い、節の手番側の価値を返す"}, "引数": {"node": "節", "line": "着手列（復元して返る）", "choose": "選択戦略", "root": "根か"}, "戻り値": ["価値"]} */
    double simulate(SearchNode& node, Line& line, const strategy::TreeSearchStrategy& choose, bool root) {
        ++node.visits;
        if (!root) {
            if (const auto result = game.outcome(line)) {
                return *result;
            }
            if (line.size() >= config.max_plies) {
                return 0.0;
            }
        }
        if (!node.expanded) {
            if (!root && node.visits < config.expansion_threshold) {
                return leaf_value(line);
            }
            expand(node, line);
            if (!root) {
                return leaf_value(line);
            }
        }
        const auto selected = choose.select_child(node.stats);
        if (!selected) {
            return leaf_value(line);
        }
        const std::size_t index = *selected;
        if (!node.children[index]) {
            node.children[index] = std::make_unique<SearchNode>();
            ++created;
        }
        line.push_back(node.moves[index]);
        const double value = -simulate(*node.children[index], line, choose, false);
        line.pop_back();
        strategy::backup(node.stats[index], value);
        return value;
    }
};

} /* namespace */

/* {"責務": {"weighted_view": "出所別統計を重みで合成する"}} */
WeightedStats weighted_view(const SourceStatsTable& table, const std::array<double, kTreeSourceCount>* square_sums,
                            const SourceWeights& weights) {
    WeightedStats out{};
    double value_sum = 0.0;
    double square_sum = 0.0;
    for (std::size_t i = 0; i < kTreeSourceCount; ++i) {
        const double w = weights[i];
        if (!std::isfinite(w) || w < 0.0) {
            throw std::invalid_argument("source weight must be finite and non-negative");
        }
        const auto& s = table[i];
        out.visits += w * static_cast<double>(s.visits);
        out.wins += w * static_cast<double>(s.wins);
        out.losses += w * static_cast<double>(s.losses);
        out.draws += w * static_cast<double>(s.visits - s.wins - s.losses);
        value_sum += w * s.value_sum;
        if (square_sums != nullptr) {
            square_sum += w * (*square_sums)[i];
        }
    }
    if (out.visits > 0.0) {
        out.mean_value = std::clamp(value_sum / out.visits, -1.0, 1.0);
        if (square_sums != nullptr) {
            out.value_variance = std::max(0.0, square_sum / out.visits - out.mean_value * out.mean_value);
        }
    }
    return out;
}

/* {"責務": {"validate_search_config": "設定の範囲を検査する"}} */
void validate_search_config(const SearchConfig& c) {
    const auto finite_non_negative = [](double v) { return std::isfinite(v) && v >= 0.0; };
    if ((c.strategy != "uct" && c.strategy != "puct") || !finite_non_negative(c.exploration) || c.simulations == 0 ||
        c.expansion_threshold == 0 || !finite_non_negative(c.value_mix) || c.value_mix > 1.0 ||
        !finite_non_negative(c.resign_threshold) || c.max_plies == 0 ||
        !std::all_of(c.weights.begin(), c.weights.end(), finite_non_negative)) {
        throw std::invalid_argument("invalid search config");
    }
}

/* {"責務": {"search_config_to_json": "設定を決定的なJSONにする"}} */
std::string search_config_to_json(const SearchConfig& c) {
    std::string out = "{\"strategy\":" + quote(c.strategy) + ",\"exploration\":" + number(c.exploration) +
                      ",\"simulations\":" + std::to_string(c.simulations) +
                      ",\"expansion_threshold\":" + std::to_string(c.expansion_threshold) +
                      ",\"value_mix\":" + number(c.value_mix) + ",\"resign_threshold\":" + number(c.resign_threshold) +
                      ",\"max_plies\":" + std::to_string(c.max_plies) +
                      ",\"sample_plies\":" + std::to_string(c.sample_plies) + ",\"source_weights\":{";
    for (std::size_t i = 0; i < kTreeSourceCount; ++i) {
        out += (i == 0 ? "" : ",") + quote(tree_source_name(static_cast<TreeSource>(i))) + ":" + number(c.weights[i]);
    }
    return out + "}}";
}

/* {"責務": {"search_config_from_json": "JSONから設定を復元する"}} */
SearchConfig search_config_from_json(std::string_view text) {
    const json::Node root = json::parse(text);
    const auto real = [&root](std::string_view key) { return to_double(field(root, key, json::Kind::Number)); };
    const auto whole = [&root](std::string_view key) {
        return static_cast<std::uint32_t>(to_unsigned(field(root, key, json::Kind::Number)));
    };
    SearchConfig c{};
    c.strategy = field(root, "strategy", json::Kind::String).text;
    c.exploration = real("exploration");
    c.simulations = whole("simulations");
    c.expansion_threshold = whole("expansion_threshold");
    c.value_mix = real("value_mix");
    c.resign_threshold = real("resign_threshold");
    c.max_plies = whole("max_plies");
    c.sample_plies = whole("sample_plies");
    const json::Node& weights = field(root, "source_weights", json::Kind::Object);
    for (std::size_t i = 0; i < kTreeSourceCount; ++i) {
        c.weights[i] = to_double(field(weights, tree_source_name(static_cast<TreeSource>(i)), json::Kind::Number));
    }
    validate_search_config(c);
    return c;
}

/* {"責務": {"search_config_hash": "設定JSONのSHA-256を返す"}} */
std::string search_config_hash(const SearchConfig& config) {
    return dataset::sha256_hex(search_config_to_json(config));
}

/* {"責務": {"search_tree": "蓄積した木を初期値にして探索する"}} */
SearchLog search_tree(const TreeGame& game, const PureTree& tree, const TrainingLedger& ledger, const Line& line,
                      const SearchConfig& config, const SearchHooks& hooks, std::uint64_t seed) {
    validate_search_config(config);
    SearchLog log{};
    log.line = line;
    log.seed = seed;
    log.config_hash = search_config_hash(config);
    if (game.outcome(line)) {
        log.stop_reason = "terminal";
        log.root_value = *game.outcome(line);
        return log;
    }

    Searcher searcher{game, tree, ledger, config, hooks, std::mt19937_64(seed)};
    for (const auto& edge : tree.edges()) {
        searcher.edges.emplace(edge.child_node_id, &edge);
    }
    for (const auto& node : tree.nodes()) {
        searcher.nodes.emplace(node.id, &node);
    }
    std::unique_ptr<strategy::TreeSearchStrategy> choose;
    if (config.strategy == "puct") {
        choose = std::make_unique<strategy::PuctStrategy>(config.exploration);
    } else {
        choose = std::make_unique<strategy::UctStrategy>(config.exploration);
    }

    SearchNode root;
    Line work = line;
    searcher.expand(root, work);
    if (root.moves.empty()) {
        log.stop_reason = "no_legal_moves";
        return log;
    }
    log.stop_reason = "budget";
    for (std::uint32_t i = 0; i < config.simulations; ++i) {
        if (hooks.cancel && hooks.cancel()) {
            log.stop_reason = "cancelled";
            break;
        }
        searcher.simulate(root, work, *choose, true);
    }

    std::uint64_t total = 0;
    std::size_t best = 0;
    double value_sum = 0.0;
    for (std::size_t i = 0; i < root.moves.size(); ++i) {
        const auto& s = root.stats[i];
        log.distribution.push_back({root.moves[i], s.visits, s.mean_value()});
        total += s.visits;
        value_sum += s.value_sum;
        if (s.visits > root.stats[best].visits) {
            best = i;
        }
    }
    log.move = root.moves[best];
    if (total > 0) {
        log.confidence = static_cast<double>(root.stats[best].visits) / static_cast<double>(total);
        log.root_value = value_sum / static_cast<double>(total);
    }
    log.nodes = searcher.created + 1;
    return log;
}

/* {"責務": {"TreeTrainingBaseModel::ingest": "対局を木へ加える"}} */
std::size_t TreeTrainingBaseModel::ingest(const TreeGame& game, const std::vector<GameRecord>& records) {
    PureTree grown = tree;
    std::set<std::string> known_nodes;
    for (const auto& node : grown.nodes()) {
        known_nodes.insert(node.id);
    }
    const auto ensure_node = [&](const Line& prefix) {
        const std::string id = node_id(prefix, prefix.size());
        if (known_nodes.insert(id).second) {
            PureTreeNode node{};
            node.id = id;
            node.position_identity = game.position_key(prefix);
            node.path_identity = id;
            grown.add_node(node);
            return true;
        }
        return false;
    };
    std::vector<TrainingGame> games;
    for (const auto& record : records) {
        if (record.first_player_result < -1 || record.first_player_result > 1) {
            throw std::invalid_argument("game result must be -1, 0 or 1");
        }
        if (ensure_node({})) {
            grown.set_root("r");
        }
        TrainingGame converted{record.game_id, record.dataset_id, record.source, {}};
        Line prefix;
        for (const auto& move : record.moves) {
            const auto legal = game.legal_moves(prefix);
            if (std::find(legal.begin(), legal.end(), move) == legal.end()) {
                throw std::invalid_argument("illegal move in game record: " + move);
            }
            const std::string parent = node_id(prefix, prefix.size());
            const int value = prefix.size() % 2 == 0 ? record.first_player_result : -record.first_player_result;
            prefix.push_back(move);
            const std::string id = node_id(prefix, prefix.size());
            if (ensure_node(prefix)) {
                PureTreeEdge edge{};
                edge.id = id;
                edge.parent_node_id = parent;
                edge.child_node_id = id;
                edge.move_usi = move;
                grown.add_edge(edge);
            }
            const TreeOutcome outcome = value > 0   ? TreeOutcome::win
                                        : value < 0 ? TreeOutcome::loss
                                                    : TreeOutcome::draw;
            converted.steps.push_back({id, outcome, static_cast<double>(value)});
        }
        games.push_back(std::move(converted));
    }
    TrainingApplyResult applied = apply_training_games(grown, ledger, games);
    tree = std::move(applied.tree);
    ledger = std::move(applied.ledger);
    return applied.applied_games;
}

/* {"責務": {"TreeTrainingBaseModel::self_play": "自己対局を行い木へ加える"}} */
std::vector<GameRecord> TreeTrainingBaseModel::self_play(const TreeGame& game, std::size_t count,
                                                         const std::string& dataset_id, const SearchHooks& hooks,
                                                         std::vector<SearchLog>* logs) {
    validate_search_config(config);
    std::vector<GameRecord> records;
    for (std::size_t n = 0; n < count; ++n) {
        const std::uint64_t game_seed = mix_seed(seed, games_played);
        std::mt19937_64 rng(game_seed);
        GameRecord record{};
        record.game_id = "self-" + std::to_string(seed) + "-" + std::to_string(games_played);
        record.dataset_id = dataset_id;
        std::vector<SearchLog> game_logs;
        int result = 0;
        bool cancelled = false;
        while (record.moves.size() < config.max_plies) {
            const int sign = record.moves.size() % 2 == 0 ? 1 : -1;
            if (const auto done = game.outcome(record.moves)) {
                result = sign * *done;
                break;
            }
            SearchLog log =
                search_tree(game, tree, ledger, record.moves, config, hooks, mix_seed(game_seed, record.moves.size()));
            game_logs.push_back(log);
            if (log.stop_reason == "cancelled") {
                cancelled = true;
                break;
            }
            if (log.move.empty()) {
                result = -sign;
                break;
            }
            if (config.resign_threshold < 1.0 && log.root_value < -config.resign_threshold) {
                result = -sign;
                break;
            }
            std::string move = log.move;
            if (record.moves.size() < config.sample_plies) {
                std::uint64_t total = 0;
                for (const auto& entry : log.distribution) {
                    total += entry.visits;
                }
                std::uint64_t pick = total == 0 ? 0 : rng() % total;
                for (const auto& entry : log.distribution) {
                    if (pick < entry.visits) {
                        move = entry.move;
                        break;
                    }
                    pick -= entry.visits;
                }
            }
            record.moves.push_back(move);
        }
        if (cancelled) {
            break;
        }
        // 最後の手で終局した場合に、手数上限より終局結果を優先する
        if (const auto done = game.outcome(record.moves)) {
            result = (record.moves.size() % 2 == 0 ? 1 : -1) * *done;
        }
        record.first_player_result = result;
        if (!record.moves.empty()) {
            ingest(game, {record});
        }
        ++games_played;
        if (logs != nullptr) {
            logs->insert(logs->end(), game_logs.begin(), game_logs.end());
        }
        records.push_back(std::move(record));
    }
    return records;
}

/* {"責務": {"source_stats_to_json": "source_stats.dat を直列化する"}} */
std::string source_stats_to_json(const TrainingLedger& ledger) {
    std::string out = "{\"format\":\"kadoka.tree.source_stats\",\"version\":1,\"applied\":[";
    const char* separator = "";
    for (const auto& [game_id, dataset_id] : ledger.applied_keys) {
        out += separator + std::string("[") + quote(game_id) + "," + quote(dataset_id) + "]";
        separator = ",";
    }
    out += "],\"square_sums\":{";
    separator = "";
    for (const auto& [key, sums] : ledger.value_square_sums) {
        out += separator + quote(key) + ":[";
        for (std::size_t i = 0; i < sums.size(); ++i) {
            out += (i == 0 ? "" : ",") + number(sums[i]);
        }
        out += "]";
        separator = ",";
    }
    return out + "}}";
}

/* {"責務": {"source_stats_from_json": "source_stats.dat を復元する"}} */
TrainingLedger source_stats_from_json(std::string_view text) {
    const json::Node root = json::parse(text);
    if (field(root, "format", json::Kind::String).text != "kadoka.tree.source_stats" ||
        to_unsigned(field(root, "version", json::Kind::Number)) != 1) {
        throw std::invalid_argument("unsupported source stats format");
    }
    TrainingLedger ledger{};
    for (const auto& pair : field(root, "applied", json::Kind::Array).values) {
        if (pair.values.size() != 2 || !ledger.applied_keys.emplace(pair.values[0].text, pair.values[1].text).second) {
            throw std::invalid_argument("invalid or duplicate applied key");
        }
    }
    const json::Node& sums = field(root, "square_sums", json::Kind::Object);
    for (std::size_t i = 0; i < sums.keys.size(); ++i) {
        if (sums.values[i].values.size() != kTreeSourceCount) {
            throw std::invalid_argument("invalid square sum entry");
        }
        auto& entry = ledger.value_square_sums[sums.keys[i]];
        for (std::size_t s = 0; s < kTreeSourceCount; ++s) {
            entry[s] = to_double(sums.values[i].values[s]);
        }
    }
    return ledger;
}

/* {"責務": {"save_checkpoint": "一時ディレクトリへ書いて置き換える"}} */
void save_checkpoint(const std::filesystem::path& directory, const TreeTrainingBaseModel& model) {
    const std::filesystem::path staging = directory.string() + ".tmp";
    const std::filesystem::path previous = directory.string() + ".old";
    std::filesystem::remove_all(staging);
    std::filesystem::create_directories(staging);
    write_file(staging / "tree.dat", serialize_pure_tree(model.tree));
    write_file(staging / "source_stats.dat", source_stats_to_json(model.ledger));
    write_file(staging / "search_config.json", search_config_to_json(model.config));
    write_file(staging / "state.json", "{\"seed\":" + std::to_string(model.seed) +
                                           ",\"games_played\":" + std::to_string(model.games_played) + "}");
    std::filesystem::remove_all(previous);
    if (std::filesystem::exists(directory)) {
        std::filesystem::rename(directory, previous);
    }
    std::filesystem::rename(staging, directory);
    std::filesystem::remove_all(previous);
}

/* {"責務": {"load_checkpoint": "状態を復元する"}} */
TreeTrainingBaseModel load_checkpoint(const std::filesystem::path& directory) {
    TreeTrainingBaseModel model{};
    model.tree = deserialize_pure_tree(read_file(directory / "tree.dat"));
    model.ledger = source_stats_from_json(read_file(directory / "source_stats.dat"));
    model.config = search_config_from_json(read_file(directory / "search_config.json"));
    const json::Node state = json::parse(read_file(directory / "state.json"));
    model.seed = to_unsigned(field(state, "seed", json::Kind::Number));
    model.games_played = to_unsigned(field(state, "games_played", json::Kind::Number));
    return model;
}

/* {"責務": {"export_search_logs": "探索ログを書いて Dataset Registry へ登録する"}} */
bool export_search_logs(const std::vector<SearchLog>& logs, const SearchConfig& config, const DatasetExport& target,
                        const std::filesystem::path& registry_directory) {
    dataset::DatasetMetadata metadata{};
    metadata.dataset_id = target.dataset_id;
    metadata.source_type = "self_play";
    metadata.generator_model_id = "kadoka.shogi.tree_training_base";
    metadata.generator_model_version = "1";
    metadata.search_config_hash = search_config_hash(config);
    metadata.training_config_hash = metadata.search_config_hash;
    metadata.created_at = target.created_at;
    metadata.license = target.license;
    metadata.role = target.evaluation_only ? dataset::DatasetRole::benchmark : dataset::DatasetRole::training;
    dataset::validate_metadata(metadata);

    dataset::DatasetRegistry registry(registry_directory);
    if (registry.get(target.dataset_id)) {
        return false;
    }
    std::string data;
    for (const auto& log : logs) {
        data += "{\"line\":[";
        for (std::size_t i = 0; i < log.line.size(); ++i) {
            data += (i == 0 ? "" : ",") + quote(log.line[i]);
        }
        data += "],\"move\":" + quote(log.move) + ",\"stop_reason\":" + quote(log.stop_reason) +
                ",\"seed\":" + std::to_string(log.seed) + ",\"config_hash\":" + quote(log.config_hash) +
                ",\"root_value\":" + number(log.root_value) + ",\"confidence\":" + number(log.confidence) +
                ",\"distribution\":[";
        for (std::size_t i = 0; i < log.distribution.size(); ++i) {
            const auto& entry = log.distribution[i];
            data += (i == 0 ? "[" : ",[") + quote(entry.move) + "," + std::to_string(entry.visits) + "," +
                    number(entry.mean_value) + "]";
        }
        data += "]}\n";
    }
    std::filesystem::create_directories(target.directory);
    write_file(target.directory / (target.dataset_id + ".jsonl"), data);
    return registry.add(metadata);
}

} /* namespace kadoka::shogi::tree */
