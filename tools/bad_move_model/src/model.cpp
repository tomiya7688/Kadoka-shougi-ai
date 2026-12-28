#include "kadoka/bad_move/learned_bad_move_model.hpp"
#include "kadoka/training/checkpoint_store.hpp"

#include <algorithm>
#include <cmath>
#include <ios>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::bad_move {
namespace {

constexpr std::size_t kBadness = static_cast<std::size_t>(Head::badness);
constexpr double kCatastrophic = 0.75; // 仮の値: #198

// {
//   責務: [bin_of: 予測値の区間番号を返す],
//   引数: [p: [0, 1] の予測値],
//   戻り値: [index: 区間番号]
// }
std::size_t bin_of(const double p) noexcept {
    return std::min(kReliabilityBins - 1, static_cast<std::size_t>(p * static_cast<double>(kReliabilityBins)));
}

// {
//   責務: [validate_model: 構造・版・数値を検査する],
//   引数: [model: 検査するモデル],
//   戻り値: [],
//   エラー: [std::invalid_argument: 未対応の構造、または不正な値]
// }
void validate_model(const BadMoveModel& model) {
    if (model.architecture_id != kArchitectureId || model.feature_schema_id != kFeatureSchemaId)
        throw std::invalid_argument("unsupported architecture_id or feature_schema_id");
    for (const auto& head : model.weights)
        for (const double weight : head)
            if (!std::isfinite(weight))
                throw std::invalid_argument("weights must be finite");
    for (const double value : model.reliability)
        if (!std::isfinite(value) || value < 0.0 || value > 1.0)
            throw std::invalid_argument("reliability must be within [0, 1]");
}

// {
//   責務: [validate_training: 学習設定と教師の値域を検査する],
//   引数: [samples: 学習サンプル] [config: 学習設定],
//   戻り値: [],
//   エラー: [std::invalid_argument: 不正な設定または教師]
// }
void validate_training(std::span<const TrainingSample> samples, const TrainConfig& config) {
    if (config.epochs == 0 || !(config.learning_rate > 0.0) || !std::isfinite(config.learning_rate) ||
        !(config.l2 >= 0.0) || !std::isfinite(config.l2) || !(config.unsafe_threshold > 0.0) ||
        !(config.unsafe_threshold < 1.0) || !(config.false_negative_boost >= 1.0) ||
        !(config.false_positive_boost >= 1.0) || !(config.max_boost >= 1.0) || !std::isfinite(config.max_boost))
        throw std::invalid_argument("invalid train config");
    std::set<std::string_view> ids;
    for (const TrainingSample& sample : samples) {
        if (!ids.insert(sample.sample_id).second)
            throw std::invalid_argument("sample_id must be unique");
        for (const double feature : sample.features)
            if (!std::isfinite(feature))
                throw std::invalid_argument("features must be finite");
        for (const auto& target : sample.targets)
            if (target &&
                !(target->value >= 0.0 && target->value <= 1.0 && target->weight > 0.0 && target->weight <= 1.0))
                throw std::invalid_argument("target must be within [0, 1] with weight in (0, 1]");
    }
}

// {
//   責務: [fit_head: 1 つの head を重み付き交差エントロピーの全件勾配降下で学習する],
//   処理: [1: 教師があるサンプルだけで勾配を平均する（欠損は mask）] [2: バイアス以外に重み減衰をかける],
//   引数: [model: 更新するモデル] [train: 学習サンプル] [boost: サンプルごとの倍率] [head: head 番号] [config: 学習設定],
//   戻り値: []
// }
void fit_head(BadMoveModel& model, const std::vector<const TrainingSample*>& train, const std::vector<double>& boost,
              const std::size_t head, const TrainConfig& config) {
    for (std::size_t epoch = 0; epoch < config.epochs; ++epoch) {
        std::array<double, kFeatureCount + 1> gradient{};
        double total = 0.0;
        for (std::size_t i = 0; i < train.size(); ++i) {
            const auto& target = train[i]->targets[head];
            if (!target)
                continue;
            const double weight = target->weight * (head == kBadness ? boost[i] : 1.0);
            const double error = predict(model, train[i]->features, static_cast<Head>(head)) - target->value;
            for (std::size_t f = 0; f < kFeatureCount; ++f)
                gradient[f] += weight * error * train[i]->features[f];
            gradient[kFeatureCount] += weight * error;
            total += weight;
        }
        if (total <= 0.0)
            return;
        for (std::size_t f = 0; f <= kFeatureCount; ++f) {
            const double decay = f < kFeatureCount ? config.l2 * model.weights[head][f] : 0.0;
            model.weights[head][f] -= config.learning_rate * (gradient[f] / total + decay);
        }
        model.trained[head] = true;
    }
}

} // namespace

// {
//   責務: [predict: 線形和を logistic 関数で [0, 1] にする],
//   引数: [model: モデル] [features: 特徴量] [head: 対象の head],
//   戻り値: [probability: 予測値]
// }
double predict(const BadMoveModel& model, const FeatureVector& features, const Head head) noexcept {
    const auto& weights = model.weights[static_cast<std::size_t>(head)];
    double sum = weights[kFeatureCount];
    for (std::size_t f = 0; f < kFeatureCount; ++f)
        sum += weights[f] * features[f];
    return 1.0 / (1.0 + std::exp(-sum));
}

// {
//   責務: [train_bad_move_model: 学習分割で学習し、hard mining と区間正解率の計算を行う],
//   処理: [1: 学習と検証を分けて sample_id 順に並べる] [2: head ごとに学習する] [3: 不一致の重みを上げて追加学習する]
//         [4: 検証分割で区間正解率と指標を求める],
//   引数: [samples: 全サンプル] [config: 学習設定] [dataset_version: データの版],
//   戻り値: [result: 学習結果]
// }
TrainResult train_bad_move_model(std::span<const TrainingSample> samples, const TrainConfig& config,
                                 const std::string& dataset_version) {
    validate_training(samples, config);

    std::vector<const TrainingSample*> train;
    std::vector<TrainingSample> validation;
    for (const TrainingSample& sample : samples) {
        if (sample.split == kadoka::dataset::SplitName::training)
            train.push_back(&sample);
        else if (sample.split == kadoka::dataset::SplitName::validation)
            validation.push_back(sample);
    }
    std::sort(train.begin(), train.end(),
              [](const TrainingSample* a, const TrainingSample* b) { return a->sample_id < b->sample_id; });
    if (std::none_of(train.begin(), train.end(),
                     [](const TrainingSample* s) { return s->targets[kBadness].has_value(); }))
        throw std::invalid_argument("training split has no badness target");

    TrainResult result;
    BadMoveModel& model = result.model;
    std::vector<double> boost(train.size(), 1.0);
    for (std::size_t round = 0; round <= config.mining_rounds; ++round) {
        if (round > 0) {
            for (std::size_t i = 0; i < train.size(); ++i) {
                const auto& target = train[i]->targets[kBadness];
                if (!target)
                    continue;
                const bool bad = target->value >= config.unsafe_threshold;
                const bool flagged = predict(model, train[i]->features, Head::badness) >= config.unsafe_threshold;
                if (bad == flagged)
                    continue;
                ++(bad ? result.mined_false_negatives : result.mined_false_positives);
                boost[i] = std::min(config.max_boost,
                                    boost[i] * (bad ? config.false_negative_boost : config.false_positive_boost));
            }
        }
        for (std::size_t head = 0; head < kHeadCount; ++head)
            fit_head(model, train, boost, head, config);
        model.epochs_run += config.epochs;
    }

    std::array<double, kReliabilityBins> correct{};
    std::array<double, kReliabilityBins> total{};
    for (const TrainingSample& sample : validation) {
        const auto& target = sample.targets[kBadness];
        if (!target)
            continue;
        const double p = predict(model, sample.features, Head::badness);
        const std::size_t bin = bin_of(p);
        total[bin] += target->weight;
        if ((p >= config.unsafe_threshold) == (target->value >= config.unsafe_threshold))
            correct[bin] += target->weight;
    }
    // 検証例が無い区間は信用できないので 0 のままにする。
    for (std::size_t bin = 0; bin < kReliabilityBins; ++bin)
        if (total[bin] > 0.0)
            model.reliability[bin] = std::min(1.0, correct[bin] / total[bin]);

    model.dataset_version = dataset_version;
    std::ostringstream hash;
    hash << std::hexfloat << "epochs=" << config.epochs << ";lr=" << config.learning_rate << ";l2=" << config.l2
         << ";unsafe=" << config.unsafe_threshold << ";rounds=" << config.mining_rounds
         << ";fn=" << config.false_negative_boost << ";fp=" << config.false_positive_boost
         << ";max=" << config.max_boost;
    model.config_hash = hash.str();
    result.validation = compute_metrics(model, validation, config.unsafe_threshold);
    return result;
}

// {
//   責務: [compute_metrics: badness の順位・見逃し・過剰検出・較正の指標を計算する],
//   引数: [model: モデル] [samples: 評価対象] [unsafe_threshold: 危険とみなす値],
//   戻り値: [metrics: 指標]
// }
BadMoveMetrics compute_metrics(const BadMoveModel& model, std::span<const TrainingSample> samples,
                               const double unsafe_threshold) {
    BadMoveMetrics metrics;
    std::vector<double> bad;
    std::vector<double> good;
    std::size_t severe = 0;
    std::size_t severe_missed = 0;
    std::size_t false_positive = 0;
    std::array<double, kReliabilityBins> predicted{};
    std::array<double, kReliabilityBins> actual{};
    for (const TrainingSample& sample : samples) {
        const auto& target = sample.targets[kBadness];
        if (!target)
            continue;
        ++metrics.count;
        const double p = predict(model, sample.features, Head::badness);
        const bool is_bad = target->value >= unsafe_threshold;
        (is_bad ? bad : good).push_back(p);
        if (target->value >= kCatastrophic) {
            ++severe;
            severe_missed += p < unsafe_threshold ? 1 : 0;
        }
        false_positive += !is_bad && p >= unsafe_threshold ? 1 : 0;
        predicted[bin_of(p)] += p;
        actual[bin_of(p)] += target->value;
    }
    if (severe > 0)
        metrics.catastrophic_false_negative_rate = static_cast<double>(severe_missed) / static_cast<double>(severe);
    if (!good.empty())
        metrics.false_positive_rate = static_cast<double>(false_positive) / static_cast<double>(good.size());
    if (!bad.empty() && !good.empty()) {
        std::sort(good.begin(), good.end());
        double wins = 0.0;
        for (const double p : bad) {
            const auto [low, high] = std::equal_range(good.begin(), good.end(), p);
            wins += static_cast<double>(low - good.begin()) + 0.5 * static_cast<double>(high - low);
        }
        metrics.ranking_accuracy = wins / (static_cast<double>(bad.size()) * static_cast<double>(good.size()));
    }
    if (metrics.count > 0) {
        double error = 0.0;
        for (std::size_t bin = 0; bin < kReliabilityBins; ++bin)
            error += std::abs(predicted[bin] - actual[bin]);
        metrics.expected_calibration_error = error / static_cast<double>(metrics.count);
    }
    return metrics;
}

// {
//   責務: [held_out_generator: 指定した生成元のサンプルを取り出す],
//   引数: [samples: 対象] [generator_id: 生成元],
//   戻り値: [selected: 一致するサンプル]
// }
std::vector<TrainingSample> held_out_generator(std::span<const TrainingSample> samples,
                                               const std::string_view generator_id) {
    std::vector<TrainingSample> selected;
    for (const TrainingSample& sample : samples)
        if (sample.generator_id == generator_id)
            selected.push_back(sample);
    return selected;
}

// {
//   責務: [unseen_positions: 学習分割に無い局面の評価用サンプルを取り出す],
//   引数: [samples: 全サンプル],
//   戻り値: [selected: 未学習局面のサンプル]
// }
std::vector<TrainingSample> unseen_positions(std::span<const TrainingSample> samples) {
    std::set<std::string_view> seen;
    for (const TrainingSample& sample : samples)
        if (sample.split == kadoka::dataset::SplitName::training)
            seen.insert(sample.position_sfen);
    std::vector<TrainingSample> selected;
    for (const TrainingSample& sample : samples)
        if (sample.split != kadoka::dataset::SplitName::training && !seen.contains(sample.position_sfen))
            selected.push_back(sample);
    return selected;
}

// {
//   責務: [collect_model_mistakes: モデルの判定と教師の不一致を収集する],
//   引数: [model: モデル] [samples: 対象] [unsafe_threshold: 危険とみなす値] [thresholds: 収集の閾値]
//         [dataset_id: データセットID] [dataset_revision: 版],
//   戻り値: [result: 収集結果]
// }
mining::CollectionResult collect_model_mistakes(const BadMoveModel& model, std::span<const TrainingSample> samples,
                                                const double unsafe_threshold,
                                                const mining::MistakeThresholds& thresholds,
                                                const std::string& dataset_id, const std::string& dataset_revision) {
    std::vector<mining::JudgementCase> cases;
    for (const TrainingSample& sample : samples) {
        const auto& target = sample.targets[kBadness];
        if (!target)
            continue;
        const auto verdict = [&](const double value) {
            return value >= unsafe_threshold ? mining::SafetyVerdict::unsafe : mining::SafetyVerdict::safe;
        };
        cases.push_back({{dataset_id, dataset_revision, sample.sample_id},
                         verdict(predict(model, sample.features, Head::badness)),
                         verdict(target->value),
                         target->weight});
    }
    return mining::collect_mistakes(cases, thresholds);
}

// {
//   責務: [save_model: モデルを文字列化して checkpoint store へ保存する],
//   処理: [1: モデルを検査する] [2: 構造ID・版・重みを十六進浮動小数で書き、丸めを避ける],
//   引数: [path: 保存先] [model: モデル],
//   戻り値: []
// }
void save_model(const std::filesystem::path& path, const BadMoveModel& model) {
    validate_model(model);
    std::ostringstream out;
    out << std::hexfloat << model.architecture_id << ' ' << model.feature_schema_id << ' ';
    for (std::size_t head = 0; head < kHeadCount; ++head) {
        out << model.trained[head] << ' ';
        for (const double weight : model.weights[head])
            out << weight << ' ';
    }
    for (const double value : model.reliability)
        out << value << ' ';
    const std::string text = out.str();

    training::CheckpointState state;
    state.epoch = model.epochs_run;
    state.step = model.epochs_run;
    state.weights.assign(text.begin(), text.end());
    state.training_config_hash = model.config_hash;
    state.dataset_version = model.dataset_version;
    training::save_checkpoint(path, state);
}

// {
//   責務: [load_model: checkpoint を読み、モデルを復元して検査する],
//   引数: [path: 読み込み元],
//   戻り値: [model: 復元したモデル]
// }
BadMoveModel load_model(const std::filesystem::path& path) {
    const training::CheckpointState state = training::load_checkpoint(path);
    std::istringstream in(std::string(state.weights.begin(), state.weights.end()));
    BadMoveModel model;
    // std::hexfloat は読み込みに使えない実装があるため、strtod で読む。
    const auto number = [&in]() {
        std::string token;
        if (!(in >> token))
            throw std::runtime_error("truncated bad move model");
        std::size_t used = 0;
        const double value = std::stod(token, &used);
        if (used != token.size())
            throw std::runtime_error("invalid number in bad move model");
        return value;
    };
    if (!(in >> model.architecture_id >> model.feature_schema_id))
        throw std::runtime_error("truncated bad move model");
    for (std::size_t head = 0; head < kHeadCount; ++head) {
        model.trained[head] = number() != 0.0;
        for (double& weight : model.weights[head])
            weight = number();
    }
    for (double& value : model.reliability)
        value = number();
    model.epochs_run = state.epoch;
    model.config_hash = state.training_config_hash;
    model.dataset_version = state.dataset_version;
    try {
        validate_model(model);
    } catch (const std::invalid_argument& error) {
        throw std::runtime_error(error.what());
    }
    return model;
}

// {
//   責務: [LearnedBadMoveEvaluator: モデルを検査して保持する],
//   引数: [model: 学習済みモデル],
//   戻り値: [evaluator: 評価器]
// }
LearnedBadMoveEvaluator::LearnedBadMoveEvaluator(BadMoveModel model) : model_(std::move(model)) {
    validate_model(model_);
    if (!model_.trained[kBadness])
        throw std::invalid_argument("badness head is not trained");
}

// {
//   責務: [name: 構造ID を返す],
//   戻り値: [name: 構造ID]
// }
std::string_view LearnedBadMoveEvaluator::name() const noexcept {
    return model_.architecture_id;
}

// {
//   責務: [evaluate: 合法手ごとに予測して入力順に返す],
//   引数: [position: 基準の局面] [legal_moves: 合法手],
//   戻り値: [evaluation: 評価の列]
// }
BadMoveEvaluation LearnedBadMoveEvaluator::evaluate(const shogi::Position& position,
                                                    std::span<const Move> legal_moves) const {
    BadMoveEvaluation evaluation;
    evaluation.moves.reserve(legal_moves.size());
    for (const Move& move : legal_moves) {
        const FeatureVector features = make_features(position, move);
        BadMoveScore score;
        score.move = move;
        score.badness = predict(model_, features, Head::badness);
        if (model_.trained[static_cast<std::size_t>(Head::risk)])
            score.risk = predict(model_, features, Head::risk);
        if (model_.trained[static_cast<std::size_t>(Head::collapse)])
            score.collapse = predict(model_, features, Head::collapse);
        score.confidence = model_.reliability[bin_of(score.badness)];
        evaluation.moves.push_back(score);
    }
    return evaluation;
}

} // namespace kadoka::bad_move
