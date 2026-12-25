#include "kadoka/learned_world_model/unroll.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace kadoka::learned_world_model {

namespace {

// {
//   責務: [all_finite: 値の列がすべて有限かを返す],
//   引数: [values: 値の列],
//   戻り値: [result: すべて有限なら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool all_finite(std::span<const double> values) {
    return std::all_of(values.begin(), values.end(), [](double v) { return std::isfinite(v); });
}

// {
//   責務: [validate_step: 1手分の記録が次元と値の条件を満たすことを検証する],
//   処理: [1: 観測と訪問回数の長さを検証する] [2: 行動の範囲を検証する] [3: 値の有限性、訪問回数の非負と和が正であることを検証する],
//   引数: [step: 検証する記録] [shape: 次元の定義],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [条件を満たさなければ invalid_argument]
// }
void validate_step(const TrajectoryStep& step, const RawModelShape& shape) {
    if (step.observation.size() != shape.observation_dim || step.visit_counts.size() != shape.policy_size)
        throw std::invalid_argument("trajectory step size mismatch");
    if (step.action >= shape.action_count)
        throw std::invalid_argument("trajectory action is out of range");
    if (!all_finite(step.observation) || !all_finite(step.visit_counts) || !std::isfinite(step.reward))
        throw std::invalid_argument("trajectory contains a non-finite value");
    if (std::any_of(step.visit_counts.begin(), step.visit_counts.end(), [](double v) { return v < 0.0; }) ||
        std::accumulate(step.visit_counts.begin(), step.visit_counts.end(), 0.0) <= 0.0)
        throw std::invalid_argument("visit_counts must be non-negative with a positive sum");
}

// {
//   責務: [return_from: 指定局面から終局までの reward の和を、その局面の手番視点で返す],
//   処理: [1: 同じ手番の reward は足し、相手の reward は引く],
//   引数: [trajectory: 記録] [position: 局面の添字（手数未満）],
//   戻り値: [value: 割引なしの和],
//   副作用: [なし],
//   エラー: [なし]
// }
double return_from(const Trajectory& trajectory, std::size_t position) {
    const int to_play = trajectory.steps[position].to_play;
    double value = 0.0;
    for (std::size_t i = position; i < trajectory.steps.size(); ++i) {
        const TrajectoryStep& step = trajectory.steps[i];
        value += step.to_play == to_play ? step.reward : -step.reward;
    }
    return value;
}

// {
//   責務: [cross_entropy: 教師分布と logit の交差エントロピーを返す],
//   処理: [1: 最大値を引いて log-sum-exp を安定に計算する] [2: 教師確率で重み付けして足す],
//   引数: [logits: 予測の logit（空でない）] [target: 教師分布（同じ長さ）],
//   戻り値: [loss: 交差エントロピー],
//   副作用: [なし],
//   エラー: [なし]
// }
double cross_entropy(std::span<const double> logits, std::span<const double> target) {
    const double max_logit = *std::max_element(logits.begin(), logits.end());
    double sum = 0.0;
    for (const double logit : logits)
        sum += std::exp(logit - max_logit);
    const double log_sum = max_logit + std::log(sum);
    double loss = 0.0;
    for (std::size_t i = 0; i < logits.size(); ++i)
        loss += target[i] * (log_sum - logits[i]);
    return loss;
}

} // namespace

// {
//   責務: [ReplayBuffer: 次元と上限を指定して空の replay を作る],
//   引数: [shape: 次元の定義] [capacity: 対局数の上限],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [capacity が0、または shape に0の項目があれば invalid_argument]
// }
ReplayBuffer::ReplayBuffer(RawModelShape shape, std::size_t capacity) : shape_(shape), capacity_(capacity) {
    if (capacity_ == 0 || shape_.observation_dim == 0 || shape_.latent_dim == 0 || shape_.action_count == 0 ||
        shape_.policy_size == 0)
        throw std::invalid_argument("ReplayBuffer requires positive capacity and shape");
}

// {
//   責務: [add: 1対局を追加する],
//   処理: [1: 記録を検証する] [2: 末尾に加える] [3: 上限を超えたら最古の対局を捨てる],
//   引数: [trajectory: 終局までの記録],
//   戻り値: [なし],
//   副作用: [保持する対局が変わる],
//   エラー: [記録が不正なら invalid_argument]
// }
void ReplayBuffer::add(Trajectory trajectory) {
    if (trajectory.steps.empty())
        throw std::invalid_argument("trajectory is empty");
    for (const TrajectoryStep& step : trajectory.steps)
        validate_step(step, shape_);
    const std::size_t added = trajectory.steps.size();
    games_.push_back(std::move(trajectory));
    position_count_ += added;
    if (games_.size() > capacity_) {
        position_count_ -= games_.front().steps.size();
        games_.pop_front();
    }
}

// {
//   責務: [game_count: 保持する対局数を返す],
//   引数: [なし],
//   戻り値: [count: 対局数],
//   副作用: [なし],
//   エラー: [なし]
// }
std::size_t ReplayBuffer::game_count() const noexcept {
    return games_.size();
}

// {
//   責務: [position_count: 保持する局面の総数を返す],
//   引数: [なし],
//   戻り値: [count: 局面数],
//   副作用: [なし],
//   エラー: [なし]
// }
std::size_t ReplayBuffer::position_count() const noexcept {
    return position_count_;
}

// {
//   責務: [locate: 通し番号を対局と局面の添字に変える],
//   処理: [1: 古い対局から局面数を引いていく],
//   引数: [index: 通し番号],
//   戻り値: [location: 対局と局面の添字],
//   副作用: [なし],
//   エラー: [範囲外は invalid_argument]
// }
ReplayLocation ReplayBuffer::locate(std::size_t index) const {
    if (index >= position_count_)
        throw std::invalid_argument("replay index is out of range");
    std::size_t game = 0;
    while (index >= games_[game].steps.size()) {
        index -= games_[game].steps.size();
        ++game;
    }
    return {game, index};
}

// {
//   責務: [game: 指定した対局の記録を返す],
//   引数: [index: 古い順の対局の添字],
//   戻り値: [trajectory: 記録の参照],
//   副作用: [なし],
//   エラー: [範囲外は invalid_argument]
// }
const Trajectory& ReplayBuffer::game(std::size_t index) const {
    if (index >= games_.size())
        throw std::invalid_argument("replay game is out of range");
    return games_[index];
}

// {
//   責務: [make_unroll_sample: 開始局面から K 段の行動列と教師値を作る],
//   処理: [1: 各段の value を終局までの reward の和にする] [2: policy を訪問分布にする] [3: 終局後の段は value と reward を0、policy なしにする],
//   引数: [trajectory: 記録] [position: 開始局面の添字] [unroll_steps: 段数 K] [absorbing_action: 終局後の行動],
//   戻り値: [sample: unroll の入力と教師値],
//   副作用: [なし],
//   エラー: [position が範囲外、または訪問回数の和が正でなければ invalid_argument]
// }
UnrollSample make_unroll_sample(const Trajectory& trajectory, std::size_t position, std::size_t unroll_steps,
                                std::size_t absorbing_action) {
    const std::size_t length = trajectory.steps.size();
    if (position >= length)
        throw std::invalid_argument("position is out of range");

    UnrollSample sample;
    sample.observation = trajectory.steps[position].observation;
    for (std::size_t k = 0; k <= unroll_steps; ++k) {
        const std::size_t index = position + k;
        UnrollTarget target;
        if (k > 0 && index - 1 < length)
            target.reward = trajectory.steps[index - 1].reward;
        if (index < length) {
            target.value = return_from(trajectory, index);
            target.policy = trajectory.steps[index].visit_counts;
            const double total = std::accumulate(target.policy.begin(), target.policy.end(), 0.0);
            if (!(total > 0.0))
                throw std::invalid_argument("visit_counts must have a positive sum");
            for (double& p : target.policy)
                p /= total;
            target.has_policy = true;
        }
        sample.targets.push_back(std::move(target));
        if (k < unroll_steps)
            sample.actions.push_back(index < length ? trajectory.steps[index].action : absorbing_action);
    }
    return sample;
}

// {
//   責務: [unroll_model: 観測と行動列で Raw Model を展開する],
//   処理: [1: 初期推論を行う] [2: 行動ごとに再帰推論を行い、潜在状態を引き継ぐ],
//   引数: [model: 合成済みモデル] [observation: 開始局面の観測] [actions: 行動列],
//   戻り値: [predictions: 行動数+1 個の出力],
//   副作用: [なし],
//   エラー: [RawModel の検証に失敗すれば invalid_argument]
// }
std::vector<UnrollPrediction> unroll_model(const RawModel& model, std::span<const double> observation,
                                           std::span<const std::size_t> actions) {
    RawModel::InitialOutput initial = model.initial_inference(observation);
    Latent latent = std::move(initial.latent);
    std::vector<UnrollPrediction> predictions;
    predictions.push_back({0.0, std::move(static_cast<PredictionOutput&>(initial))});
    for (const std::size_t action : actions) {
        RawModel::RecurrentOutput next = model.recurrent_inference(latent, action);
        latent = std::move(next.next_latent);
        predictions.push_back({next.reward, std::move(next.prediction)});
    }
    return predictions;
}

// {
//   責務: [unroll_loss: 予測と教師値から損失値を計算する],
//   処理: [1: 段ごとの重み付き損失を作る] [2: 段0はそのまま、段1以降の和は 1/K 倍する],
//   引数: [predictions: 各段の出力] [targets: 各段の教師値] [weights: 損失の重み],
//   戻り値: [loss: 損失値],
//   副作用: [なし],
//   エラー: [段数や policy の長さの不一致、空の入力は invalid_argument]
// }
double unroll_loss(std::span<const UnrollPrediction> predictions, std::span<const UnrollTarget> targets,
                   const LossWeights& weights) {
    if (predictions.empty() || predictions.size() != targets.size())
        throw std::invalid_argument("predictions and targets must have the same non-zero size");

    double initial = 0.0;
    double recurrent = 0.0;
    for (std::size_t k = 0; k < targets.size(); ++k) {
        const PredictionOutput& output = predictions[k].prediction;
        const UnrollTarget& target = targets[k];
        const double value_error = output.value - target.value;
        double loss = weights.value * value_error * value_error;
        if (target.has_policy) {
            if (output.policy_logits.empty() || output.policy_logits.size() != target.policy.size())
                throw std::invalid_argument("policy size mismatch");
            loss += weights.policy * cross_entropy(output.policy_logits, target.policy);
        }
        if (k == 0) {
            initial = loss;
        } else {
            const double reward_error = predictions[k].reward - target.reward;
            recurrent += loss + weights.reward * reward_error * reward_error;
        }
    }
    if (targets.size() == 1)
        return initial;
    return initial + recurrent / static_cast<double>(targets.size() - 1);
}

} // namespace kadoka::learned_world_model
