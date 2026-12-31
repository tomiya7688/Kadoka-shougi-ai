#include "kadoka/court/training.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::court {
namespace {

/*
{
  "責務": { "score": "線形モデルの得点を返す" },
  "引数": { "model": "モデル", "features": "特徴量" },
  "戻り値": { "score": "内積と定数項の和" },
  "エラー": { "std::invalid_argument": "次元が不一致" }
}
*/
double score(const LinearModel& model, const std::vector<double>& features) {
    if (model.weights.size() != features.size())
        throw std::invalid_argument("feature dimension mismatch");
    double sum = model.bias;
    for (std::size_t i = 0; i < features.size(); ++i)
        sum += model.weights[i] * features[i];
    return sum;
}

/*
{
  "責務": { "check_features": "次元と有限性を確認する" },
  "引数": { "features": "特徴量", "size": "期待する次元" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "次元が不一致か非有限値" }
}
*/
void check_features(const std::vector<double>& features, const std::size_t size) {
    if (features.size() != size || size == 0)
        throw std::invalid_argument("feature dimension mismatch");
    for (const double value : features) {
        if (!std::isfinite(value))
            throw std::invalid_argument("features must be finite");
    }
}

/*
{
  "責務": { "logistic_step": "ロジスティック回帰を1例だけ更新する" },
  "引数": { "model": "更新するモデル", "features": "特徴量", "target": "正例か", "rate": "学習率" },
  "戻り値": {},
  "副作用": { "model": "重みを更新する" }
}
*/
void logistic_step(LinearModel& model, const std::vector<double>& features, const bool target, const double rate) {
    const double error = (target ? 1.0 : 0.0) - refutation_probability(model, features);
    for (std::size_t i = 0; i < features.size(); ++i)
        model.weights[i] += rate * error * features[i];
    model.bias += rate * error;
}

} /* namespace */

/*
{
  "責務": { "choose_evidence": "検証済みの最高得点の案を選ぶ。同点は先の案" },
  "引数": { "explainer": "説明者", "options": "根拠の案" },
  "戻り値": { "index": "案の番号" }
}
*/
std::size_t choose_evidence(const LinearModel& explainer, const std::vector<EvidenceOption>& options) {
    std::size_t best = options.size();
    double best_score = 0.0;
    for (std::size_t i = 0; i < options.size(); ++i) {
        if (!options[i].verified)
            continue;
        const double value = score(explainer, options[i].features);
        if (best == options.size() || value > best_score) {
            best = i;
            best_score = value;
        }
    }
    return best;
}

/*
{
  "責務": { "refutation_probability": "得点をロジスティック関数へ通す" },
  "引数": { "critic": "モデル", "features": "特徴量" },
  "戻り値": { "probability": "0から1" }
}
*/
double refutation_probability(const LinearModel& critic, const std::vector<double>& features) {
    return 1.0 / (1.0 + std::exp(-score(critic, features)));
}

/*
{
  "責務": { "train_adversarial": "交互更新を決定的に行う" },
  "引数": { "examples": "学習例", "settings": "学習設定" },
  "戻り値": { "result": "学習結果" }
}
*/
AdversarialResult train_adversarial(const std::vector<AdversarialExample>& examples,
                                    const AdversarialSettings& settings) {
    if (examples.empty() || examples.front().options.empty() || settings.snapshot_interval == 0 ||
        !std::isfinite(settings.learning_rate) || settings.learning_rate <= 0.0)
        throw std::invalid_argument("invalid adversarial training input");
    const std::size_t size = examples.front().options.front().features.size();
    for (const auto& example : examples) {
        for (const auto& option : example.options)
            check_features(option.features, size);
    }
    AdversarialResult result;
    result.explainer.weights.assign(size, 0.0);
    result.critic.weights.assign(size, 0.0);
    for (std::size_t round = 0; round < settings.rounds; ++round) {
        for (const auto& example : examples) {
            const bool wrong = !example.move_correct;
            /* 共謀を避けるため、最新・過去世代の説明者の選択と全検証済み案で評価者を学習する */
            const auto train_on = [&](const std::size_t chosen) {
                if (chosen < example.options.size())
                    logistic_step(result.critic, example.options[chosen].features, wrong, settings.learning_rate);
            };
            train_on(choose_evidence(result.explainer, example.options));
            for (const auto& old : result.explainer_history)
                train_on(choose_evidence(old, example.options));
            for (std::size_t i = 0; i < example.options.size(); ++i) {
                if (example.options[i].verified)
                    train_on(i);
            }

            /* 説明者は softmax の期待勾配で、反証されにくい案を選ぶように更新する */
            std::vector<double> weight(example.options.size(), 0.0);
            double total = 0.0;
            for (std::size_t i = 0; i < example.options.size(); ++i) {
                if (!example.options[i].verified)
                    continue;
                weight[i] = std::exp(score(result.explainer, example.options[i].features));
                total += weight[i];
            }
            if (total <= 0.0 || !std::isfinite(total))
                continue;
            double baseline = 0.0;
            std::vector<double> mean(size, 0.0);
            std::vector<double> reward(example.options.size(), 0.0);
            for (std::size_t i = 0; i < example.options.size(); ++i) {
                if (weight[i] == 0.0)
                    continue;
                weight[i] /= total;
                reward[i] = 1.0 - refutation_probability(result.critic, example.options[i].features);
                baseline += weight[i] * reward[i];
                for (std::size_t k = 0; k < size; ++k)
                    mean[k] += weight[i] * example.options[i].features[k];
            }
            for (std::size_t i = 0; i < example.options.size(); ++i) {
                for (std::size_t k = 0; k < size; ++k)
                    result.explainer.weights[k] += settings.learning_rate * weight[i] * (reward[i] - baseline) *
                                                   (example.options[i].features[k] - mean[k]);
            }
        }
        if ((round + 1) % settings.snapshot_interval == 0)
            result.explainer_history.push_back(result.explainer);
    }
    return result;
}

/*
{
  "責務": { "distill_sample": "候補の差戻し履歴を2つの教師ラベルにする" },
  "引数": { "record": "記録", "attempt": "候補番号", "features": "特徴量" },
  "戻り値": { "sample": "学習例" }
}
*/
DistillSample distill_sample(const CaseRecord& record, const std::size_t attempt, std::vector<double> features) {
    if (attempt >= record.candidates.size())
        throw std::invalid_argument("attempt out of range");
    DistillSample sample{std::move(features), false, false};
    for (const auto& remand : record.remands) {
        if (remand.attempt != attempt)
            continue;
        if (remand.kind == Verdict::move_remand)
            sample.move_remanded = true;
        else
            sample.explanation_remanded = true;
    }
    return sample;
}

/*
{
  "責務": { "FastCourt::decide": "2つの頭の確率から判断する" },
  "引数": { "features": "特徴量" },
  "戻り値": { "decision": "判断" }
}
*/
FastDecision FastCourt::decide(const std::vector<double>& features) const {
    const double move = refutation_probability(move_head, features);
    if (move >= remand_above)
        return FastDecision::move_remand;
    if (move < accept_below && refutation_probability(explanation_head, features) < accept_below)
        return FastDecision::accept;
    return FastDecision::escalate;
}

/*
{
  "責務": { "distill_fast_court": "2つのロジスティック回帰を学習する" },
  "引数": { "samples": "学習例", "rounds": "回数", "learning_rate": "学習率" },
  "戻り値": { "court": "Fast Court" }
}
*/
FastCourt distill_fast_court(const std::vector<DistillSample>& samples, const std::size_t rounds,
                             const double learning_rate) {
    if (samples.empty() || !std::isfinite(learning_rate) || learning_rate <= 0.0)
        throw std::invalid_argument("invalid distillation input");
    const std::size_t size = samples.front().features.size();
    for (const auto& sample : samples)
        check_features(sample.features, size);
    FastCourt court;
    court.move_head.weights.assign(size, 0.0);
    court.explanation_head.weights.assign(size, 0.0);
    for (std::size_t round = 0; round < rounds; ++round) {
        for (const auto& sample : samples) {
            logistic_step(court.move_head, sample.features, sample.move_remanded, learning_rate);
            logistic_step(court.explanation_head, sample.features, sample.explanation_remanded, learning_rate);
        }
    }
    return court;
}

/*
{
  "責務": { "measure_gap": "Fast Court の誤りを数える" },
  "引数": { "court": "Fast Court", "samples": "評価例" },
  "戻り値": { "gap": "指標" }
}
*/
FastCourtGap measure_gap(const FastCourt& court, const std::vector<DistillSample>& samples) {
    FastCourtGap gap;
    for (const auto& sample : samples) {
        ++gap.total;
        const FastDecision decision = court.decide(sample.features);
        if (decision == FastDecision::escalate)
            ++gap.escalated;
        else if (decision == FastDecision::accept && sample.move_remanded)
            ++gap.false_accept;
        else if (decision == FastDecision::move_remand && !sample.move_remanded)
            ++gap.false_remand;
    }
    return gap;
}

} /* namespace kadoka::court */
