#include "kadoka/linear_eval/learning.hpp"

#include "kadoka/best/manifest.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/training/checkpoint_store.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>

namespace kadoka::linear_eval {
namespace {

using shogi::Move;
using shogi::Position;

/* {
  "責務": ["kMateValue: 詰み値の基準。通常の評価の範囲より十分大きくし、手数を引いて使う"]
} */
constexpr double kMateValue = 1.0e9;

/* {
  "責務": ["Line: negamax の値と PV と葉"],
  "フィールド": ["value: 手番側の値", "pv: 手順", "leaf: 末端局面", "mate: 詰み値か"]
} */
struct Line {
    double value = 0.0;
    std::vector<Move> pv;
    Position leaf;
    bool mate = false;
};

/* {
  "責務": ["SearchState: 1手の探索で共有する状態"],
  "フィールド": ["model: 重み", "options: 条件", "nodes: ノード数", "aborted: 予算切れ"]
} */
struct SearchState {
    const LinearModel& model;
    const PvSearchOptions& options;
    std::uint64_t nodes = 0;
    bool aborted = false;
};

/* {
  "責務": ["negamax: 末端で取る手だけの静止探索を行う αβ 探索"],
  "処理": ["1: ノード予算を確認する 2: 合法手が無ければ詰み値 3: 深さ0以下は静的評価を下限にして取る手だけ読む 4: 子を読み PV を更新する"],
  "引数": ["position: 局面", "depth: 残り深さ（0以下は静止探索）", "alpha: 下限", "beta: 上限", "ply: 根からの手数", "state: 状態"],
  "戻り値": ["値と PV"]
} */
Line negamax(const Position& position, const int depth, double alpha, const double beta, const int ply,
             SearchState& state) {
    Line best{alpha, {}, position, false};
    if (state.nodes >= state.options.node_limit) {
        state.aborted = true;
        return best;
    }
    ++state.nodes;
    auto moves = shogi::generate_legal_moves(position);
    if (moves.empty())
        return Line{-kMateValue + ply, {}, position, true};
    if (depth <= 0) {
        const double stand = state.model.evaluate(position);
        if (-depth >= state.options.quiescence_depth || stand >= beta)
            return Line{stand, {}, position, false};
        if (stand > alpha)
            best = Line{stand, {}, position, false};
        std::erase_if(moves, [&](const Move& move) { return position.at(move.to).empty(); });
        if (moves.empty())
            return Line{stand, {}, position, false};
    }
    // 取る手を先に読む。
    std::stable_partition(moves.begin(), moves.end(), [&](const Move& move) { return !position.at(move.to).empty(); });
    for (const Move& move : moves) {
        Line child = negamax(position.after_move(move), depth - 1, -beta, -std::max(alpha, best.value), ply + 1, state);
        if (state.aborted)
            return best;
        if (-child.value > best.value) {
            best.value = -child.value;
            best.mate = child.mate;
            best.leaf = child.leaf;
            best.pv.assign(1, move);
            best.pv.insert(best.pv.end(), child.pv.begin(), child.pv.end());
            if (best.value >= beta)
                break;
        }
    }
    return best;
}

/* {
  "責務": ["stable_hash: seed と対局IDと手番号から抽選の種を作る（実装に依存しない FNV-1a）"],
  "引数": ["seed: 全体の種", "text: 対局ID", "ply: 手番号"],
  "戻り値": ["種"]
} */
std::uint64_t stable_hash(const std::uint64_t seed, const std::string& text, const std::size_t ply) {
    std::uint64_t hash = 1469598103934665603ULL ^ seed;
    for (const char c : text)
        hash = (hash ^ static_cast<std::uint8_t>(c)) * 1099511628211ULL;
    return (hash ^ ply) * 1099511628211ULL;
}

/* {
  "責務": ["position_key: 手数を除いた SFEN を返す"],
  "引数": ["position: 局面"],
  "戻り値": ["キー"]
} */
std::string position_key(const Position& position) {
    const std::string sfen = position.to_sfen();
    return sfen.substr(0, sfen.rfind(' '));
}

/* {
  "責務": ["make_candidate: 探索結果を根の手番側の視点の葉特徴にする"],
  "引数": ["model: 重み", "root: 根の局面", "move: 手", "result: 探索結果"],
  "戻り値": ["候補"]
} */
Candidate make_candidate(const LinearModel& model, const Position& root, const Move& move, const PvResult& result) {
    Candidate candidate{shogi::move_to_usi(move), extract_features(result.leaf, model.groups()), result.value};
    if (root.side_to_move() == shogi::Color::White) {
        for (auto& entry : candidate.features)
            entry.second = -entry.second;
    }
    return candidate;
}

/* {
  "責務": ["teacher_rank: 教師手の順位（同点は教師より上とみなす）"],
  "引数": ["model: 重み", "sample: 比較データ"],
  "戻り値": ["1が最良の順位"]
} */
std::size_t teacher_rank(const LinearModel& model, const TrainingSample& sample) {
    const double teacher = model.value_of(sample.teacher.features);
    std::size_t rank = 1;
    for (const Candidate& alternative : sample.alternatives) {
        if (model.value_of(alternative.features) >= teacher)
            ++rank;
    }
    return rank;
}

/* {
  "責務": ["to_indexed: キー特徴を索引特徴にする（未登録キーは登録する）"],
  "引数": ["model: 辞書", "features: キー特徴"],
  "戻り値": ["索引特徴"]
} */
SparseFeatures to_indexed(LinearModel& model, const KeyedFeatures& features) {
    SparseFeatures result;
    result.reserve(features.size());
    for (const auto& [key, value] : features)
        result.push_back({model.index_of(key), value});
    return result;
}

} /* namespace */

PvResult search_move_pv(const LinearModel& model, const Position& root, const Move& move,
                        const PvSearchOptions& options) {
    if (options.depth < 1)
        throw std::invalid_argument("探索の深さは1以上である必要があります");
    SearchState state{model, options};
    const double infinity = 2.0 * kMateValue;
    const Line line = negamax(root.after_move(move), options.depth - 1, -infinity, infinity, 1, state);
    PvResult result;
    result.value = -line.value;
    result.pv.push_back(move);
    result.pv.insert(result.pv.end(), line.pv.begin(), line.pv.end());
    result.leaf = line.leaf;
    result.nodes = state.nodes;
    result.complete = !state.aborted;
    result.mate = line.mate;
    return result;
}

TeacherGame parse_usi_position_line(const std::string_view game_id, const std::string_view line,
                                    const TeacherSource& source) {
    if (game_id.empty() || source.recipe.empty() || source.origin.empty() || source.license.empty() ||
        !(source.confidence > 0.0 && source.confidence <= 1.0))
        throw std::invalid_argument("対局ID・recipe・出典・利用条件・信頼度(0より大きく1以下)が必要です");
    std::istringstream input{std::string(line)};
    std::string word;
    TeacherGame game{std::string(game_id), source, {}, {}};
    if (!(input >> word) || word != "position" || !(input >> word))
        throw std::invalid_argument("position 行ではありません");
    if (word == "startpos") {
        game.start_sfen = Position::startpos().to_sfen();
    } else if (word == "sfen") {
        for (int i = 0; i < 4; ++i) {
            if (!(input >> word))
                throw std::invalid_argument("SFEN の項目が足りません");
            game.start_sfen += (i == 0 ? "" : " ") + word;
        }
    } else {
        throw std::invalid_argument("startpos か sfen が必要です");
    }
    if (input >> word) {
        if (word != "moves")
            throw std::invalid_argument("moves が必要です");
        while (input >> word)
            game.moves.push_back(word);
    }
    return game;
}

ExtractionResult extract_samples(const LinearModel& model, const std::vector<TeacherGame>& games,
                                 const ExtractionOptions& options, const std::uint64_t generation) {
    ExtractionResult result;
    const std::string version = "gen" + std::to_string(generation) + "-d" + std::to_string(options.search.depth) +
                                "-q" + std::to_string(options.search.quiescence_depth) + "-n" +
                                std::to_string(options.search.node_limit);
    for (const TeacherGame& game : games) {
        Position position = Position::from_sfen(game.start_sfen);
        const std::size_t plies = std::min(game.moves.size(), options.max_plies);
        for (std::size_t ply = 0; ply < plies; ++ply) {
            const auto teacher = shogi::move_from_usi(position, game.moves[ply]);
            if (!teacher) {
                result.exclusions.push_back({game.game_id, ply, "illegal_teacher"});
                break;
            }
            const auto legal = shogi::generate_legal_moves(position);
            const std::string teacher_usi = shogi::move_to_usi(*teacher);
            // 深さ1の値で代替手を並べ、上位（hard）と残りからの無作為抽出を選ぶ。
            std::vector<std::pair<double, Move>> scored;
            for (const Move& move : legal) {
                if (shogi::move_to_usi(move) != teacher_usi)
                    scored.emplace_back(-model.evaluate(position.after_move(move)), move);
            }
            std::stable_sort(scored.begin(), scored.end(),
                             [](const auto& a, const auto& b) { return a.first > b.first; });
            const std::size_t hard = std::min(options.hard_alternatives, scored.size());
            std::mt19937_64 rng(stable_hash(options.seed, game.game_id, ply));
            const std::size_t end = std::min(hard + options.random_alternatives, scored.size());
            for (std::size_t i = hard; i < end; ++i)
                std::swap(scored[i], scored[i + rng() % (scored.size() - i)]);
            scored.erase(scored.begin() + static_cast<std::ptrdiff_t>(end), scored.end());

            const PvResult teacher_result = search_move_pv(model, position, *teacher, options.search);
            if (!teacher_result.complete || teacher_result.mate) {
                result.exclusions.push_back(
                    {game.game_id, ply, teacher_result.mate ? "teacher_mate" : "teacher_incomplete"});
            } else {
                TrainingSample sample;
                sample.game_id = game.game_id;
                sample.position_key = position_key(position);
                sample.teacher = make_candidate(model, position, *teacher, teacher_result);
                sample.search_version = version;
                sample.legal_moves = legal.size();
                for (const auto& [score, move] : scored) {
                    const PvResult found = search_move_pv(model, position, move, options.search);
                    if (found.complete && !found.mate)
                        sample.alternatives.push_back(make_candidate(model, position, move, found));
                }
                if (sample.alternatives.empty()) {
                    result.exclusions.push_back({game.game_id, ply, "no_alternative"});
                } else {
                    sample.weight = game.source.confidence * static_cast<double>(sample.alternatives.size()) /
                                    static_cast<double>(scored.size());
                    result.samples.push_back(std::move(sample));
                }
            }
            position = position.after_move(*teacher);
        }
    }
    return result;
}

SampleMetrics evaluate_samples(const LinearModel& model, const std::vector<TrainingSample>& samples, const double tau) {
    SampleMetrics metrics;
    double weight_sum = 0.0;
    for (const TrainingSample& sample : samples) {
        const double teacher = model.value_of(sample.teacher.features);
        double loss = 0.0;
        for (const Candidate& alternative : sample.alternatives)
            loss += pairwise_softplus_loss(teacher, model.value_of(alternative.features), tau);
        metrics.loss += sample.weight * loss / static_cast<double>(sample.alternatives.size());
        weight_sum += sample.weight;
        const std::size_t rank = teacher_rank(model, sample);
        metrics.top1_rate += rank == 1 ? 1.0 : 0.0;
        metrics.mean_rank += static_cast<double>(rank);
    }
    metrics.samples = samples.size();
    if (!samples.empty()) {
        metrics.loss /= weight_sum;
        metrics.top1_rate /= static_cast<double>(samples.size());
        metrics.mean_rank /= static_cast<double>(samples.size());
    }
    return metrics;
}

std::size_t train_fixed_pv(LinearModel& model, const std::vector<TrainingSample>& samples,
                           const TrainOptions& options) {
    if (!(options.learning_rate > 0.0) || !(options.trust_radius > 0.0))
        throw std::invalid_argument("学習率と trust_radius は正である必要があります");
    if (samples.empty())
        return 0;
    std::vector<std::pair<SparseFeatures, std::vector<SparseFeatures>>> indexed;
    double weight_sum = 0.0;
    for (const TrainingSample& sample : samples) {
        indexed.emplace_back(to_indexed(model, sample.teacher.features), std::vector<SparseFeatures>{});
        for (const Candidate& alternative : sample.alternatives)
            indexed.back().second.push_back(to_indexed(model, alternative.features));
        weight_sum += sample.weight;
    }
    const std::vector<double> start = model.weights();
    std::vector<double> scratch(start.size(), 0.0);
    for (std::size_t epoch = 0; epoch < options.epochs; ++epoch) {
        const LinearEvaluator evaluator(model.weights());
        std::vector<double> gradient(start.size(), 0.0);
        for (std::size_t i = 0; i < samples.size(); ++i) {
            const auto& [teacher, alternatives] = indexed[i];
            const double scale = samples[i].weight / weight_sum / static_cast<double>(alternatives.size());
            for (const SparseFeatures& alternative : alternatives) {
                accumulate_pairwise_gradient(evaluator, teacher, alternative, options.tau, scratch);
                // 触れた索引だけを移して scratch を0へ戻す。
                for (const SparseFeatures* features : {&teacher, &alternative}) {
                    for (const SparseFeatureEntry& entry : *features) {
                        gradient[entry.index] += scale * scratch[entry.index];
                        scratch[entry.index] = 0.0;
                    }
                }
            }
        }
        add_l2_regularization(evaluator, options.lambda, gradient);
        std::vector<double> weights = model.weights();
        for (std::size_t i = 0; i < weights.size(); ++i)
            weights[i] = std::clamp(weights[i] - options.learning_rate * gradient[i], start[i] - options.trust_radius,
                                    start[i] + options.trust_radius);
        model.assign_weights(weights);
    }
    return options.epochs;
}

DataSplit split_games(const std::vector<TeacherGame>& games, const std::uint64_t seed,
                      const dataset::SplitRatios& ratios) {
    std::vector<dataset::SplitRecord> records;
    records.reserve(games.size());
    for (const TeacherGame& game : games)
        records.push_back({game.game_id, game.game_id});
    std::map<std::string, dataset::SplitName> names;
    for (const auto& assignment : dataset::split_by_game(records, seed, ratios).assignments)
        names.emplace(assignment.game_id, assignment.split);
    DataSplit split;
    for (const TeacherGame& game : games) {
        const dataset::SplitName name = names.at(game.game_id);
        (name == dataset::SplitName::training     ? split.training
         : name == dataset::SplitName::validation ? split.validation
                                                  : split.holdout)
            .push_back(game);
    }
    return split;
}

std::vector<TrainingSample> remove_seen_positions(std::vector<TrainingSample> samples,
                                                  const std::vector<TrainingSample>& seen) {
    std::set<std::string> keys;
    for (const TrainingSample& sample : seen)
        keys.insert(sample.position_key);
    std::erase_if(samples, [&keys](const TrainingSample& sample) { return keys.contains(sample.position_key); });
    return samples;
}

std::string training_config_hash(const LinearModel& model, const RunnerOptions& options) {
    // {
    //   責務: [text: 実数を丸めずに文字列化する]
    //   引数: [value: 実数]
    //   戻り値: [17桁の文字列]
    // }
    const auto text = [](const double value) {
        std::ostringstream out;
        out.precision(17);
        out << value;
        return out.str();
    };
    const FeatureGroups& groups = model.groups();
    const ExtractionOptions& e = options.extraction;
    return best::compute_config_hash(
        {{"feature_version", std::string(kFeatureVersion)},
         {"groups", std::to_string(groups.material) + std::to_string(groups.kp) + std::to_string(groups.kpp) +
                        std::to_string(groups.kkp)},
         {"search", std::to_string(e.search.depth) + "," + std::to_string(e.search.quiescence_depth) + "," +
                        std::to_string(e.search.node_limit)},
         {"candidates", std::to_string(e.hard_alternatives) + "," + std::to_string(e.random_alternatives) + "," +
                            std::to_string(e.seed) + "," + std::to_string(e.max_plies)},
         {"train", std::to_string(options.train.epochs) + "," + text(options.train.learning_rate) + "," +
                       text(options.train.tau) + "," + text(options.train.lambda) + "," +
                       text(options.train.trust_radius)}});
}

std::vector<GenerationReport> run_training(LinearModel& model, const DataSplit& split, const RunnerOptions& options,
                                           const std::uint64_t start_generation) {
    const std::string hash = training_config_hash(model, options);
    std::vector<GenerationReport> reports;
    std::map<std::string, std::size_t> previous_ranks;
    for (std::uint64_t generation = start_generation; generation < options.generations; ++generation) {
        const ExtractionResult training = extract_samples(model, split.training, options.extraction, generation);
        const ExtractionResult validation = extract_samples(model, split.validation, options.extraction, generation);
        GenerationReport report;
        report.generation = generation + 1;
        report.excluded = training.exclusions.size() + validation.exclusions.size();
        report.training_before = evaluate_samples(model, training.samples, options.train.tau);
        for (const TrainingSample& sample : training.samples) {
            const std::size_t rank = teacher_rank(model, sample);
            const auto it = previous_ranks.find(sample.position_key);
            if (it != previous_ranks.end() && it->second != rank)
                ++report.rank_flips;
            previous_ranks.insert_or_assign(sample.position_key, rank);
        }
        train_fixed_pv(model, training.samples, options.train);
        report.training_after = evaluate_samples(model, training.samples, options.train.tau);
        report.validation =
            evaluate_samples(model, remove_seen_positions(validation.samples, training.samples), options.train.tau);
        if (!options.checkpoint_dir.empty()) {
            training::CheckpointState state;
            state.epoch = report.generation * options.train.epochs;
            state.step = state.epoch;
            state.weights = model.serialize();
            state.training_config_hash = hash;
            state.dataset_version = options.dataset_version;
            state.metrics = {{"generation", static_cast<double>(report.generation)},
                             {"training_loss", report.training_after.loss},
                             {"validation_loss", report.validation.loss},
                             {"validation_top1", report.validation.top1_rate}};
            training::save_checkpoint(options.checkpoint_dir / ("gen-" + std::to_string(report.generation) + ".ckpt"),
                                      state);
        }
        reports.push_back(report);
    }
    return reports;
}

ResumeState resume_training_state(const std::filesystem::path& path, const RunnerOptions& options,
                                  const LinearModel& expected_groups) {
    const auto state =
        training::load_checkpoint(path, {training_config_hash(expected_groups, options), options.dataset_version});
    const auto it = state.metrics.find("generation");
    if (it == state.metrics.end())
        throw std::runtime_error("checkpoint に世代がありません");
    return {LinearModel::deserialize(state.weights), static_cast<std::uint64_t>(it->second)};
}

} /* namespace kadoka::linear_eval */
