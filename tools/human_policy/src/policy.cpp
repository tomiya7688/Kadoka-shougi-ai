#include "kadoka/human_policy/policy.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::human_policy {
namespace {

// { "責務": "特徴ハッシュの次元（2の18乗）", "補足": "仮の値。実データの衝突と精度を見て決める (#361)" }
constexpr std::size_t kDimension = std::size_t{1} << 18; // 仮の値 (#361)

/* {
  "責務": { "feature": "特徴の文字列を重みの添字にする" },
  "引数": { "text": "特徴名" },
  "戻り値": { "index": "0以上 kDimension 未満" }
} */
std::size_t feature(const std::string& text) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const char c : text) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211ULL;
    }
    return static_cast<std::size_t>(hash % kDimension);
}

/* {
  "責務": { "move_features": "局面と合法手から、手番側から見た特徴の添字を作る" },
  "処理": [
    "後手番は盤を180度回して先手番と共通の座標にする",
    "動かす駒・元・先・成り・取る駒の特徴を作る",
    "局面と指し手の組の特徴を足し、定跡のような局面固有の知識を持てるようにする"
  ],
  "引数": { "position": "局面", "board_key": "手数を除いた SFEN", "move": "合法手" },
  "戻り値": { "indices": "特徴の添字" }
} */
std::array<std::size_t, 5> move_features(const shogi::Position& position, const std::string& board_key,
                                         const shogi::Move& move) {
    const bool black = position.side_to_move() == shogi::Color::Black;
    const auto square = [black](const shogi::Square s) {
        return std::to_string(black ? s.file : 10 - s.file) + std::to_string(black ? s.rank : 10 - s.rank);
    };
    const auto piece = move.is_drop() ? move.drop_piece : position.at(*move.from).type;
    const std::string name = std::to_string(static_cast<int>(piece));
    const std::string from = move.is_drop() ? "drop" : square(*move.from);
    const std::string to = square(move.to);
    const std::string captured = std::to_string(static_cast<int>(position.at(move.to).type));
    return {feature("to:" + name + ":" + to), feature("from:" + name + ":" + from),
            feature("cap:" + name + ":" + captured), feature("pro:" + name + ":" + (move.promote ? "1" : "0")),
            feature("pos:" + board_key + ":" + shogi::move_to_usi(move))};
}

/* {
  "責務": { "board_key": "SFEN から手数を除く" },
  "引数": { "position": "局面" },
  "戻り値": { "key": "盤・手番・持ち駒" }
} */
std::string board_key(const shogi::Position& position) {
    const auto sfen = position.to_sfen();
    return sfen.substr(0, sfen.rfind(' '));
}

/* {
  "責務": { "softmax": "logit を確率にする" },
  "引数": { "logits": "logit（空でもよい）" },
  "戻り値": { "probabilities": "合計1の確率" }
} */
std::vector<double> softmax(std::vector<double> logits) {
    if (logits.empty())
        return logits;
    const double best = *std::max_element(logits.begin(), logits.end());
    double total = 0.0;
    for (auto& value : logits) {
        value = std::exp(value - best);
        total += value;
    }
    for (auto& value : logits)
        value /= total;
    return logits;
}

/* {
  "責務": { "actual_index": "人間の手の合法手列上の添字を返す" },
  "引数": { "moves": "合法手", "usi": "人間の手" },
  "戻り値": { "index": "添字" },
  "エラー": { "std::invalid_argument": "合法手に無い場合" }
} */
std::size_t actual_index(const std::vector<shogi::Move>& moves, const std::string& usi) {
    for (std::size_t i = 0; i < moves.size(); ++i) {
        if (shogi::move_to_usi(moves[i]) == usi)
            return i;
    }
    throw std::invalid_argument("move is not legal in the position");
}

} // namespace

std::vector<move_selector::ScoredMove> HumanPolicy::score(const shogi::Position& position) const {
    const auto key = board_key(position);
    std::vector<move_selector::ScoredMove> result;
    for (const auto& move : shogi::generate_legal_moves(position)) {
        double value = 0.0;
        for (const auto index : move_features(position, key, move))
            value += weights_[index];
        result.push_back({move, value});
    }
    return result;
}

std::vector<double> HumanPolicy::probabilities(const shogi::Position& position) const {
    std::vector<double> logits;
    for (const auto& scored : score(position))
        logits.push_back(scored.score);
    return softmax(std::move(logits));
}

std::string HumanPolicy::serialize() const {
    std::ostringstream out;
    out.precision(17);
    out << "kadoka.human_policy 1 " << level_ << ' ' << dataset_version_ << ' ' << kDimension << '\n';
    for (std::size_t i = 0; i < weights_.size(); ++i) {
        if (weights_[i] != 0.0)
            out << i << ' ' << weights_[i] << '\n';
    }
    out << "end\n";
    return out.str();
}

HumanPolicy HumanPolicy::deserialize(const std::string& text) {
    std::istringstream in(text);
    std::string magic;
    int version = 0;
    std::size_t dimension = 0;
    HumanPolicy policy;
    if (!(in >> magic >> version >> policy.level_ >> policy.dataset_version_ >> dimension) ||
        magic != "kadoka.human_policy" || version != 1 || dimension != kDimension || policy.level_ >= kLevelCount)
        throw std::invalid_argument("invalid human policy checkpoint header");
    policy.weights_.assign(kDimension, 0.0);
    std::string token;
    while (in >> token) {
        if (token == "end")
            return policy;
        std::size_t used = 0;
        const auto index = std::stoull(token, &used);
        double weight = 0.0;
        if (used != token.size() || index >= kDimension || !(in >> weight) || !std::isfinite(weight))
            throw std::invalid_argument("invalid human policy checkpoint weight");
        policy.weights_[index] = weight;
    }
    // 終端が無いものは途中で切れた checkpoint とみなす。
    throw std::invalid_argument("truncated human policy checkpoint");
}

HumanPolicy train_human_policy(const HumanDataset& data, const TrainConfig& config) {
    if (config.epochs == 0 || !std::isfinite(config.learning_rate) || config.learning_rate <= 0.0)
        throw std::invalid_argument("invalid train config");
    std::vector<const HumanSample*> samples;
    for (const auto& sample : data.samples()) {
        if (sample.split == dataset::SplitName::training)
            samples.push_back(&sample);
    }
    if (samples.empty())
        throw std::invalid_argument("no training samples for this level");

    HumanPolicy policy;
    policy.level_ = data.level();
    policy.dataset_version_ = data.version();
    policy.weights_.assign(kDimension, 0.0);
    std::mt19937_64 rng(config.seed);
    for (std::size_t epoch = 0; epoch < config.epochs; ++epoch) {
        // std::shuffle は実装依存なので、順序を seed で固定できる Fisher-Yates を使う。
        for (std::size_t i = samples.size(); i > 1; --i)
            std::swap(samples[i - 1], samples[rng() % i]);
        for (const auto* sample : samples) {
            const auto position = shogi::Position::from_sfen(sample->position_sfen);
            const auto key = board_key(position);
            const auto moves = shogi::generate_legal_moves(position);
            const auto actual = actual_index(moves, sample->move_usi);
            std::vector<std::array<std::size_t, 5>> features;
            std::vector<double> logits;
            for (const auto& move : moves) {
                features.push_back(move_features(position, key, move));
                double value = 0.0;
                for (const auto index : features.back())
                    value += policy.weights_[index];
                logits.push_back(value);
            }
            const auto probabilities = softmax(std::move(logits));
            for (std::size_t i = 0; i < moves.size(); ++i) {
                const double gradient = (i == actual ? 1.0 : 0.0) - probabilities[i];
                for (const auto index : features[i])
                    policy.weights_[index] += config.learning_rate * gradient;
            }
        }
    }
    return policy;
}

std::vector<PolicyObservation> observe_policy(const HumanPolicy& policy, const HumanDataset& data,
                                              const dataset::SplitName split, const std::size_t max_ply) {
    std::vector<PolicyObservation> observations;
    for (const auto& sample : data.samples()) {
        if (sample.split != split || sample.ply >= max_ply)
            continue;
        const auto position = shogi::Position::from_sfen(sample.position_sfen);
        observations.push_back(
            {policy.probabilities(position), actual_index(shogi::generate_legal_moves(position), sample.move_usi)});
    }
    return observations;
}

std::optional<double> move_distribution_distance(const HumanPolicy& policy, const HumanDataset& data,
                                                 const dataset::SplitName split, const std::size_t max_ply) {
    // 値は「人間の回数 - 方策の期待回数」。
    std::map<std::string, double> difference;
    std::size_t count = 0;
    for (const auto& sample : data.samples()) {
        if (sample.split != split || sample.ply >= max_ply)
            continue;
        const auto position = shogi::Position::from_sfen(sample.position_sfen);
        const auto moves = shogi::generate_legal_moves(position);
        const auto probabilities = policy.probabilities(position);
        difference[sample.move_usi] += 1.0;
        for (std::size_t i = 0; i < moves.size(); ++i)
            difference[shogi::move_to_usi(moves[i])] -= probabilities[i];
        ++count;
    }
    if (count == 0)
        return std::nullopt;
    double total = 0.0;
    for (const auto& [move, value] : difference)
        total += std::abs(value);
    return total / (2.0 * static_cast<double>(count));
}

std::optional<bool> CrossLevelReport::own_level_is_best(const std::size_t level) const {
    const auto& row = cells.at(level);
    if (!row[level])
        return std::nullopt;
    for (std::size_t other = 0; other < kLevelCount; ++other) {
        if (other != level && !(row[level]->mean_cross_entropy < row[other]->mean_cross_entropy))
            return false;
    }
    return true;
}

CrossLevelReport evaluate_levels(std::span<const HumanPolicy> policies, const DatasetBuild& build,
                                 const dataset::SplitName split) {
    if (policies.size() != kLevelCount)
        throw std::invalid_argument("four level policies are required");
    for (std::size_t i = 0; i < kLevelCount; ++i) {
        if (policies[i].level() != i)
            throw std::invalid_argument("policy order must match the level");
    }
    CrossLevelReport report;
    for (std::size_t data = 0; data < kLevelCount; ++data) {
        const auto own = observe_policy(policies[data], build.levels[data], split);
        if (own.empty())
            continue;
        for (std::size_t model = 0; model < kLevelCount; ++model) {
            const auto observations = observe_policy(policies[model], build.levels[data], split);
            report.cells[data][model] = compute_policy_metrics(observations);
            double distance = 0.0;
            for (std::size_t n = 0; n < own.size(); ++n) {
                for (std::size_t i = 0; i < own[n].probabilities.size(); ++i)
                    distance += std::abs(own[n].probabilities[i] - observations[n].probabilities[i]) / 2.0;
            }
            report.policy_distance[data][model] = distance / static_cast<double>(own.size());
        }
    }
    return report;
}

void SelfEvaluationLog::add(SelfEvaluationRecord record) {
    if (record.level >= kLevelCount || record.dataset_version.empty() || !(record.score >= 0.0 && record.score <= 1.0))
        throw std::invalid_argument("invalid self evaluation record");
    records_.push_back(std::move(record));
}

std::optional<double> SelfEvaluationLog::mean_score(const std::size_t level, const std::string& dataset_version) const {
    double total = 0.0;
    std::size_t count = 0;
    for (const auto& record : records_) {
        if (record.level == level && record.dataset_version == dataset_version) {
            total += record.score;
            ++count;
        }
    }
    if (count == 0)
        return std::nullopt;
    return total / static_cast<double>(count);
}

std::string make_view_json(const HumanPolicy& policy, const shogi::Position& position, const std::string& selected_usi,
                           const std::optional<PolicyMetrics>& heldout, const std::size_t top_n) {
    const auto moves = shogi::generate_legal_moves(position);
    const auto probabilities = policy.probabilities(position);
    const auto selected = actual_index(moves, selected_usi);
    std::vector<std::size_t> order(moves.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&probabilities](const auto a, const auto b) { return probabilities[a] > probabilities[b]; });

    // 文字列は版（16進）と USI だけなので、エスケープが必要な文字は入らない。
    std::ostringstream out;
    out.precision(17);
    out << "{\"schema\":\"kadoka.human_policy_view\",\"schema_version\":1,\"level\":" << policy.level() + 1
        << ",\"dataset_version\":\"" << policy.dataset_version() << "\",\"selected\":{\"move\":\"" << selected_usi
        << "\",\"probability\":" << probabilities[selected] << "},\"top_moves\":[";
    for (std::size_t i = 0; i < std::min(top_n, order.size()); ++i) {
        out << (i == 0 ? "" : ",") << "{\"move\":\"" << shogi::move_to_usi(moves[order[i]])
            << "\",\"probability\":" << probabilities[order[i]] << "}";
    }
    out << "],\"heldout\":";
    if (heldout)
        out << "{\"count\":" << heldout->count << ",\"top1\":" << heldout->top1_accuracy
            << ",\"top3\":" << heldout->top3_recall << ",\"top5\":" << heldout->top5_recall << "}";
    else
        out << "null";
    out << ",\"playing_rating\":null}";
    return out.str();
}

void register_human_policy_presets(shogi::preset_catalog::PresetCatalog& catalog) {
    using shogi::ai_package::LearningMode;
    const auto add = [&catalog](const std::string& id, const LearningMode learning, const std::string& config) {
        shogi::preset_catalog::PresetEntry entry;
        entry.manifest.id = id;
        entry.manifest.version = "1";
        entry.manifest.compatible_games = {"shogi"};
        entry.manifest.learning = learning;
        entry.manifest.config = config;
        catalog.register_preset(std::move(entry));
    };
    for (std::size_t level = 1; level <= kLevelCount; ++level) {
        const auto number = std::to_string(level);
        add("pure_human_move_policy_lv" + number + "_v1", LearningMode::trainable, "{\"level\":" + number + "}");
    }
    add("pure_human_policy_sampling_v1", LearningMode::none, "{\"modes\":[\"argmax\",\"temperature\",\"top_k\"]}");
}

} // namespace kadoka::human_policy
