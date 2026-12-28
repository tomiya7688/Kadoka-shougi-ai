// {
//   責務: [Genome の評価関数と Engine、相手 suite、固定計算量の対局、世代運用を実装する],
//   依存: [kadoka/pure_ga/match.hpp]
// }

#include "kadoka/pure_ga/match.hpp"

#include "kadoka/alpha_beta/evaluation_terms.hpp"
#include "kadoka/attack.hpp"
#include "kadoka/best/manifest.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::pure_ga {
namespace {

// 検証用の開始局面は学習と別の seed 領域にする（held-out）
constexpr std::uint64_t kValidationDomain = 0x76616c6964ULL;

// {
//   責務: [mix_seed: 基準 seed と番号から別の seed を決定的に作る（SplitMix64）]
// }
std::uint64_t mix_seed(std::uint64_t base, std::uint64_t index) {
    std::uint64_t v = base + 0x9E3779B97F4A7C15ULL * (index + 1);
    v = (v ^ (v >> 30)) * 0xBF58476D1CE4E5B9ULL;
    v = (v ^ (v >> 27)) * 0x94D049BB133111EBULL;
    return v ^ (v >> 31);
}

// {
//   責務: [SearchEngine: 評価関数を所有し αβ 探索で指す Engine]
// }
class SearchEngine final : public shogi::Engine {
  public:
    // {
    //   責務: [SearchEngine: 評価関数と表示名を受け取る]
    // }
    SearchEngine(std::unique_ptr<alpha_beta::Evaluator> evaluator, std::string name)
        : evaluator_(std::move(evaluator)), name_(std::move(name)) {}

    // {
    //   責務: [name: 表示名を返す]
    // }
    [[nodiscard]] std::string name() const override {
        return name_;
    }

    // {
    //   責務: [search: 上限内の最善手を返し、無ければ合法手の先頭を返す]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override {
        alpha_beta::SearchOptions options;
        options.max_depth = static_cast<int>(limits.depth_limit.value_or(2));
        options.node_limit = static_cast<std::int64_t>(limits.node_limit.value_or(2000));
        const auto found = alpha_beta::AlphaBetaSearch(*evaluator_).search(position, options);
        shogi::SearchResult result;
        if (found.best_move.has_value()) {
            result.best_move = *found.best_move;
        } else if (const auto legal = shogi::generate_legal_moves(position); !legal.empty()) {
            result.best_move = legal.front();
        }
        result.score_cp = found.score;
        result.nodes = found.nodes;
        result.depth = static_cast<unsigned>(std::max(found.depth_reached, 0));
        return result;
    }

  private:
    std::unique_ptr<alpha_beta::Evaluator> evaluator_;
    std::string name_;
};

// {
//   責務: [RandomEngine: seed つきで合法手を一様に選ぶ相手。avoid なら直後に取り返される手を避ける]
// }
class RandomEngine final : public shogi::Engine {
  public:
    // {
    //   責務: [RandomEngine: seed と回避の有無を受け取る]
    // }
    RandomEngine(std::uint64_t seed, bool avoid) : rng_(seed), avoid_(avoid) {}

    // {
    //   責務: [name: 表示名を返す]
    // }
    [[nodiscard]] std::string name() const override {
        return avoid_ ? "random_avoid" : "random";
    }

    // {
    //   責務: [search: 合法手を無作為に選ぶ],
    //   処理: [1: avoid なら移動先に相手の利きが無い手へ絞る（全て危険なら絞らない） 2: 一様に選ぶ]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position, const shogi::SearchLimits&) override {
        std::vector<shogi::Move> moves = shogi::generate_legal_moves(position);
        if (avoid_) {
            std::vector<shogi::Move> safe;
            for (const shogi::Move& move : moves) {
                if (!shogi::is_square_attacked(position.after_move(move), move.to,
                                               shogi::opposite(position.side_to_move()))) {
                    safe.push_back(move);
                }
            }
            if (!safe.empty()) {
                moves = std::move(safe);
            }
        }
        shogi::SearchResult result;
        if (!moves.empty()) {
            result.best_move = moves[static_cast<std::size_t>(rng_() % moves.size())];
        }
        return result;
    }

  private:
    std::mt19937_64 rng_;
    bool avoid_;
};

// {
//   責務: [ProbeEngine: 個体側の例外と探索ノード数を記録する包み]
// }
class ProbeEngine final : public shogi::Engine {
  public:
    // {
    //   責務: [ProbeEngine: 内側の Engine を受け取る]
    // }
    explicit ProbeEngine(shogi::Engine& inner) : inner_(inner) {}

    // {
    //   責務: [name: 内側の名前を返す]
    // }
    [[nodiscard]] std::string name() const override {
        return inner_.name();
    }

    // {
    //   責務: [search: 内側を呼び、ノード数を足す。例外は記録して再送出する]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override {
        try {
            shogi::SearchResult result = inner_.search(position, limits);
            nodes += result.nodes;
            return result;
        } catch (...) {
            crashed = true;
            throw;
        }
    }

    std::uint64_t nodes = 0;
    bool crashed = false;

  private:
    shogi::Engine& inner_;
};

// {
//   責務: [opening: seed から合法な開始局面を作る（手が無くなる手は選ばず止める）]
// }
shogi::Position opening(std::uint64_t seed, unsigned plies) {
    std::mt19937_64 rng(seed);
    shogi::Position position = shogi::Position::startpos();
    for (unsigned i = 0; i < plies; ++i) {
        const auto moves = shogi::generate_legal_moves(position);
        if (moves.empty()) {
            break;
        }
        shogi::Position next = position.after_move(moves[static_cast<std::size_t>(rng() % moves.size())]);
        if (shogi::generate_legal_moves(next).empty()) {
            break;
        }
        position = std::move(next);
    }
    return position;
}

// {
//   責務: [genome_factory: 遺伝子型から固定 Engine を作る関数を返す]
// }
std::function<std::unique_ptr<shogi::Engine>()> genome_factory(const GenomeSchema& schema, const Genome& genome) {
    return [decoded = decode(schema, genome)]() {
        return make_engine(std::make_unique<GenomeEvaluator>(decoded), "pure_ga_eval_weights_v1");
    };
}

// {
//   責務: [manifest_of: 学習相手と検証 suite の識別子・rating を空白なしの文字列にする]
// }
std::string manifest_of(const std::vector<OpponentSpec>& training, const std::vector<OpponentSpec>& validation) {
    std::ostringstream os;
    for (const auto* pool : {&training, &validation}) {
        for (const OpponentSpec& o : *pool) {
            os << o.id << ':' << o.rating << ',';
        }
        os << ';';
    }
    return os.str();
}

// {
//   責務: [config_hash_of: 再開時に変わってはいけない設定と schema の hash を作る]
// }
std::string config_hash_of(const GenomeSchema& schema, const TrainerConfig& c) {
    std::ostringstream os;
    os.precision(17);
    os << schema.version;
    for (const GeneSpec& g : schema.genes) {
        os << ' ' << g.name << ' ' << g.min_value << ' ' << g.max_value;
    }
    const GaConfig& a = c.ga;
    os << ' ' << a.population_size << ' ' << a.elite_count << ' ' << a.tournament_size << ' ' << a.crossover_rate << ' '
       << static_cast<int>(a.crossover) << ' ' << a.blend_alpha << ' ' << a.mutation_rate << ' '
       << a.mutation_sigma_ratio << ' ' << a.seed << ' ' << static_cast<int>(a.selection) << ' '
       << a.max_parent_kinship;
    os << ' ' << c.budget.depth << ' ' << c.budget.node_limit << ' ' << c.budget.max_plies << ' '
       << c.budget.opening_plies << ' ' << c.budget.seed_pairs;
    os << ' ' << c.weights.base_rating << ' ' << c.weights.uncertainty_z << ' ' << c.weights.illegal_penalty << ' '
       << c.weights.crash_penalty << ' ' << c.weights.cost_per_mega_node;
    os << ' ' << c.criteria.min_score << ' ' << c.criteria.margin << ' ' << c.criteria.min_head_to_head << ' '
       << c.opponents_per_generation << ' ' << c.past_champions;
    return stable_hash(os.str());
}

} // namespace

// {
//   責務: [GenomeEvaluator: 表現型を保存する]
// }
GenomeEvaluator::GenomeEvaluator(DecodedConfig config) : config_(std::move(config)) {}

// {
//   責務: [evaluate: 遺伝子 g の倍率を 1 + g/2（0〜2倍）として各項目を足す],
//   処理: [1: 駒種ごとの価値に倍率を掛ける（成駒は元の駒の遺伝子） 2: 持ち駒・成駒・玉安全・機動力・利き・好戦性を足す
//     3: 駒得時の単純化、浮き駒（risk が高いほど軽視）、手番の点を足す]
// }
int GenomeEvaluator::evaluate(const shogi::Position& position) const {
    // 添字は PieceType の順。値は MaterialEvaluator と同じ基準
    static constexpr int kValue[] = {0, 100, 300, 400, 500, 600, 800, 1000, 0, 600, 600, 600, 600, 1000, 1200};
    static constexpr int kBase[] = {-1, 0, 1, 2, 3, 4, 5, 6, -1, 0, 1, 2, 3, 5, 6};
    static const char* const kGene[] = {"material_pawn", "material_lance",  "material_knight", "material_silver",
                                        "material_gold", "material_bishop", "material_rook"};
    const auto gene = [this](const char* name) {
        const auto it = config_.weights.find(name);
        return it == config_.weights.end() ? 0.0 : it->second;
    };
    const auto scale = [&gene](const char* name) { return 1.0 + gene(name) / 2.0; };
    const shogi::Color side = position.side_to_move();
    double material = 0.0;
    double hand = 0.0;
    int promoted = 0;
    int invaded = 0;
    int pieces = 0;
    int control = 0;
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const shogi::Square square{file, rank};
            control += shogi::is_square_attacked(position, square, side) ? 1 : 0;
            control -= shogi::is_square_attacked(position, square, shogi::opposite(side)) ? 1 : 0;
            const shogi::Piece& piece = position.at(square);
            const auto type = static_cast<std::size_t>(piece.type);
            if (piece.empty() || kBase[type] < 0) {
                continue;
            }
            const int sign = piece.color == side ? 1 : -1;
            ++pieces;
            material += sign * kValue[type] * scale(kGene[kBase[type]]);
            promoted += piece.type > shogi::PieceType::King ? sign : 0;
            const bool in_enemy_camp = piece.color == shogi::Color::Black ? rank <= 3 : rank >= 7;
            invaded += in_enemy_camp ? sign : 0;
        }
    }
    for (int type = 1; type <= 7; ++type) {
        const auto piece = static_cast<shogi::PieceType>(type);
        const int count = position.hand_count(side, piece) - position.hand_count(shogi::opposite(side), piece);
        const double value = count * kValue[type] * scale(kGene[type - 1]);
        material += value;
        hand += value;
        pieces += position.hand_count(side, piece) + position.hand_count(shogi::opposite(side), piece);
    }
    double score = material;
    score += hand * gene("hand_piece_weight") / 4.0;
    score += promoted * 50.0 * scale("promotion_weight");
    score += alpha_beta::KingSafetyTerm().evaluate(position) * scale("king_safety_weight");
    if (scale("mobility_weight") > 0.0) {
        score += alpha_beta::MobilityTerm().evaluate(position) * scale("mobility_weight");
    }
    score += control * 2.0 * scale("control_weight");
    score += invaded * 20.0 * scale("aggression");
    const int lead = material > 0.0 ? 1 : (material < 0.0 ? -1 : 0);
    score += lead * (40 - pieces) * 5.0 * gene("simplification");
    score += alpha_beta::HangingPieceTerm().evaluate(position) * 0.25 * (1.0 - gene("risk") / 2.0);
    score += 10.0 * gene("tempo");
    return static_cast<int>(std::lround(score));
}

// {
//   責務: [make_engine: 評価関数を固定した Engine を作る]
// }
std::unique_ptr<shogi::Engine> make_engine(std::unique_ptr<alpha_beta::Evaluator> evaluator, std::string name) {
    return std::make_unique<SearchEngine>(std::move(evaluator), std::move(name));
}

// {
//   責務: [training_opponents: 学習用の相手を返す]
// }
std::vector<OpponentSpec> training_opponents() {
    return {{"random", 800.0, // 仮の値 #393
             [](std::uint64_t seed) { return std::make_unique<RandomEngine>(seed, false); }},
            {"random_avoid", 1000.0, // 仮の値 #393
             [](std::uint64_t seed) { return std::make_unique<RandomEngine>(seed, true); }},
            {"material", 1500.0, // 仮の値 #393
             [](std::uint64_t) { return make_engine(std::make_unique<alpha_beta::MaterialEvaluator>(), "material"); }}};
}

// {
//   責務: [validation_opponents: 固定の検証 suite を返す]
// }
std::vector<OpponentSpec> validation_opponents() {
    return {
        {"king_safety", 1550.0, // 仮の値 #393
         [](std::uint64_t) { return make_engine(std::make_unique<alpha_beta::KingSafetyEvaluator>(), "king_safety"); }},
        {"material_heldout", 1500.0, // 仮の値 #393
         [](std::uint64_t) {
             return make_engine(std::make_unique<alpha_beta::MaterialEvaluator>(), "material_heldout");
         }}};
}

// {
//   責務: [sample_opponents: 世代でずらして選ぶ]
// }
std::vector<OpponentSpec> sample_opponents(const std::vector<OpponentSpec>& pool, std::size_t count,
                                           std::uint32_t generation) {
    std::vector<OpponentSpec> chosen;
    for (std::size_t i = 0; i < std::min(count, pool.size()); ++i) {
        chosen.push_back(pool[(generation + i) % pool.size()]);
    }
    return chosen;
}

// {
//   責務: [play_suite: 先後ペアで対局して相手ごとに集計する],
//   処理: [1: ペアごとの開始局面を作る 2: 先後を入れ替えて対局する
//     3: 個体の例外は負けと crash、続行不能な側は負け、最大手数は引き分けにする]
// }
std::vector<MatchTally> play_suite(const std::function<std::unique_ptr<shogi::Engine>()>& candidate,
                                   const std::vector<OpponentSpec>& opponents, const EvalBudget& budget,
                                   std::uint64_t seed) {
    shogi::runtime::MatchLimits limits;
    shogi::SearchLimits search;
    search.depth_limit = budget.depth;
    search.node_limit = budget.node_limit;
    limits.black_search = search;
    limits.white_search = search;
    limits.max_plies = budget.max_plies;
    std::vector<MatchTally> tallies;
    for (std::size_t o = 0; o < opponents.size(); ++o) {
        MatchTally tally;
        tally.opponent_id = opponents[o].id;
        tally.opponent_rating = opponents[o].rating;
        for (std::uint32_t pair = 0; pair < budget.seed_pairs; ++pair) {
            const std::uint64_t match_seed = mix_seed(mix_seed(seed, o), pair);
            const shogi::Position start = opening(match_seed, budget.opening_plies);
            for (const shogi::Color color : {shogi::Color::Black, shogi::Color::White}) {
                const auto own = candidate();
                const auto other = opponents[o].make(mix_seed(match_seed, 1));
                ProbeEngine probe(*own);
                const bool black = color == shogi::Color::Black;
                shogi::runtime::MatchResult match;
                try {
                    match = shogi::runtime::run_headless_match(black ? static_cast<shogi::Engine&>(probe) : *other,
                                                               black ? *other : static_cast<shogi::Engine&>(probe),
                                                               start, limits);
                } catch (...) {
                    if (!probe.crashed) {
                        throw;
                    }
                }
                tally.nodes += probe.nodes;
                tally.illegal_outputs += black ? match.black_illegal_outputs : match.white_illegal_outputs;
                if (probe.crashed) {
                    ++tally.crashes;
                    ++tally.losses;
                } else if (match.outcome.winner.has_value()) {
                    ++(*match.outcome.winner == color ? tally.wins : tally.losses);
                } else if (match.stopped_side.has_value()) {
                    ++(*match.stopped_side == color ? tally.losses : tally.wins);
                } else {
                    ++tally.draws;
                }
            }
        }
        tallies.push_back(std::move(tally));
    }
    return tallies;
}

// {
//   責務: [start_run: 進化の状態を作る]
// }
EvolutionRun start_run(const GenomeSchema& schema, const TrainerConfig& config,
                       const std::vector<OpponentSpec>& training, const std::vector<OpponentSpec>& validation) {
    if (training.empty() || validation.empty() || config.opponents_per_generation == 0 ||
        config.budget.seed_pairs == 0) {
        throw std::invalid_argument("相手 suite・相手数・ペア数は1以上が必要です");
    }
    EvolutionRun run;
    run.ga = initialize(schema, config.ga);
    run.opponent_manifest = manifest_of(training, validation);
    run.config_hash = config_hash_of(schema, config);
    return run;
}

// {
//   責務: [train_generation: 評価・記録・昇格・世代交代を行う]
// }
void train_generation(EvolutionRun& run, const GenomeSchema& schema, const TrainerConfig& config,
                      const std::vector<OpponentSpec>& training, const std::vector<OpponentSpec>& validation) {
    if (run.config_hash != config_hash_of(schema, config) ||
        run.opponent_manifest != manifest_of(training, validation)) {
        throw std::runtime_error("設定か相手一覧がチェックポイントと一致しません");
    }
    GaState& ga = run.ga;
    std::vector<OpponentSpec> opponents = sample_opponents(training, config.opponents_per_generation, ga.generation);
    // 現行を含む直近の Champion を相手に加える
    for (std::size_t i = 0; i < std::min(config.past_champions, run.champions.size()); ++i) {
        const std::uint64_t id = run.champions[run.champions.size() - 1 - i].id;
        const auto factory = genome_factory(schema, ga.archive.at(static_cast<std::size_t>(id)).genome);
        opponents.push_back({"champion_" + std::to_string(id), config.weights.base_rating,
                             [factory](std::uint64_t) { return factory(); }});
    }
    // 同じ世代の全個体は同じ開始局面を使う
    const std::uint64_t seed = mix_seed(config.ga.seed, ga.generation);
    assign_fitness(ga, [&](const Genome& genome) {
        return aggregate_fitness(play_suite(genome_factory(schema, genome), opponents, config.budget, seed),
                                 config.weights)
            .fitness;
    });

    GenerationRecord record;
    record.generation = ga.generation;
    record.worst = record.best = *ga.archive.at(static_cast<std::size_t>(ga.population.front())).fitness;
    record.best_id = ga.population.front();
    for (const std::uint64_t id : ga.population) {
        const Individual& x = ga.archive.at(static_cast<std::size_t>(id));
        const double fitness = *x.fitness;
        record.mean += fitness / ga.population.size();
        record.worst = std::min(record.worst, fitness);
        if (fitness > record.best) {
            record.best = fitness;
            record.best_id = id;
        }
        if (x.lineage.generation == ga.generation && x.lineage.parent_a && !x.lineage.mutations.empty()) {
            const double parents = std::max(*ga.archive.at(static_cast<std::size_t>(*x.lineage.parent_a)).fitness,
                                            *ga.archive.at(static_cast<std::size_t>(*x.lineage.parent_b)).fitness);
            if (fitness - parents > run.mutation_gain) {
                run.mutation_gain = fitness - parents;
                run.mutation_id = id;
            }
        }
    }
    const DiversityMetrics spread = diversity(ga, schema);
    const GenealogyMetrics family = genealogy(ga);
    record.mean_distance = spread.mean_pairwise_distance;
    record.gene_variance = spread.per_gene_variance;
    record.bin_occupancy = allele_bin_occupancy(ga, schema);
    record.surviving_founders = family.surviving_founders;
    record.mean_kinship = family.mean_kinship;
    record.collapsed = spread.mean_pairwise_distance < kCollapseDistance;
    for (const OpponentSpec& o : opponents) {
        record.opponents += o.id + ",";
    }

    // 昇格判定。検証の開始局面は世代に依存しない
    const std::uint64_t heldout = mix_seed(config.ga.seed, kValidationDomain);
    const auto validate = [&](std::uint64_t id) {
        const auto factory = genome_factory(schema, ga.archive.at(static_cast<std::size_t>(id)).genome);
        return aggregate_fitness(play_suite(factory, validation, config.budget, heldout), config.weights);
    };
    if (!run.champions.empty() && run.champions.back().id == record.best_id) {
        record.decision = "unchanged_champion";
    } else {
        std::optional<FitnessSummary> champion;
        double head_to_head = 0.0;
        if (!run.champions.empty()) {
            champion = validate(run.champions.back().id);
            const auto rival =
                genome_factory(schema, ga.archive.at(static_cast<std::size_t>(run.champions.back().id)).genome);
            const std::vector<OpponentSpec> duel = {
                {"champion", config.weights.base_rating, [rival](std::uint64_t) { return rival(); }}};
            const auto factory = genome_factory(schema, ga.archive.at(static_cast<std::size_t>(record.best_id)).genome);
            head_to_head =
                aggregate_fitness(play_suite(factory, duel, config.budget, mix_seed(heldout, 1)), config.weights).score;
        }
        record.decision = decide_promotion(validate(record.best_id), champion, head_to_head, config.criteria);
        if (record.decision == "promoted") {
            run.champions.push_back({record.best_id, ga.generation});
        }
    }
    run.records.push_back(std::move(record));
    step(ga, schema);
}

// {
//   責務: [make_champion_participant: Champion の参加者情報を作る]
// }
best::Participant make_champion_participant(const Genome& genome, const GenomeSchema& schema,
                                            const EvalBudget& budget) {
    std::map<std::string, std::string> search{{"depth", std::to_string(budget.depth)},
                                              {"node_limit", std::to_string(budget.node_limit)}};
    for (const auto& [name, value] : decode(schema, genome).weights) {
        std::ostringstream os;
        os.precision(17);
        os << value;
        search[name] = os.str();
    }
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = "genetic-algorithm";
    participant.layer = best::LayerType::full;
    participant.model_id = "pure_ga_eval_weights";
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash(search);
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "frozen_champion"}});
    participant.time_control_config_hash = best::compute_config_hash({{"max_plies", std::to_string(budget.max_plies)}});
    participant.id = best::participant_id(participant);
    return participant;
}

} // namespace kadoka::pure_ga
