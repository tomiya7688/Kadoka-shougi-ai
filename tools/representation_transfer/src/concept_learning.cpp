#include "kadoka/representation_transfer/concept_learning.hpp"

#include <algorithm>
#include <cmath>
#include <ostream>
#include <stdexcept>

namespace kadoka::representation_transfer {
namespace {

/*
{
  "責務": { "next_weight": "splitmix64で-0.5以上0.5未満の初期値を作る" },
  "引数": { "state": "乱数の状態" },
  "戻り値": { "weight": "初期値" },
  "副作用": { "state": "次の状態へ進める" }
}
*/
double next_weight(std::uint64_t& state) {
    state += 0x9e3779b97f4a7c15ULL;
    std::uint64_t value = state;
    value = (value ^ (value >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27U)) * 0x94d049bb133111ebULL;
    value ^= value >> 31U;
    return static_cast<double>(value >> 11U) * 0x1.0p-53 - 0.5;
}

/*
{
  "責務": { "validate_samples": "サンプル列が空でなく、値が有効かを確かめる" },
  "引数": { "samples": "検査対象" },
  "エラー": { "invalid_argument": "空の列、非有限値、不正な概念分布" }
}
*/
void validate_samples(std::span<const TrainingSample> samples) {
    if (samples.empty())
        throw std::invalid_argument("samples must be non-empty");
    for (const auto& sample : samples) {
        for (const double feature : sample.features)
            if (!std::isfinite(feature))
                throw std::invalid_argument("feature must be finite");
        if (!std::isfinite(sample.value))
            throw std::invalid_argument("value must be finite");
        if (sample.concepts) {
            double total = 0.0;
            for (const double weight : *sample.concepts) {
                if (!std::isfinite(weight) || weight < 0.0)
                    throw std::invalid_argument("concept target must be non-negative");
                total += weight;
            }
            if (std::abs(total - 1.0) > 1e-9)
                throw std::invalid_argument("concept target must sum to one");
        }
    }
}

/*
{
  "責務": { "write_json_string": "文字列を引用符と制御文字をエスケープして書く" },
  "引数": { "out": "出力先", "text": "文字列" }
}
*/
void write_json_string(std::ostream& out, std::string_view text) {
    constexpr std::string_view digits = "0123456789abcdef";
    out << '"';
    for (const char c : text) {
        const auto code = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\')
            out << '\\' << c;
        else if (code < 0x20U)
            out << "\\u00" << digits[code >> 4U] << digits[code & 0x0fU];
        else
            out << c;
    }
    out << '"';
}

} // namespace

/*
{
  "責務": { "method_id": "手法の識別子を返す" },
  "引数": { "method": "手法" },
  "戻り値": { "id": "識別子" }
}
*/
std::string_view method_id(TransferMethod method) {
    switch (method) {
    case TransferMethod::SharedLatentHeads:
        return "shared_latent_heads";
    case TransferMethod::AuxiliaryHead:
        return "auxiliary_head";
    case TransferMethod::Contrastive:
        return "contrastive";
    case TransferMethod::Distillation:
        return "distillation";
    }
    return "unknown";
}

/*
{
  "責務": { "ConceptModel": "共有層の重みを初期化する" },
  "引数": { "seed": "初期化の種" }
}
*/
ConceptModel::ConceptModel(std::uint64_t seed) {
    for (auto& row : encoder_)
        for (auto& weight : row)
            weight = next_weight(seed);
    for (auto& row : concept_head_)
        for (auto& weight : row)
            weight = next_weight(seed);
}

/*
{
  "責務": { "encode": "線形変換とtanhで共有latentを作る" },
  "引数": { "features": "入力特徴" },
  "戻り値": { "latent": "共有表現" }
}
*/
LatentVector ConceptModel::encode(const FeatureVector& features) const {
    LatentVector latent{};
    for (std::size_t i = 0; i < kLatentCount; ++i) {
        double sum = 0.0;
        for (std::size_t j = 0; j < kFeatureCount; ++j)
            sum += encoder_[i][j] * features[j];
        latent[i] = std::tanh(sum);
    }
    return latent;
}

/*
{
  "責務": { "predict_concepts": "latentをsoftmaxで概念分布にする" },
  "引数": { "features": "入力特徴" },
  "戻り値": { "concepts": "概念分布" }
}
*/
ConceptWeights ConceptModel::predict_concepts(const FeatureVector& features) const {
    const LatentVector latent = encode(features);
    ConceptWeights result{};
    double highest = -INFINITY;
    for (std::size_t k = 0; k < kConceptCount; ++k) {
        for (std::size_t i = 0; i < kLatentCount; ++i)
            result[k] += concept_head_[k][i] * latent[i];
        highest = std::max(highest, result[k]);
    }
    double total = 0.0;
    for (auto& value : result) {
        value = std::exp(value - highest);
        total += value;
    }
    for (auto& value : result)
        value /= total;
    return result;
}

/*
{
  "責務": { "predict_value": "ゲーム別headで値を推定する" },
  "引数": { "game": "ゲーム名", "features": "入力特徴" },
  "戻り値": { "value": "推定値" },
  "エラー": { "invalid_argument": "未学習のゲーム" }
}
*/
double ConceptModel::predict_value(std::string_view game, const FeatureVector& features) const {
    const auto head = game_heads_.find(game);
    if (head == game_heads_.end())
        throw std::invalid_argument("unknown game head");
    const LatentVector latent = encode(features);
    double value = head->second[kLatentCount];
    for (std::size_t i = 0; i < kLatentCount; ++i)
        value += head->second[i] * latent[i];
    return value;
}

/*
{
  "責務": { "train": "損失の勾配を手計算して1件ずつ更新する" },
  "処理": [
    "入力を検証する",
    "value・概念・蒸留の勾配をlatentへ集め、encoderへ伝える",
    "Contrastiveでは2件目ごとに直前の1件との対で更新する"
  ],
  "引数": { "game": "ゲーム名", "samples": "学習データ", "method": "手法", "config": "設定", "teacher": "蒸留の教師" },
  "副作用": { "モデル": "重みを更新する" },
  "エラー": { "invalid_argument": "不正な入力や設定" }
}
*/
void ConceptModel::train(const std::string& game, std::span<const TrainingSample> samples, TransferMethod method,
                         const TrainingConfig& config, const ConceptModel* teacher) {
    validate_samples(samples);
    if (game.empty() || config.epochs == 0 || !std::isfinite(config.learning_rate) || config.learning_rate <= 0.0)
        throw std::invalid_argument("invalid training setting");
    for (const double weight : {config.concept_weight, config.contrastive_weight, config.contrastive_margin,
                                config.positive_similarity, config.distillation_weight})
        if (!std::isfinite(weight) || weight < 0.0)
            throw std::invalid_argument("loss setting must be finite and non-negative");

    auto& head = game_heads_[game];
    const double rate = config.learning_rate;
    // latentへの勾配を、tanhの微分を掛けてencoderへ反映する。
    const auto update_encoder = [&](const FeatureVector& features, const LatentVector& latent,
                                    const LatentVector& gradient) {
        for (std::size_t i = 0; i < kLatentCount; ++i) {
            const double delta = rate * gradient[i] * (1.0 - latent[i] * latent[i]);
            for (std::size_t j = 0; j < kFeatureCount; ++j)
                encoder_[i][j] -= delta * features[j];
        }
    };

    for (std::size_t epoch = 0; epoch < config.epochs; ++epoch) {
        for (std::size_t index = 0; index < samples.size(); ++index) {
            const auto& sample = samples[index];
            const LatentVector latent = encode(sample.features);
            LatentVector gradient{};
            const double error = predict_value(game, sample.features) - sample.value;
            for (std::size_t i = 0; i < kLatentCount; ++i) {
                gradient[i] = error * head[i];
                head[i] -= rate * error * latent[i];
            }
            head[kLatentCount] -= rate * error;

            const ConceptWeights predicted = predict_concepts(sample.features);
            ConceptWeights logit_gradient{};
            // 交差エントロピーの勾配は「推定 - 教師」。教師分布ごとに重みを掛けて足す。
            const auto add_target = [&](const ConceptWeights& target, double weight) {
                for (std::size_t k = 0; k < kConceptCount; ++k)
                    logit_gradient[k] += weight * (predicted[k] - target[k]);
            };
            if (method != TransferMethod::SharedLatentHeads && method != TransferMethod::Contrastive && sample.concepts)
                add_target(*sample.concepts, config.concept_weight);
            if (method == TransferMethod::Distillation && teacher != nullptr)
                add_target(teacher->predict_concepts(sample.features), config.distillation_weight);
            for (std::size_t k = 0; k < kConceptCount; ++k) {
                for (std::size_t i = 0; i < kLatentCount; ++i) {
                    gradient[i] += logit_gradient[k] * concept_head_[k][i];
                    concept_head_[k][i] -= rate * logit_gradient[k] * latent[i];
                }
            }
            update_encoder(sample.features, latent, gradient);

            if (method != TransferMethod::Contrastive || index % 2 == 0 || !sample.concepts ||
                !samples[index - 1].concepts)
                continue;
            const auto& other = samples[index - 1];
            const LatentVector first = encode(sample.features);
            const LatentVector second = encode(other.features);
            double similarity = 0.0;
            for (std::size_t k = 0; k < kConceptCount; ++k)
                similarity += std::sqrt((*sample.concepts)[k] * (*other.concepts)[k]);
            double distance = 0.0;
            for (std::size_t i = 0; i < kLatentCount; ++i)
                distance += (first[i] - second[i]) * (first[i] - second[i]);
            distance = std::sqrt(distance);
            // 似た対は引き寄せ、似ていない対はmarginまで引き離す。
            double scale = config.contrastive_weight;
            if (similarity < config.positive_similarity)
                scale *= distance > 0.0 && distance < config.contrastive_margin
                             ? -(config.contrastive_margin - distance) / distance
                             : 0.0;
            LatentVector pull{};
            LatentVector push{};
            for (std::size_t i = 0; i < kLatentCount; ++i) {
                pull[i] = scale * (first[i] - second[i]);
                push[i] = -pull[i];
            }
            update_encoder(sample.features, first, pull);
            update_encoder(other.features, second, push);
        }
    }
}

/*
{
  "責務": { "evaluate": "valueの平均二乗誤差を計算する" },
  "引数": { "game": "ゲーム名", "samples": "評価データ" },
  "戻り値": { "loss": "平均二乗誤差" },
  "エラー": { "invalid_argument": "不正な入力" }
}
*/
double ConceptModel::evaluate(std::string_view game, std::span<const TrainingSample> samples) const {
    validate_samples(samples);
    double total = 0.0;
    for (const auto& sample : samples) {
        const double error = predict_value(game, sample.features) - sample.value;
        total += error * error;
    }
    return total / static_cast<double>(samples.size());
}

/*
{
  "責務": { "classify_transfer": "損失差から判定する" },
  "引数": { "baseline_loss": "転移なし", "transfer_loss": "転移あり", "margin": "幅" },
  "戻り値": { "outcome": "判定" },
  "エラー": { "invalid_argument": "非有限値や負のmargin" }
}
*/
TransferOutcome classify_transfer(double baseline_loss, double transfer_loss, double margin) {
    if (!std::isfinite(baseline_loss) || !std::isfinite(transfer_loss) || !std::isfinite(margin) || margin < 0.0)
        throw std::invalid_argument("invalid transfer comparison");
    if (transfer_loss - baseline_loss > margin)
        return TransferOutcome::Negative;
    if (baseline_loss - transfer_loss > margin)
        return TransferOutcome::Positive;
    return TransferOutcome::Neutral;
}

/*
{
  "責務": { "run_transfer_experiment": "事前学習の有無だけを変えた比較を行う" },
  "引数": { "experiment": "入力", "method": "手法" },
  "戻り値": { "record": "比較の記録" },
  "エラー": { "invalid_argument": "不正な入力や発散" }
}
*/
TransferRecord run_transfer_experiment(const TransferExperiment& experiment, TransferMethod method) {
    if (experiment.seeds.empty() || experiment.source_game == experiment.target_game)
        throw std::invalid_argument("seeds and two distinct games are required");
    TransferRecord record{experiment.source_game, experiment.target_game, method};
    record.margin = experiment.margin;
    record.seed_count = experiment.seeds.size();
    for (const std::uint64_t seed : experiment.seeds) {
        ConceptModel baseline(seed);
        baseline.train(experiment.target_game, experiment.target_train, method, experiment.config);
        ConceptModel transferred(seed);
        transferred.train(experiment.source_game, experiment.source_train, method, experiment.config);
        // 蒸留の教師は、転移元を学習した直後のモデルの複製にする。
        const ConceptModel teacher = transferred;
        transferred.train(experiment.target_game, experiment.target_train, method, experiment.config, &teacher);
        const double before = baseline.evaluate(experiment.target_game, experiment.target_eval);
        const double after = transferred.evaluate(experiment.target_game, experiment.target_eval);
        if (classify_transfer(before, after, experiment.margin) == TransferOutcome::Negative)
            ++record.negative_seed_count;
        record.baseline_loss += before;
        record.transfer_loss += after;
    }
    record.baseline_loss /= static_cast<double>(record.seed_count);
    record.transfer_loss /= static_cast<double>(record.seed_count);
    record.outcome = classify_transfer(record.baseline_loss, record.transfer_loss, record.margin);
    return record;
}

/*
{
  "責務": { "write_transfer_record": "記録をJSON Linesの1行にする" },
  "引数": { "out": "追記先", "record": "記録" },
  "副作用": { "out": "1行追加する" },
  "エラー": { "runtime_error": "書き込み失敗" }
}
*/
void write_transfer_record(std::ostream& out, const TransferRecord& record) {
    const std::string_view outcome = record.outcome == TransferOutcome::Negative   ? "negative"
                                     : record.outcome == TransferOutcome::Positive ? "positive"
                                                                                   : "neutral";
    const auto precision = out.precision(17);
    out << "{\"source_game\":";
    write_json_string(out, record.source_game);
    out << ",\"target_game\":";
    write_json_string(out, record.target_game);
    out << ",\"method\":\"" << method_id(record.method) << "\",\"baseline_loss\":" << record.baseline_loss
        << ",\"transfer_loss\":" << record.transfer_loss << ",\"margin\":" << record.margin
        << ",\"seed_count\":" << record.seed_count << ",\"negative_seed_count\":" << record.negative_seed_count
        << ",\"outcome\":\"" << outcome << "\"}\n";
    out.precision(precision);
    if (!out)
        throw std::runtime_error("failed to write transfer record");
}

} // namespace kadoka::representation_transfer
