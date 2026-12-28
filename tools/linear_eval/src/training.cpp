#include "kadoka/linear_eval/training.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::linear_eval {
namespace {

/* {
  "責務": ["split_tabs: 行をタブで分ける"],
  "引数": ["line: 行"],
  "戻り値": ["項目の列"]
} */
std::vector<std::string> split_tabs(const std::string& line) {
    std::vector<std::string> fields;
    std::stringstream stream(line);
    for (std::string field; std::getline(stream, field, '\t');) {
        fields.push_back(field);
    }
    return fields;
}

/* {
  "責務": ["parse_position_command: 'startpos moves ...' か 'sfen <4項目> moves ...' を局面列と指し手にする"],
  "引数": ["text: USI の position の内容", "game: 出力先"],
  "戻り値": ["なし"],
  "エラー": ["形式不正・不合法手は invalid_argument"]
} */
void parse_position_command(const std::string& text, TeacherGame& game) {
    std::istringstream stream(text);
    std::string token;
    stream >> token;
    if (token == "startpos") {
        game.positions.push_back(shogi::Position::startpos());
    } else if (token == "sfen") {
        std::string sfen;
        for (int i = 0; i < 4; ++i) {
            std::string part;
            if (!(stream >> part)) {
                throw std::invalid_argument("sfen の項目が足りません");
            }
            sfen += (i == 0 ? "" : " ") + part;
        }
        game.positions.push_back(shogi::Position::from_sfen(sfen));
    } else {
        throw std::invalid_argument("startpos か sfen が必要です");
    }
    if (!(stream >> token) || token != "moves") {
        throw std::invalid_argument("moves が必要です");
    }
    while (stream >> token) {
        const shogi::Position& current = game.positions.back();
        const std::optional<shogi::Move> move = shogi::move_from_usi(current, token);
        bool legal = false;
        if (move) {
            for (const shogi::Move& candidate : shogi::generate_legal_moves(current)) {
                legal = legal || shogi::move_to_usi(candidate) == token;
            }
        }
        if (!legal) {
            throw std::invalid_argument("不合法な指し手: " + token);
        }
        game.moves.push_back(*move);
        game.positions.push_back(current.after_move(*move));
    }
    if (game.moves.empty()) {
        throw std::invalid_argument("指し手がありません");
    }
}

/* {
  "責務": ["position_key: 手数を除いた局面の識別文字列を返す"],
  "引数": ["position: 局面"],
  "戻り値": ["盤・手番・持ち駒の文字列"]
} */
std::string position_key(const shogi::Position& position) {
    const std::string sfen = position.to_sfen();
    return sfen.substr(0, sfen.rfind(' '));
}

/* {
  "責務": ["teacher_is_top: 教師手がすべての代替手より高く評価されたかを返す"],
  "引数": ["weights: 重み", "sample: 標本"],
  "戻り値": ["全代替手より高ければ true"]
} */
bool teacher_is_top(const LinearEvaluator& weights, const TrainingSample& sample) {
    const double teacher = weights.evaluate(sample.teacher.features);
    return std::all_of(sample.alternatives.begin(), sample.alternatives.end(),
                       [&](const CandidateLeaf& leaf) { return teacher > weights.evaluate(leaf.features); });
}

/* {
  "責務": ["metrics_of: 標本の一致率と損失を求める"],
  "引数": ["weights: 重み", "samples: 標本", "tau: 温度"],
  "戻り値": ["指標"]
} */
DatasetMetrics metrics_of(const LinearEvaluator& weights, const std::vector<TrainingSample>& samples,
                          const double tau) {
    DatasetMetrics metrics;
    double weight_sum = 0.0;
    for (const TrainingSample& sample : samples) {
        if (sample.excluded != ExclusionReason::none) {
            ++metrics.excluded;
            continue;
        }
        ++metrics.samples;
        metrics.top1_agreement += teacher_is_top(weights, sample) ? 1.0 : 0.0;
        double loss = 0.0;
        for (const CandidateLeaf& leaf : sample.alternatives) {
            loss +=
                pairwise_softplus_loss(weights.evaluate(sample.teacher.features), weights.evaluate(leaf.features), tau);
        }
        metrics.mean_loss += sample.weight * loss / static_cast<double>(sample.alternatives.size());
        weight_sum += sample.weight;
    }
    if (metrics.samples > 0) {
        metrics.top1_agreement /= static_cast<double>(metrics.samples);
        metrics.mean_loss /= weight_sum;
    }
    return metrics;
}

} /* namespace */

TeacherLoad load_teacher_games(std::istream& input) {
    TeacherLoad load;
    std::set<std::string> ids;
    std::size_t number = 0;
    for (std::string line; std::getline(input, line);) {
        ++number;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty() || line.front() == '#') {
            continue;
        }
        try {
            const std::vector<std::string> fields = split_tabs(line);
            if (fields.size() != 6 || fields[0].empty() || fields[1].empty() || fields[2].empty()) {
                throw std::invalid_argument("項目は6個で、対局ID・出典・利用条件は必須です");
            }
            TeacherGame game{fields[0], fields[1], fields[2], fields[3], 0.0, {}, {}};
            std::size_t used = 0;
            game.confidence = std::stod(fields[4], &used);
            if (used != fields[4].size() || !(game.confidence >= 0.0 && game.confidence <= 1.0)) {
                throw std::invalid_argument("信頼度は0以上1以下です");
            }
            parse_position_command(fields[5], game);
            if (!ids.insert(game.game_id).second) {
                throw std::invalid_argument("対局IDが重複しています");
            }
            load.games.push_back(std::move(game));
        } catch (const std::exception& error) {
            load.errors.push_back("line " + std::to_string(number) + ": " + error.what());
        }
    }
    return load;
}

DataSplit split_positions(const std::vector<TeacherGame>& games, const std::uint64_t seed,
                          const dataset::SplitRatios& ratios) {
    std::vector<dataset::SplitRecord> records;
    std::map<std::string, std::size_t> index;
    for (std::size_t g = 0; g < games.size(); ++g) {
        records.push_back({games[g].game_id, games[g].game_id});
        index[games[g].game_id] = g;
    }
    const dataset::SplitResult result = dataset::split_by_game(records, seed, ratios);
    DataSplit split;
    std::set<std::string> seen;
    /* holdout、選抜、学習の順に局面を確保し、後の分割から重複を除く。 */
    const std::pair<dataset::SplitName, std::vector<DataSplit::Item>*> order[] = {
        {dataset::SplitName::test, &split.holdout},
        {dataset::SplitName::validation, &split.validation},
        {dataset::SplitName::training, &split.train}};
    for (const auto& [name, items] : order) {
        std::set<std::string> added;
        for (const dataset::SplitAssignment& assignment : result.assignments) {
            if (assignment.split != name) {
                continue;
            }
            const std::size_t g = index.at(assignment.game_id);
            for (std::size_t ply = 0; ply < games[g].moves.size(); ++ply) {
                const std::string key = position_key(games[g].positions[ply]);
                if (seen.count(key) != 0) {
                    ++split.duplicates_removed;
                    continue;
                }
                added.insert(key);
                items->push_back({g, ply});
            }
        }
        seen.insert(added.begin(), added.end());
    }
    return split;
}

LinearEvaluator material_weights(const FeatureSpec& spec) {
    /* 共通の MaterialEvaluator と同じ駒価値。順は歩香桂銀金角飛玉、と成香成桂成銀馬龍、持ち駒の歩から飛。 */
    const double values[kMaterialFeatureCount] = {100, 300,  400,  500, 600, 800, 1000, 0,   600, 600, 600,
                                                  600, 1000, 1200, 100, 300, 400, 500,  600, 800, 1000};
    std::vector<double> weights(feature_count(spec), 0.0);
    std::copy(std::begin(values), std::end(values), weights.begin());
    return LinearEvaluator(std::move(weights));
}

Trainer::Trainer(std::vector<TeacherGame> games, const TrainerConfig& config)
    : games_(std::move(games)), config_(config), split_(split_positions(games_, config.split_seed, config.ratios)),
      weights_(material_weights(config.spec)) {
    if (!(config.tau > 0.0) || !(config.learning_rate > 0.0) || !(config.l2 >= 0.0) ||
        !(config.max_update_norm > 0.0) || config.epochs < 1) {
        throw std::invalid_argument("学習の設定が不正です");
    }
    if (split_.train.empty()) {
        throw std::invalid_argument("学習局面がありません");
    }
}

std::vector<TrainingSample> Trainer::extract(const std::vector<DataSplit::Item>& items) const {
    std::vector<TrainingSample> samples;
    samples.reserve(items.size());
    for (const DataSplit::Item& item : items) {
        const TeacherGame& game = games_[item.game];
        TrainingSample sample;
        if (game.confidence <= 0.0) {
            sample.excluded = ExclusionReason::low_confidence;
        } else {
            sample = extract_sample(weights_, config_.spec,
                                    std::span<const shogi::Position>(game.positions.data(), item.ply + 1),
                                    game.moves[item.ply], config_.extraction);
        }
        sample.weight = game.confidence;
        sample.game_id = game.game_id;
        samples.push_back(std::move(sample));
    }
    return samples;
}

DatasetMetrics Trainer::evaluate_split(const std::vector<DataSplit::Item>& items) const {
    return metrics_of(weights_, extract(items), config_.tau);
}

GenerationReport Trainer::run_generation() {
    const std::vector<TrainingSample> fixed = extract(split_.train);
    std::vector<bool> before;
    std::map<std::uint32_t, std::size_t> hits;
    double weight_sum = 0.0;
    for (const TrainingSample& sample : fixed) {
        const bool usable = sample.excluded == ExclusionReason::none;
        before.push_back(usable && teacher_is_top(weights_, sample));
        if (!usable) {
            continue;
        }
        weight_sum += sample.weight;
        for (const SparseFeatureEntry& entry : sample.teacher.features) {
            ++hits[entry.index];
        }
    }
    GenerationReport report;
    for (int epoch = 0; epoch < config_.epochs && weight_sum > 0.0; ++epoch) {
        std::vector<double> gradient(weights_.feature_count(), 0.0);
        std::vector<double> pair(weights_.feature_count(), 0.0);
        for (const TrainingSample& sample : fixed) {
            if (sample.excluded != ExclusionReason::none) {
                continue;
            }
            const double scale = sample.weight / weight_sum / static_cast<double>(sample.alternatives.size());
            std::set<std::uint32_t> touched;
            for (const CandidateLeaf& leaf : sample.alternatives) {
                accumulate_pairwise_gradient(weights_, sample.teacher.features, leaf.features, config_.tau, pair);
                for (const SparseFeatureEntry& entry : leaf.features) {
                    touched.insert(entry.index);
                }
            }
            for (const SparseFeatureEntry& entry : sample.teacher.features) {
                touched.insert(entry.index);
            }
            for (const std::uint32_t index : touched) {
                gradient[index] += scale * pair[index];
                pair[index] = 0.0;
            }
        }
        double norm = 0.0;
        for (const auto& [index, count] : hits) {
            /* 出現の少ない特徴ほど強く0へ寄せる。駒価値は正則化しない。 */
            if (index >= kMaterialFeatureCount) {
                gradient[index] += config_.l2 * weights_.weights()[index] / std::sqrt(static_cast<double>(count));
            }
        }
        for (double& value : gradient) {
            value *= -config_.learning_rate;
            norm += value * value;
        }
        norm = std::sqrt(norm);
        if (norm > config_.max_update_norm) {
            for (double& value : gradient) {
                value *= config_.max_update_norm / norm;
            }
            norm = config_.max_update_norm;
        }
        weights_.add_to_weights(gradient);
        report.update_norm += norm;
    }
    ++generation_;
    const std::vector<TrainingSample> searched = extract(split_.train);
    std::size_t flips = 0;
    std::size_t compared = 0;
    for (std::size_t i = 0; i < searched.size(); ++i) {
        if (searched[i].excluded != ExclusionReason::none || fixed[i].excluded != ExclusionReason::none) {
            continue;
        }
        ++compared;
        flips += teacher_is_top(weights_, searched[i]) != before[i] ? 1U : 0U;
    }
    report.generation = generation_;
    report.train = metrics_of(weights_, searched, config_.tau);
    report.validation = evaluate_split(split_.validation);
    report.rank_flip_rate = compared == 0 ? 0.0 : static_cast<double>(flips) / static_cast<double>(compared);
    return report;
}

training::CheckpointCompatibility Trainer::compatibility() const {
    std::map<std::string, std::string> settings{
        {"features", feature_version(config_.spec)},
        {"depth", std::to_string(config_.extraction.depth)},
        {"node_limit", std::to_string(config_.extraction.node_limit)},
        {"max_alternatives", std::to_string(config_.extraction.max_alternatives)},
        {"tau", std::to_string(config_.tau)},
        {"learning_rate", std::to_string(config_.learning_rate)},
        {"l2", std::to_string(config_.l2)},
        {"max_update_norm", std::to_string(config_.max_update_norm)},
        {"epochs", std::to_string(config_.epochs)},
        {"split_seed", std::to_string(config_.split_seed)},
        {"ratios", std::to_string(config_.ratios.training) + "," + std::to_string(config_.ratios.validation)}};
    std::map<std::string, std::string> data;
    for (const TeacherGame& game : games_) {
        std::string text = game.source + "|" + std::to_string(game.confidence) + "|" + game.positions.front().to_sfen();
        for (const shogi::Move& move : game.moves) {
            text += " " + shogi::move_to_usi(move);
        }
        data[game.game_id] = text;
    }
    return {best::compute_config_hash(settings), best::compute_config_hash(data)};
}

void Trainer::save(const std::filesystem::path& path) const {
    const training::CheckpointCompatibility expected = compatibility();
    training::CheckpointState state;
    state.epoch = generation_;
    state.step = generation_ * static_cast<std::uint64_t>(config_.epochs);
    state.weights.resize(weights_.feature_count() * sizeof(double));
    std::memcpy(state.weights.data(), weights_.weights().data(), state.weights.size());
    state.training_config_hash = expected.training_config_hash;
    state.dataset_version = expected.dataset_version;
    training::save_checkpoint(path, state);
}

void Trainer::load(const std::filesystem::path& path) {
    const training::CheckpointState state = training::load_checkpoint(path, compatibility());
    if (state.weights.size() != weights_.feature_count() * sizeof(double)) {
        throw std::runtime_error("checkpoint の重みの個数が一致しません");
    }
    std::vector<double> weights(weights_.feature_count());
    std::memcpy(weights.data(), state.weights.data(), state.weights.size());
    weights_ = LinearEvaluator(std::move(weights));
    generation_ = state.epoch;
}

std::vector<AblationResult> run_ablation(const std::vector<TeacherGame>& games, const TrainerConfig& config,
                                         const int generations) {
    std::vector<AblationResult> results;
    for (const FeatureSet set : {FeatureSet::material, FeatureSet::material_kkp, FeatureSet::material_kkp_kpp}) {
        TrainerConfig current = config;
        current.spec.set = set;
        Trainer trainer(games, current);
        for (int i = 0; i < generations; ++i) {
            trainer.run_generation();
        }
        AblationResult result;
        result.version = feature_version(current.spec);
        result.holdout = trainer.evaluate_split(trainer.split().holdout);
        const std::vector<double>& weights = trainer.weights().weights();
        result.nonzero_weights = static_cast<std::size_t>(
            std::count_if(weights.begin(), weights.end(), [](const double w) { return w != 0.0; }));
        constexpr int kRepeats = 200;
        const shogi::Position start = shogi::Position::startpos();
        double sink = 0.0;
        const auto begin = std::chrono::steady_clock::now();
        for (int i = 0; i < kRepeats; ++i) {
            sink += trainer.weights().evaluate(extract_features(start, current.spec));
        }
        const std::chrono::duration<double, std::micro> elapsed = std::chrono::steady_clock::now() - begin;
        /* sink を使い、計測対象が最適化で消えないようにする。 */
        result.microseconds_per_eval = std::isfinite(sink) ? elapsed.count() / kRepeats : 0.0;
        results.push_back(std::move(result));
    }
    return results;
}

ChampionLineage::ChampionLineage(std::string initial_version) {
    if (initial_version.empty()) {
        throw std::invalid_argument("版が空です");
    }
    versions_.push_back(std::move(initial_version));
}

const std::string& ChampionLineage::champion() const noexcept {
    return versions_.back();
}

bool ChampionLineage::try_promote(const best::GateInput& input, const double champion_holdout,
                                  const double candidate_holdout, const double min_holdout_gain) {
    if (input.champion.model.version != champion() || input.candidate.model.version.empty()) {
        throw std::invalid_argument("ゲート入力の版が現 Champion と一致しません");
    }
    const best::GateEvaluation evaluation = best::evaluate_champion_gate(input);
    if (!evaluation.decision) {
        throw std::invalid_argument("昇格ゲートの入力が不正です");
    }
    history_.append(*evaluation.decision);
    if (evaluation.decision->decision != best::GateDecisionKind::promote ||
        !(candidate_holdout - champion_holdout >= min_holdout_gain)) {
        return false;
    }
    versions_.push_back(input.candidate.model.version);
    return true;
}

bool ChampionLineage::rollback() noexcept {
    if (versions_.size() < 2) {
        return false;
    }
    versions_.pop_back();
    return true;
}

std::string ChampionLineage::serialize() const {
    std::string text;
    for (const std::string& version : versions_) {
        text += version + "\n";
    }
    return text;
}

ChampionLineage ChampionLineage::deserialize(const std::string& text) {
    std::istringstream stream(text);
    std::string line;
    std::getline(stream, line);
    ChampionLineage lineage(line);
    while (std::getline(stream, line)) {
        if (!line.empty()) {
            lineage.versions_.push_back(line);
        }
    }
    return lineage;
}

} /* namespace kadoka::linear_eval */
