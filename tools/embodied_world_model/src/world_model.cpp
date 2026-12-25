#include "kadoka/embodied/world_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::embodied {

namespace {

constexpr double kEpsilon = 1e-12;

/*
{
  "責務": {
    "require_finite": "値が有限であることを確認する"
  },
  "処理": [
    "有限でなければ例外を送出する"
  ],
  "引数": {
    "value": "確認する値",
    "message": "例外の文言"
  },
  "戻り値": {},
  "エラー": {
    "非有限なら std": ":invalid_argument"
  },
  "副作用": {}
}
*/
void require_finite(const double value, const char* message) {
    if (!std::isfinite(value))
        throw std::invalid_argument(message);
}

/*
{
  "責務": {
    "require_finite_vector": "ベクトルの全要素が有限であることを確認する"
  },
  "処理": [
    "各要素を確認し、非有限があれば例外を送出する"
  ],
  "引数": {
    "values": "確認するベクトル",
    "message": "例外の文言"
  },
  "戻り値": {},
  "エラー": {
    "非有限要素があれば std": ":invalid_argument"
  },
  "副作用": {}
}
*/
void require_finite_vector(const std::vector<double>& values, const char* message) {
    for (const double value : values)
        require_finite(value, message);
}

/*
{
  "責務": {
    "sigmoid": "実数を (0,1) の確率へ写す"
  },
  "処理": [
    "1 / (1 + exp(-x)) を計算する"
  ],
  "引数": {
    "x": "実数"
  },
  "戻り値": {
    "double": "確率"
  },
  "エラー": {},
  "副作用": {}
}
*/
double sigmoid(const double x) {
    return 1.0 / (1.0 + std::exp(-x));
}

/*
{
  "責務": {
    "next_unit": "0,1) の一様乱数を得る（処理系に依存しない変換）"
  },
  "処理": [
    "0,1) へ写す"
  ],
  "引数": {
    "rng": "乱数生成器"
  },
  "戻り値": [
    "0,1) の一様乱数"
  ],
  "エラー": {},
  "副作用": [
    "rng の状態を進める"
  ]
}
*/
double next_unit(std::mt19937_64& rng) {
    return static_cast<double>(rng() >> 11) * (1.0 / 9007199254740992.0);
}

/*
{
  "責務": {
    "init_uniform": "-scale, scale"
  },
  "処理": [
    "各要素を乱数から決める"
  ],
  "引数": {
    "values": "埋める先",
    "scale": "振幅",
    "rng": "乱数生成器"
  },
  "戻り値": {},
  "エラー": {},
  "副作用": [
    "values と rng を変更する"
  ]
}
*/
void init_uniform(std::vector<double>& values, const double scale, std::mt19937_64& rng) {
    for (double& value : values)
        value = (2.0 * next_unit(rng) - 1.0) * scale;
}

/*
{
  "責務": {
    "softmax": "logits を確率分布へ変換する"
  },
  "処理": [
    "最大値を引いて指数を取る",
    "合計で割る"
  ],
  "引数": {
    "logits": "行動の対数尤度"
  },
  "戻り値": {
    "std": ":vector<double>: 合計1の確率"
  },
  "エラー": {},
  "副作用": {}
}
*/
std::vector<double> softmax(const std::vector<double>& logits) {
    std::vector<double> probabilities(logits.size(), 0.0);
    if (logits.empty())
        return probabilities;
    const double maximum = *std::max_element(logits.begin(), logits.end());
    double total = 0.0;
    for (std::size_t i = 0; i < logits.size(); ++i) {
        probabilities[i] = std::exp(logits[i] - maximum);
        total += probabilities[i];
    }
    for (double& probability : probabilities)
        probability /= total;
    return probabilities;
}

/*
{
  "責務": {
    "check_observation": "観測次元と有限性を確認する"
  },
  "処理": [
    "次元が一致するか確認する",
    "全要素が有限か確認する"
  ],
  "引数": {
    "observation": "観測",
    "expected": "期待次元"
  },
  "戻り値": {},
  "エラー": {
    "不一致または非有限は std": ":invalid_argument"
  },
  "副作用": {}
}
*/
void check_observation(const std::vector<double>& observation, const std::size_t expected) {
    if (observation.size() != expected)
        throw std::invalid_argument("observation dimension mismatch");
    require_finite_vector(observation, "observation must be finite");
}

/*
{
  "責務": {
    "check_latent": "潜在状態の次元を確認する"
  },
  "処理": [
    "次元が一致するか確認する",
    "全要素が有限か確認する"
  ],
  "引数": {
    "latent": "潜在状態",
    "expected": "期待次元"
  },
  "戻り値": {},
  "エラー": {
    "不一致または非有限は std": ":invalid_argument"
  },
  "副作用": {}
}
*/
void check_latent(const std::vector<double>& latent, const std::size_t expected) {
    if (latent.size() != expected)
        throw std::invalid_argument("latent dimension mismatch");
    require_finite_vector(latent, "latent must be finite");
}

/*
{
  "責務": {
    "check_action": "行動indexが範囲内か確認する"
  },
  "処理": [
    "action_count 未満か確認する"
  ],
  "引数": {
    "action": "行動index",
    "action_count": "行動数"
  },
  "戻り値": {},
  "エラー": {
    "範囲外は std": ":invalid_argument"
  },
  "副作用": {}
}
*/
void check_action(const std::size_t action, const std::size_t action_count) {
    if (action >= action_count)
        throw std::invalid_argument("action index out of range");
}

/*
{
  "責務": {
    "check_transition": "実遷移の寸法・行動・有限性を確認する"
  },
  "処理": [
    "観測と次観測の次元を確認する",
    "行動indexを確認する",
    "報酬の有限性を確認する"
  ],
  "引数": {
    "transition": "実遷移",
    "observation_dim": "観測次元",
    "action_count": "行動数"
  },
  "戻り値": {},
  "エラー": {
    "不正な遷移は std": ":invalid_argument"
  },
  "副作用": {}
}
*/
void check_transition(const Transition& transition, const std::size_t observation_dim, const std::size_t action_count) {
    check_observation(transition.observation, observation_dim);
    check_observation(transition.next_observation, observation_dim);
    check_action(transition.action, action_count);
    require_finite(transition.reward, "reward must be finite");
}

/*
{
  "責務": {
    "make_gradient": "指定寸法の 0 初期化済み勾配を作る"
  },
  "処理": [
    "各パラメータ群を寸法どおり 0 で確保する"
  ],
  "引数": {
    "latent_dim": "潜在次元",
    "action_count": "行動数"
  },
  "戻り値": {
    "Gradient": "0 初期化済みの勾配"
  },
  "エラー": {},
  "副作用": {}
}
*/
Gradient make_gradient(const std::size_t latent_dim, const std::size_t action_count) {
    Gradient gradient;
    gradient.dynamics.assign(latent_dim * latent_dim, 0.0);
    gradient.action_embedding.assign(action_count * latent_dim, 0.0);
    gradient.legal_weight.assign(action_count * latent_dim, 0.0);
    gradient.legal_bias.assign(action_count, 0.0);
    gradient.terminal_weight.assign(latent_dim, 0.0);
    gradient.reward_weight.assign(latent_dim, 0.0);
    gradient.policy_weight.assign(action_count * latent_dim, 0.0);
    gradient.policy_bias.assign(action_count, 0.0);
    return gradient;
}

/*
{
  "責務": {
    "require_same": "2つの寸法が一致することを確認する"
  },
  "処理": [
    "一致しなければ例外を送出する"
  ],
  "引数": {
    "left": "寸法",
    "right": "寸法",
    "message": "例外の文言"
  },
  "戻り値": {},
  "エラー": {
    "不一致は std": ":invalid_argument"
  },
  "副作用": {}
}
*/
void require_same(const std::size_t left, const std::size_t right, const char* message) {
    if (left != right)
        throw std::invalid_argument(message);
}

/*
{
  "責務": {
    "validate_profile": "計算上限が実行可能な正の値か確認する"
  },
  "処理": [
    "各上限が1以上か確認する"
  ],
  "引数": {
    "profile": "確認する profile"
  },
  "戻り値": {},
  "エラー": {
    "0 の上限があれば std": ":invalid_argument"
  },
  "副作用": {}
}
*/
void validate_profile(const ComputeProfile& profile) {
    if (profile.latent_dim == 0 || profile.max_rollout == 0 || profile.max_batch == 0 || profile.ensemble_size == 0 ||
        profile.top_k_actions == 0)
        throw std::invalid_argument("compute profile limits must be positive");
}

} /* namespace */

/*
{
  "責務": {
    "standard_profile": "GTX1080 Standard 向けの計算上限を返す"
  },
  "処理": [
    "提案値を組み立てて返す"
  ],
  "引数": {},
  "戻り値": {
    "ComputeProfile": "Standard profile"
  },
  "エラー": {},
  "副作用": {}
}
*/
ComputeProfile standard_profile() {
    return ComputeProfile{"gtx1080_standard", 32, 4, 64, 3, 8};
}

/*
{
  "責務": {
    "strong_profile": "Strong / Experimental 向けの計算上限を返す"
  },
  "処理": [
    "提案値を組み立てて返す"
  ],
  "引数": {},
  "戻り値": {
    "ComputeProfile": "Strong profile"
  },
  "エラー": {},
  "副作用": {}
}
*/
ComputeProfile strong_profile() {
    return ComputeProfile{"strong_experimental", 128, 8, 256, 5, 16};
}

/*
{
  "責務": {
    "clamp_profile": "要求された計算上限を、profile の上限以内に切り詰める"
  },
  "処理": [
    "各上限値を min で制限する",
    "名前は要求側の名前を保持する"
  ],
  "引数": {
    "requested": "要求値",
    "limit": "上限を与える profile"
  },
  "戻り値": {
    "ComputeProfile": "上限内に収まった値"
  },
  "エラー": {},
  "副作用": {}
}
*/
ComputeProfile clamp_profile(const ComputeProfile& requested, const ComputeProfile& limit) {
    ComputeProfile clamped = requested;
    clamped.latent_dim = std::min(requested.latent_dim, limit.latent_dim);
    clamped.max_rollout = std::min(requested.max_rollout, limit.max_rollout);
    clamped.max_batch = std::min(requested.max_batch, limit.max_batch);
    clamped.ensemble_size = std::min(requested.ensemble_size, limit.ensemble_size);
    clamped.top_k_actions = std::min(requested.top_k_actions, limit.top_k_actions);
    return clamped;
}

/*
{
  "責務": {
    "LatentWorldModel": "LatentWorldModel を構築する"
  },
  "処理": [
    "設定と profile を検査する",
    "encoder を config.seed から初期化する",
    "dynamics と head を member 用 seed から初期化する"
  ],
  "引数": {
    "config": "寸法・学習率・seed・計算上限",
    "member_index": "ensemble 内の番号"
  },
  "戻り値": {},
  "エラー": {
    "寸法・学習率・profile が不正なら std": ":invalid_argument"
  },
  "副作用": {}
}
*/
LatentWorldModel::LatentWorldModel(const ModelConfig& config, const std::size_t member_index)
    : config_(config), latent_dim_(config.profile.latent_dim) {
    if (config.observation_dim == 0 || config.action_count == 0)
        throw std::invalid_argument("observation_dim and action_count must be positive");
    if (!std::isfinite(config.learning_rate) || config.learning_rate <= 0.0)
        throw std::invalid_argument("learning_rate must be positive and finite");
    validate_profile(config.profile);

    const std::size_t D = latent_dim_;
    const std::size_t N = config.action_count;

    /* encoder は全 member で共有するため config.seed から作る（予測の分散を dynamics の差だけにする）。 */
    std::mt19937_64 encoder_rng(config.seed);
    encoder_.assign(D * config.observation_dim, 0.0);
    init_uniform(encoder_, 1.0 / std::sqrt(static_cast<double>(config.observation_dim)), encoder_rng);

    /* dynamics と head は member ごとに別 seed から作る。 */
    member_seed_ = config.seed + 1000003ULL * (static_cast<std::uint64_t>(member_index) + 1ULL);
    std::mt19937_64 rng(member_seed_);
    const double scale = 1.0 / std::sqrt(static_cast<double>(D));
    dynamics_.assign(D * D, 0.0);
    init_uniform(dynamics_, scale, rng);
    action_embedding_.assign(N * D, 0.0);
    init_uniform(action_embedding_, scale, rng);
    legal_weight_.assign(N * D, 0.0);
    init_uniform(legal_weight_, scale, rng);
    legal_bias_.assign(N, 0.0);
    terminal_weight_.assign(D, 0.0);
    init_uniform(terminal_weight_, scale, rng);
    reward_weight_.assign(D, 0.0);
    init_uniform(reward_weight_, scale, rng);
    policy_weight_.assign(N * D, 0.0);
    init_uniform(policy_weight_, scale, rng);
    policy_bias_.assign(N, 0.0);
}

/*
{
  "責務": {
    "encode": "観測特徴量を潜在表現へ写す"
  },
  "処理": [
    "観測の次元と有限性を確認する",
    "固定射影 P と観測の積を tanh に通す",
    "推論回数を数える"
  ],
  "引数": {
    "observation": "観測特徴量（observation_dim 個）"
  },
  "戻り値": {
    "std": ":vector<double>: latent（latent_dim 個）"
  },
  "エラー": {
    "次元不一致・非有限値は std": ":invalid_argument"
  },
  "副作用": [
    "meter の推論回数を増やす"
  ]
}
*/
std::vector<double> LatentWorldModel::encode(const std::vector<double>& observation) const {
    check_observation(observation, config_.observation_dim);
    ++meter_.inference_calls;
    std::vector<double> latent(latent_dim_, 0.0);
    for (std::size_t i = 0; i < latent_dim_; ++i) {
        double sum = 0.0;
        for (std::size_t j = 0; j < config_.observation_dim; ++j)
            sum += encoder_[i * config_.observation_dim + j] * observation[j];
        latent[i] = std::tanh(sum);
    }
    return latent;
}

/*
{
  "責務": {
    "next_latent": "潜在状態と行動から次の潜在状態を予測する"
  },
  "処理": [
    "次元と行動indexを確認する",
    "a",
    "推論回数を数える"
  ],
  "引数": {
    "latent": "現在の潜在状態",
    "action": "行動index"
  },
  "戻り値": {
    "std": ":vector<double>: 予測した次の latent"
  },
  "エラー": {
    "次元不一致・行動indexが範囲外は std": ":invalid_argument"
  },
  "副作用": [
    "meter の推論回数を増やす"
  ]
}
*/
std::vector<double> LatentWorldModel::next_latent(const std::vector<double>& latent, const std::size_t action) const {
    check_latent(latent, latent_dim_);
    check_action(action, config_.action_count);
    ++meter_.inference_calls;
    std::vector<double> next(latent_dim_, 0.0);
    for (std::size_t i = 0; i < latent_dim_; ++i) {
        double sum = action_embedding_[action * latent_dim_ + i];
        for (std::size_t j = 0; j < latent_dim_; ++j)
            sum += dynamics_[i * latent_dim_ + j] * latent[j];
        next[i] = std::tanh(sum);
    }
    return next;
}

/*
{
  "責務": {
    "legal_probability": "潜在状態で行動が合法である確率を返す"
  },
  "処理": [
    "次元と行動indexを確認する",
    "a",
    "a",
    "推論回数を数える"
  ],
  "引数": {
    "latent": "潜在状態",
    "action": "行動index"
  },
  "戻り値": {
    "double": "0以上1以下の合法確率"
  },
  "エラー": {
    "次元不一致・行動indexが範囲外は std": ":invalid_argument"
  },
  "副作用": [
    "meter の推論回数を増やす"
  ]
}
*/
double LatentWorldModel::legal_probability(const std::vector<double>& latent, const std::size_t action) const {
    check_latent(latent, latent_dim_);
    check_action(action, config_.action_count);
    ++meter_.inference_calls;
    double sum = legal_bias_[action];
    for (std::size_t j = 0; j < latent_dim_; ++j)
        sum += legal_weight_[action * latent_dim_ + j] * latent[j];
    return sigmoid(sum);
}

/*
{
  "責務": {
    "terminal_probability": "潜在状態が終局である確率を返す"
  },
  "処理": [
    "次元を確認する",
    "sigmoid(T・z + tb) を計算する",
    "推論回数を数える"
  ],
  "引数": {
    "latent": "潜在状態"
  },
  "戻り値": {
    "double": "0以上1以下の終局確率"
  },
  "エラー": {
    "次元不一致は std": ":invalid_argument"
  },
  "副作用": [
    "meter の推論回数を増やす"
  ]
}
*/
double LatentWorldModel::terminal_probability(const std::vector<double>& latent) const {
    check_latent(latent, latent_dim_);
    ++meter_.inference_calls;
    double sum = terminal_bias_;
    for (std::size_t j = 0; j < latent_dim_; ++j)
        sum += terminal_weight_[j] * latent[j];
    return sigmoid(sum);
}

/*
{
  "責務": {
    "reward": "潜在状態の即時報酬（outcome）を予測する"
  },
  "処理": [
    "次元を確認する",
    "R・z + rb を計算する",
    "推論回数を数える"
  ],
  "引数": {
    "latent": "潜在状態"
  },
  "戻り値": {
    "double": "予測報酬"
  },
  "エラー": {
    "次元不一致は std": ":invalid_argument"
  },
  "副作用": [
    "meter の推論回数を増やす"
  ]
}
*/
double LatentWorldModel::reward(const std::vector<double>& latent) const {
    check_latent(latent, latent_dim_);
    ++meter_.inference_calls;
    double sum = reward_bias_;
    for (std::size_t j = 0; j < latent_dim_; ++j)
        sum += reward_weight_[j] * latent[j];
    return sum;
}

/*
{
  "責務": {
    "policy_probabilities": "潜在状態での行動提案の確率分布を返す"
  },
  "処理": [
    "次元を確認する",
    "Q z + qb の softmax を計算する",
    "推論回数を数える"
  ],
  "引数": {
    "latent": "潜在状態"
  },
  "戻り値": {
    "std": ":vector<double>: 行動数分の確率（合計1）"
  },
  "エラー": {
    "次元不一致は std": ":invalid_argument"
  },
  "副作用": [
    "meter の推論回数を増やす"
  ]
}
*/
std::vector<double> LatentWorldModel::policy_probabilities(const std::vector<double>& latent) const {
    check_latent(latent, latent_dim_);
    ++meter_.inference_calls;
    std::vector<double> logits(config_.action_count, 0.0);
    for (std::size_t a = 0; a < config_.action_count; ++a) {
        double sum = policy_bias_[a];
        for (std::size_t j = 0; j < latent_dim_; ++j)
            sum += policy_weight_[a * latent_dim_ + j] * latent[j];
        logits[a] = sum;
    }
    return softmax(logits);
}

/*
{
  "責務": {
    "accumulate": "1件の実遷移から勾配を g へ加算し、損失を返す"
  },
  "処理": [
    "遷移を検査する",
    "合法性 head の勾配を全遷移で加算する",
    "合法な遷移だけ dynamics・終局・報酬・行動提案の勾配を加算する"
  ],
  "引数": {
    "transition": "実遷移",
    "gradient": "加算先の勾配"
  },
  "戻り値": {
    "double": "この遷移の損失の合計"
  },
  "エラー": {
    "不正な遷移は std": ":invalid_argument"
  },
  "副作用": [
    "gradient の要素と samples を変更する"
  ]
}
*/
double LatentWorldModel::accumulate(const Transition& transition, Gradient& gradient) const {
    check_transition(transition, config_.observation_dim, config_.action_count);
    const std::size_t D = latent_dim_;
    const std::size_t a = transition.action;
    const std::vector<double> z = encode(transition.observation);
    const double legal_target = transition.legal ? 1.0 : 0.0;
    double loss = 0.0;

    /* 合法性 head: 失敗した行動も含めて全件から学ぶ。 */
    const double legal_raw = legal_probability(z, a);
    const double legal_p = std::clamp(legal_raw, kEpsilon, 1.0 - kEpsilon);
    loss += -(legal_target * std::log(legal_p) + (1.0 - legal_target) * std::log(1.0 - legal_p));
    const double legal_grad = legal_raw - legal_target;
    for (std::size_t j = 0; j < D; ++j)
        gradient.legal_weight[a * D + j] += legal_grad * z[j];
    gradient.legal_bias[a] += legal_grad;

    /* 合法だった遷移だけ、次状態に関する dynamics・終局・報酬・行動提案を学ぶ（非合法手は次状態が存在しない）。 */
    if (transition.legal) {
        const std::vector<double> target = encode(transition.next_observation);

        /* dynamics: tanh(A z + M[a]) を encoder の次状態へ近づける。 */
        std::vector<double> predicted(D, 0.0);
        for (std::size_t i = 0; i < D; ++i) {
            double sum = action_embedding_[a * D + i];
            for (std::size_t j = 0; j < D; ++j)
                sum += dynamics_[i * D + j] * z[j];
            predicted[i] = std::tanh(sum);
        }
        for (std::size_t i = 0; i < D; ++i) {
            const double diff = predicted[i] - target[i];
            loss += diff * diff / static_cast<double>(D);
            const double pre_grad = 2.0 * diff / static_cast<double>(D) * (1.0 - predicted[i] * predicted[i]);
            for (std::size_t j = 0; j < D; ++j)
                gradient.dynamics[i * D + j] += pre_grad * z[j];
            gradient.action_embedding[a * D + i] += pre_grad;
        }

        /* 終局 head（次状態の潜在表現から判定する）。 */
        const double terminal_target = transition.terminal ? 1.0 : 0.0;
        const double terminal_p = std::clamp(terminal_probability(target), kEpsilon, 1.0 - kEpsilon);
        loss += -(terminal_target * std::log(terminal_p) + (1.0 - terminal_target) * std::log(1.0 - terminal_p));
        const double terminal_grad = terminal_probability(target) - terminal_target;
        for (std::size_t j = 0; j < D; ++j)
            gradient.terminal_weight[j] += terminal_grad * target[j];
        gradient.terminal_bias += terminal_grad;

        /* 報酬 head（outcome）。 */
        const double reward_error = reward(target) - transition.reward;
        loss += reward_error * reward_error;
        for (std::size_t j = 0; j < D; ++j)
            gradient.reward_weight[j] += 2.0 * reward_error * target[j];
        gradient.reward_bias += 2.0 * reward_error;

        /* 行動提案: 実際に合法だった行動の対数尤度を上げる。 */
        const std::vector<double> probabilities = policy_probabilities(z);
        loss += -std::log(std::max(probabilities[a], kEpsilon));
        for (std::size_t k = 0; k < config_.action_count; ++k) {
            const double grad = probabilities[k] - (k == a ? 1.0 : 0.0);
            for (std::size_t j = 0; j < D; ++j)
                gradient.policy_weight[k * D + j] += grad * z[j];
            gradient.policy_bias[k] += grad;
        }
    }

    ++gradient.samples;
    return loss;
}

/*
{
  "責務": {
    "apply": "集めた勾配の平均を学習率で適用する"
  },
  "処理": [
    "件数が 0 なら何もしない",
    "学習率を件数で割った係数で各パラメータを減らす",
    "更新回数を数える"
  ],
  "引数": {
    "gradient": "集めた勾配",
    "learning_rate": "学習率"
  },
  "戻り値": {},
  "エラー": {},
  "副作用": [
    "パラメータと meter の更新回数を変更する"
  ]
}
*/
void LatentWorldModel::apply(const Gradient& gradient, const double learning_rate) {
    if (gradient.samples == 0)
        return;
    const double scale = learning_rate / static_cast<double>(gradient.samples);
    for (std::size_t i = 0; i < dynamics_.size(); ++i)
        dynamics_[i] -= scale * gradient.dynamics[i];
    for (std::size_t i = 0; i < action_embedding_.size(); ++i)
        action_embedding_[i] -= scale * gradient.action_embedding[i];
    for (std::size_t i = 0; i < legal_weight_.size(); ++i)
        legal_weight_[i] -= scale * gradient.legal_weight[i];
    for (std::size_t i = 0; i < legal_bias_.size(); ++i)
        legal_bias_[i] -= scale * gradient.legal_bias[i];
    for (std::size_t i = 0; i < terminal_weight_.size(); ++i)
        terminal_weight_[i] -= scale * gradient.terminal_weight[i];
    terminal_bias_ -= scale * gradient.terminal_bias;
    for (std::size_t i = 0; i < reward_weight_.size(); ++i)
        reward_weight_[i] -= scale * gradient.reward_weight[i];
    reward_bias_ -= scale * gradient.reward_bias;
    for (std::size_t i = 0; i < policy_weight_.size(); ++i)
        policy_weight_[i] -= scale * gradient.policy_weight[i];
    for (std::size_t i = 0; i < policy_bias_.size(); ++i)
        policy_bias_[i] -= scale * gradient.policy_bias[i];
    ++meter_.update_steps;
}

/*
{
  "責務": {
    "train": "実遷移の集合で mini-batch SGD を行い、最後の epoch の平均損失を返す"
  },
  "処理": [
    "全遷移を検査する",
    "epoch ごとに seed 付きで並べ替える",
    "profile.max_batch 件ずつ勾配を集めて平均で更新する"
  ],
  "引数": {
    "transitions": "実遷移の集合",
    "epochs": "学習 epoch 数"
  },
  "戻り値": {
    "double": "最後の epoch の平均損失。遷移が空なら 0"
  },
  "エラー": {
    "不正な遷移は std": ":invalid_argument"
  },
  "副作用": [
    "パラメータと meter の更新回数を変更する"
  ]
}
*/
double LatentWorldModel::train(const std::vector<Transition>& transitions, const std::size_t epochs) {
    for (const Transition& transition : transitions)
        check_transition(transition, config_.observation_dim, config_.action_count);
    if (transitions.empty() || epochs == 0)
        return 0.0;

    const std::size_t batch = config_.profile.max_batch;
    double last_mean = 0.0;
    for (std::size_t epoch = 0; epoch < epochs; ++epoch) {
        std::vector<std::size_t> order(transitions.size());
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::mt19937_64 rng(member_seed_ + 7919ULL * (static_cast<std::uint64_t>(epoch) + 1ULL));
        for (std::size_t i = order.size() - 1; i > 0; --i) {
            const std::size_t j = static_cast<std::size_t>(next_unit(rng) * static_cast<double>(i + 1));
            std::swap(order[i], order[std::min(j, i)]);
        }

        double epoch_loss = 0.0;
        for (std::size_t start = 0; start < order.size(); start += batch) {
            Gradient gradient = make_gradient(latent_dim_, config_.action_count);
            const std::size_t end = std::min(order.size(), start + batch);
            for (std::size_t i = start; i < end; ++i)
                epoch_loss += accumulate(transitions[order[i]], gradient);
            apply(gradient, config_.learning_rate);
        }
        last_mean = epoch_loss / static_cast<double>(transitions.size());
    }
    return last_mean;
}

/*
{
  "責務": {
    "train_online": "1件の実遷移で即時に更新する（online model update）"
  },
  "処理": [
    "1件の勾配を集める",
    "学習率で更新する"
  ],
  "引数": {
    "transition": "実遷移"
  },
  "戻り値": {
    "double": "損失"
  },
  "エラー": {
    "不正な遷移は std": ":invalid_argument"
  },
  "副作用": [
    "パラメータと meter の更新回数を変更する"
  ]
}
*/
double LatentWorldModel::train_online(const Transition& transition) {
    Gradient gradient = make_gradient(latent_dim_, config_.action_count);
    const double loss = accumulate(transition, gradient);
    apply(gradient, config_.learning_rate);
    return loss;
}

/*
{
  "責務": {
    "transfer_from": "別ゲームのモデルから encoder と dynamics を引き継ぐ（cross-game transfer）"
  },
  "処理": [
    "寸法の一致を確認する",
    "encoder と dynamics を複写する",
    "行動埋め込みと head は seed から再初期化する"
  ],
  "引数": {
    "source": "転移元のモデル"
  },
  "戻り値": {},
  "エラー": {
    "latent_dim または observation_dim が一致しなければ std": ":invalid_argument"
  },
  "副作用": [
    "パラメータを変更する"
  ]
}
*/
void LatentWorldModel::transfer_from(const LatentWorldModel& source) {
    require_same(source.latent_dim_, latent_dim_, "latent_dim mismatch in transfer");
    require_same(source.config_.observation_dim, config_.observation_dim, "observation_dim mismatch in transfer");
    encoder_ = source.encoder_;
    dynamics_ = source.dynamics_;

    /* 行動と head は新しいゲームの定義に合わせて作り直す。 */
    std::mt19937_64 rng(member_seed_ + 424242ULL);
    const double scale = 1.0 / std::sqrt(static_cast<double>(latent_dim_));
    init_uniform(action_embedding_, scale, rng);
    init_uniform(legal_weight_, scale, rng);
    std::fill(legal_bias_.begin(), legal_bias_.end(), 0.0);
    init_uniform(terminal_weight_, scale, rng);
    terminal_bias_ = 0.0;
    init_uniform(reward_weight_, scale, rng);
    reward_bias_ = 0.0;
    init_uniform(policy_weight_, scale, rng);
    std::fill(policy_bias_.begin(), policy_bias_.end(), 0.0);
}

/*
{
  "責務": {
    "config": "構築時の設定を返す"
  },
  "処理": [
    "保持している設定を返す"
  ],
  "引数": {},
  "戻り値": {
    "const ModelConfig&": "設定"
  },
  "エラー": {},
  "副作用": {}
}
*/
const ModelConfig& LatentWorldModel::config() const {
    return config_;
}

/*
{
  "責務": {
    "meter": "計算量の計測値を返す"
  },
  "処理": [
    "推論・想像・更新の回数を返す"
  ],
  "引数": {},
  "戻り値": {
    "ComputeMeter": "計測値"
  },
  "エラー": {},
  "副作用": {}
}
*/
ComputeMeter LatentWorldModel::meter() const {
    return meter_;
}

/*
{
  "責務": {
    "count_imagination": "imagination の step 数を計測に加える"
  },
  "処理": [
    "imagination_steps を加算する"
  ],
  "引数": {
    "steps": "加算する step 数"
  },
  "戻り値": {},
  "エラー": {},
  "副作用": [
    "meter を変更する"
  ]
}
*/
void LatentWorldModel::count_imagination(const std::uint64_t steps) const {
    meter_.imagination_steps += steps;
}

/*
{
  "責務": {
    "WorldModelEnsemble": "WorldModelEnsemble を構築する"
  },
  "処理": [
    "ensemble_size を検査する",
    "member を作る"
  ],
  "引数": {
    "config": "設定"
  },
  "戻り値": {},
  "エラー": {
    "ensemble_size が 0 なら std": ":invalid_argument"
  },
  "副作用": {}
}
*/
WorldModelEnsemble::WorldModelEnsemble(const ModelConfig& config) : config_(config) {
    if (config.profile.ensemble_size == 0)
        throw std::invalid_argument("ensemble_size must be positive");
    members_.reserve(config.profile.ensemble_size);
    for (std::size_t i = 0; i < config.profile.ensemble_size; ++i)
        members_.emplace_back(config, i);
}

/*
{
  "責務": {
    "size": "member 数を返す"
  },
  "処理": [
    "member の個数を返す"
  ],
  "引数": {},
  "戻り値": {
    "std": ":size_t: member 数"
  },
  "エラー": {},
  "副作用": {}
}
*/
std::size_t WorldModelEnsemble::size() const {
    return members_.size();
}

/*
{
  "責務": {
    "config": "設定を返す"
  },
  "処理": [
    "保持している設定を返す"
  ],
  "引数": {},
  "戻り値": {
    "const ModelConfig&": "設定"
  },
  "エラー": {},
  "副作用": {}
}
*/
const ModelConfig& WorldModelEnsemble::config() const {
    return config_;
}

/*
{
  "責務": {
    "train": "全 member を実遷移で学習し、member の平均損失を返す"
  },
  "処理": [
    "各 member の train を呼ぶ",
    "損失を平均する"
  ],
  "引数": {
    "transitions": "実遷移の集合",
    "epochs": "epoch 数"
  },
  "戻り値": {
    "double": "member の平均損失"
  },
  "エラー": {
    "不正な遷移は std": ":invalid_argument"
  },
  "副作用": [
    "member のパラメータを変更する"
  ]
}
*/
double WorldModelEnsemble::train(const std::vector<Transition>& transitions, const std::size_t epochs) {
    double total = 0.0;
    for (LatentWorldModel& member : members_)
        total += member.train(transitions, epochs);
    return total / static_cast<double>(members_.size());
}

/*
{
  "責務": {
    "encode": "観測を latent にする（encoder は全 member で共有）"
  },
  "処理": [
    "member 0 の encode を呼ぶ"
  ],
  "引数": {
    "observation": "観測特徴量"
  },
  "戻り値": {
    "std": ":vector<double>: latent"
  },
  "エラー": {
    "次元不一致は std": ":invalid_argument"
  },
  "副作用": [
    "推論回数を増やす"
  ]
}
*/
std::vector<double> WorldModelEnsemble::encode(const std::vector<double>& observation) const {
    return members_.front().encode(observation);
}

/*
{
  "責務": {
    "predict": "潜在状態と行動から ensemble の予測平均と不確実性を返す"
  },
  "処理": [
    "各 member の次 latent と head を計算する",
    "平均を取る",
    "member 間の分散の平均を不確実性とする"
  ],
  "引数": {
    "latent": "潜在状態",
    "action": "行動index"
  },
  "戻り値": {
    "EnsemblePrediction": "予測平均と不確実性"
  },
  "エラー": {
    "次元不一致・行動indexが範囲外は std": ":invalid_argument"
  },
  "副作用": [
    "推論回数を増やす"
  ]
}
*/
EnsemblePrediction WorldModelEnsemble::predict(const std::vector<double>& latent, const std::size_t action) const {
    const std::size_t K = members_.size();
    const std::size_t D = config_.profile.latent_dim;
    EnsemblePrediction result;
    result.latent.assign(D, 0.0);

    std::vector<std::vector<double>> next(K);
    for (std::size_t m = 0; m < K; ++m) {
        const LatentWorldModel& member = members_[m];
        next[m] = member.next_latent(latent, action);
        for (std::size_t i = 0; i < D; ++i)
            result.latent[i] += next[m][i] / static_cast<double>(K);
        result.legal_probability += member.legal_probability(latent, action) / static_cast<double>(K);
        result.terminal_probability += member.terminal_probability(next[m]) / static_cast<double>(K);
        result.reward += member.reward(next[m]) / static_cast<double>(K);
    }

    double variance_sum = 0.0;
    for (std::size_t i = 0; i < D; ++i) {
        double var = 0.0;
        for (std::size_t m = 0; m < K; ++m) {
            const double diff = next[m][i] - result.latent[i];
            var += diff * diff;
        }
        variance_sum += var / static_cast<double>(K);
    }
    result.uncertainty = variance_sum / static_cast<double>(D);
    return result;
}

/*
{
  "責務": {
    "policy_probabilities": "潜在状態での行動提案の平均分布を返す"
  },
  "処理": [
    "各 member の確率分布を平均する"
  ],
  "引数": {
    "latent": "潜在状態"
  },
  "戻り値": {
    "std": ":vector<double>: 行動数分の確率"
  },
  "エラー": {
    "次元不一致は std": ":invalid_argument"
  },
  "副作用": [
    "推論回数を増やす"
  ]
}
*/
std::vector<double> WorldModelEnsemble::policy_probabilities(const std::vector<double>& latent) const {
    std::vector<double> mean(config_.action_count, 0.0);
    for (const LatentWorldModel& member : members_) {
        const std::vector<double> probabilities = member.policy_probabilities(latent);
        for (std::size_t a = 0; a < mean.size(); ++a)
            mean[a] += probabilities[a] / static_cast<double>(members_.size());
    }
    return mean;
}

/*
{
  "責務": {
    "transfer_from": "転移元 ensemble の encoder と dynamics を全 member へ引き継ぐ"
  },
  "処理": [
    "member 数の一致を確認する",
    "対応 member ごとに transfer_from する"
  ],
  "引数": {
    "source": "転移元 ensemble"
  },
  "戻り値": {},
  "エラー": {
    "寸法や member 数が一致しなければ std": ":invalid_argument"
  },
  "副作用": [
    "member のパラメータを変更する"
  ]
}
*/
void WorldModelEnsemble::transfer_from(const WorldModelEnsemble& source) {
    require_same(source.members_.size(), members_.size(), "ensemble size mismatch in transfer");
    for (std::size_t m = 0; m < members_.size(); ++m)
        members_[m].transfer_from(source.members_[m]);
}

/*
{
  "責務": {
    "meter": "全 member の計算量計測の合計を返す"
  },
  "処理": [
    "member の meter を加算する"
  ],
  "引数": {},
  "戻り値": {
    "ComputeMeter": "合計"
  },
  "エラー": {},
  "副作用": {}
}
*/
ComputeMeter WorldModelEnsemble::meter() const {
    ComputeMeter total;
    for (const LatentWorldModel& member : members_) {
        const ComputeMeter current = member.meter();
        total.inference_calls += current.inference_calls;
        total.imagination_steps += current.imagination_steps;
        total.update_steps += current.update_steps;
    }
    return total;
}

/*
{
  "責務": {
    "member": "指定 member への参照を返す（検査・想像計測用）"
  },
  "処理": [
    "index の範囲を確認して参照を返す"
  ],
  "引数": {
    "index": "member の番号"
  },
  "戻り値": {
    "const LatentWorldModel&": "member"
  },
  "エラー": {
    "範囲外は std": ":out_of_range"
  },
  "副作用": {}
}
*/
const LatentWorldModel& WorldModelEnsemble::member(const std::size_t index) const {
    return members_.at(index);
}

/*
{
  "責務": {
    "reality_check": "学習済み ensemble を実遷移と比較し、想像の信頼性を測る"
  },
  "処理": [
    "各遷移の1-step 潜在誤差・合法判定・終局判定・行動提案の再現を測る",
    "連続する遷移の k 手先の誤差を測る",
    "不確実性と1-step誤差の相関を計算する"
  ],
  "引数": {
    "ensemble": "検査する ensemble",
    "transitions": "実遷移（連続性は observation と next_observation の一致で判定）",
    "k": "k-step の step 数"
  },
  "戻り値": {
    "RealityReport": "検査結果"
  },
  "エラー": {
    "k が 0 なら std": ":invalid_argument。不正な遷移は std::invalid_argument"
  },
  "副作用": [
    "推論回数を増やす"
  ]
}
*/
RealityReport reality_check(const WorldModelEnsemble& ensemble, const std::vector<Transition>& transitions,
                            const std::size_t k) {
    if (k == 0)
        throw std::invalid_argument("k must be positive");
    const ModelConfig& config = ensemble.config();
    for (const Transition& transition : transitions)
        check_transition(transition, config.observation_dim, config.action_count);

    RealityReport report;
    std::size_t legal_correct = 0;
    std::size_t terminal_correct = 0;
    std::size_t terminal_total = 0;
    std::size_t recall_hits = 0;
    std::size_t recall_total = 0;
    double one_step_sum = 0.0;
    std::vector<double> uncertainties;
    std::vector<double> errors;

    const std::size_t top_k = std::min(config.profile.top_k_actions, config.action_count);
    for (const Transition& transition : transitions) {
        const std::vector<double> z = ensemble.encode(transition.observation);
        const EnsemblePrediction prediction = ensemble.predict(z, transition.action);
        legal_correct += ((prediction.legal_probability >= 0.5) == transition.legal) ? 1 : 0;
        if (!transition.legal)
            continue;

        /* 1-step の潜在誤差（実遷移の次状態を encoder で写したもの）。 */
        const std::vector<double> target = ensemble.encode(transition.next_observation);
        double error = 0.0;
        for (std::size_t i = 0; i < target.size(); ++i) {
            const double diff = prediction.latent[i] - target[i];
            error += diff * diff / static_cast<double>(target.size());
        }
        one_step_sum += error;
        uncertainties.push_back(prediction.uncertainty);
        errors.push_back(error);

        terminal_total += 1;
        terminal_correct += ((prediction.terminal_probability >= 0.5) == transition.terminal) ? 1 : 0;

        /* 行動提案の再現（実行行動が上位 top-k に入るか）。 */
        const std::vector<double> probabilities = ensemble.policy_probabilities(z);
        std::vector<std::size_t> order(probabilities.size());
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::stable_sort(order.begin(), order.end(),
                         [&](const std::size_t l, const std::size_t r) { return probabilities[l] > probabilities[r]; });
        recall_total += 1;
        for (std::size_t i = 0; i < top_k; ++i)
            if (order[i] == transition.action)
                recall_hits += 1;
    }
    report.one_step_samples = errors.size();
    report.legality_accuracy =
        transitions.empty() ? 0.0 : static_cast<double>(legal_correct) / static_cast<double>(transitions.size());
    report.terminal_accuracy =
        terminal_total == 0 ? 0.0 : static_cast<double>(terminal_correct) / static_cast<double>(terminal_total);
    report.action_top_k_recall =
        recall_total == 0 ? 0.0 : static_cast<double>(recall_hits) / static_cast<double>(recall_total);
    report.one_step_error = errors.empty() ? 0.0 : one_step_sum / static_cast<double>(errors.size());

    /* k-step: 連続し、途中で終局せず、すべて合法な区間だけを使う。 */
    double k_sum = 0.0;
    std::size_t k_count = 0;
    for (std::size_t start = 0; start + k <= transitions.size(); ++start) {
        bool chain = true;
        for (std::size_t j = start; j < start + k && chain; ++j) {
            const Transition& t = transitions[j];
            if (!t.legal || (j + 1 < start + k && t.terminal))
                chain = false;
            else if (j + 1 < start + k && transitions[j + 1].observation != t.next_observation)
                chain = false;
        }
        if (!chain)
            continue;
        std::vector<double> z = ensemble.encode(transitions[start].observation);
        for (std::size_t j = start; j < start + k; ++j)
            z = ensemble.predict(z, transitions[j].action).latent;
        const std::vector<double> target = ensemble.encode(transitions[start + k - 1].next_observation);
        double error = 0.0;
        for (std::size_t i = 0; i < target.size(); ++i) {
            const double diff = z[i] - target[i];
            error += diff * diff / static_cast<double>(target.size());
        }
        k_sum += error;
        k_count += 1;
    }
    report.k_step_samples = k_count;
    report.k_step_error = k_count == 0 ? 0.0 : k_sum / static_cast<double>(k_count);

    /* 不確実性と誤差の Pearson 相関。定義できなければ 0。 */
    const std::size_t n = uncertainties.size();
    if (n >= 2) {
        const double mean_u = std::accumulate(uncertainties.begin(), uncertainties.end(), 0.0) / static_cast<double>(n);
        const double mean_e = std::accumulate(errors.begin(), errors.end(), 0.0) / static_cast<double>(n);
        double cov = 0.0, var_u = 0.0, var_e = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const double du = uncertainties[i] - mean_u;
            const double de = errors[i] - mean_e;
            cov += du * de;
            var_u += du * du;
            var_e += de * de;
        }
        if (var_u > kEpsilon && var_e > kEpsilon)
            report.uncertainty_error_correlation = cov / std::sqrt(var_u * var_e);
    }
    return report;
}

/*
{
  "責務": {
    "validate_plan_options": "探索条件が有効か確認する"
  },
  "処理": [
    "割引・閾値・罰則が有限で範囲内か確認する",
    "horizon が 1 以上か確認する"
  ],
  "引数": {
    "options": "探索条件"
  },
  "戻り値": {},
  "エラー": {
    "不正な値は std": ":invalid_argument"
  },
  "副作用": {}
}
*/
static void validate_plan_options(const PlanOptions& options) {
    if (options.horizon == 0)
        throw std::invalid_argument("horizon must be positive");
    require_finite(options.discount, "discount must be finite");
    require_finite(options.uncertainty_penalty, "uncertainty_penalty must be finite");
    require_finite(options.trust_uncertainty, "trust_uncertainty must be finite");
    require_finite(options.legal_threshold, "legal_threshold must be finite");
    if (options.discount < 0.0 || options.discount > 1.0)
        throw std::invalid_argument("discount must be in [0,1]");
    if (options.uncertainty_penalty < 0.0 || options.trust_uncertainty < 0.0)
        throw std::invalid_argument("penalty and trust must be non-negative");
    if (options.legal_threshold < 0.0 || options.legal_threshold > 1.0)
        throw std::invalid_argument("legal_threshold must be in [0,1]");
}

/*
{
  "責務": {
    "prefer_plan_candidate": "計画の候補が現在の最良より優れるかを判定する"
  },
  "処理": [
    "found が false なら候補を採用する",
    "評価値が大きければ採用する",
    "評価値が同点なら行動 index が小さい方を採用する"
  ],
  "引数": {
    "score": "候補の保守的評価値",
    "action": "候補の行動 index",
    "found": "現在の最良が存在するか",
    "best_score": "現在の最良の評価値",
    "best_action": "現在の最良の行動 index"
  },
  "戻り値": {
    "bool": "候補を最良として採用するなら true"
  },
  "エラー": {},
  "副作用": {}
}
*/
bool prefer_plan_candidate(const double score, const std::size_t action, const bool found, const double best_score,
                           const std::size_t best_action) {
    if (!found)
        return true;
    if (score != best_score)
        return score > best_score;
    return action < best_action;
}

/*
{
  "責務": {
    "plan_with_imagination": "上位 top-k の行動を潜在空間で想像し、保守的評価が最大の行動を選ぶ"
  },
  "処理": [
    "根の全行動を1step予測し不確実性を測る",
    "不確実性が閾値を超えれば1step、それ以外は profile の上限まで想像を許す",
    "上位 top-k かつ合法確率が閾値以上の行動を候補にする",
    "候補ごとに greedy 行動で想像し、割引和から不確実性罰則を引く",
    "最大評価を選ぶ（同点は小さい index）"
  ],
  "引数": {
    "ensemble": "学習済み ensemble",
    "observation": "根の観測",
    "options": "探索条件"
  },
  "戻り値": {
    "PlanResult": "計画結果"
  },
  "エラー": {
    "観測次元の不一致や探索条件の不正は std": ":invalid_argument"
  },
  "副作用": [
    "推論と想像の計測を増やす"
  ]
}
*/
PlanResult plan_with_imagination(const WorldModelEnsemble& ensemble, const std::vector<double>& observation,
                                 const PlanOptions& options) {
    validate_plan_options(options);
    const ModelConfig& config = ensemble.config();
    const std::size_t N = config.action_count;
    const std::vector<double> z0 = ensemble.encode(observation);

    /* 根の全行動を1step 予測し、不確実性を測る。 */
    std::vector<EnsemblePrediction> root(N);
    for (std::size_t a = 0; a < N; ++a)
        root[a] = ensemble.predict(z0, a);

    const std::vector<double> root_probabilities = ensemble.policy_probabilities(z0);
    std::vector<std::size_t> order(N);
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](const std::size_t l, const std::size_t r) {
        return root_probabilities[l] > root_probabilities[r];
    });
    const std::size_t top_k = std::min(config.profile.top_k_actions, N);

    /* 候補の不確実性の平均を根の不確実性とし、信頼領域の外なら短い想像だけにする。 */
    double root_uncertainty = 0.0;
    for (std::size_t i = 0; i < top_k; ++i)
        root_uncertainty += root[order[i]].uncertainty / static_cast<double>(top_k);
    const std::size_t horizon =
        root_uncertainty > options.trust_uncertainty ? 1 : std::min(options.horizon, config.profile.max_rollout);

    /* 根で合法確率が閾値以上の行動だけを候補にする。 */
    PlanResult result;
    result.uncertainty = root_uncertainty;
    double best_value = -std::numeric_limits<double>::infinity();
    std::size_t total_steps = 0;

    for (std::size_t i = 0; i < top_k; ++i) {
        const std::size_t a = order[i];
        if (root[a].legal_probability < options.legal_threshold)
            continue;

        /* 候補 a を1手目に使い、残りは合法な確率最大の行動で想像する。 */
        double value = 0.0;
        double uncertainty_sum = 0.0;
        double discount_factor = 1.0;
        std::size_t steps = 0;
        EnsemblePrediction step = root[a];
        for (std::size_t h = 0; h < horizon; ++h) {
            if (h > 0) {
                const std::vector<double> probabilities = ensemble.policy_probabilities(step.latent);
                std::size_t next_action = N;
                for (std::size_t b = 0; b < N; ++b) {
                    if (ensemble.predict(step.latent, b).legal_probability < options.legal_threshold)
                        continue;
                    if (next_action == N || probabilities[b] > probabilities[next_action])
                        next_action = b;
                }
                if (next_action == N)
                    break;
                step = ensemble.predict(step.latent, next_action);
            }
            value += discount_factor * step.reward;
            uncertainty_sum += step.uncertainty;
            discount_factor *= options.discount;
            ++steps;
            if (step.terminal_probability >= 0.5)
                break;
        }
        total_steps += steps;
        const double score = value - options.uncertainty_penalty * uncertainty_sum;
        if (prefer_plan_candidate(score, a, result.found, best_value, result.action)) {
            best_value = score;
            result.action = a;
            result.found = true;
        }
    }

    result.value = result.found ? best_value : 0.0;
    result.rollout_steps = total_steps;
    ensemble.member(0).count_imagination(total_steps);
    return result;
}

/*
{
  "責務": {
    "MuscleMemory": "MuscleMemory を構築する"
  },
  "処理": [
    "採用条件を検査して保持する"
  ],
  "引数": {
    "min_hits": "最小出現回数",
    "max_error": "平均予測誤差の上限"
  },
  "戻り値": {},
  "エラー": {
    "min_hits が 0、max_error が非有限または負なら std": ":invalid_argument"
  },
  "副作用": {}
}
*/
MuscleMemory::MuscleMemory(const std::size_t min_hits, const double max_error)
    : min_hits_(min_hits), max_error_(max_error) {
    if (min_hits == 0)
        throw std::invalid_argument("min_hits must be positive");
    require_finite(max_error, "max_error must be finite");
    if (max_error < 0.0)
        throw std::invalid_argument("max_error must be non-negative");
}

/*
{
  "責務": {
    "make_key": "latent を鍵の文字列へ量子化する"
  },
  "処理": [
    "各要素を小数第2位で丸める",
    "カンマ区切りの文字列にする"
  ],
  "引数": {
    "latent": "潜在状態"
  },
  "戻り値": {
    "std": ":string: 鍵"
  },
  "エラー": {},
  "副作用": {}
}
*/
static std::string make_key(const std::vector<double>& latent) {
    std::string key;
    for (const double value : latent) {
        key += std::to_string(std::llround(value * 100.0));
        key += ',';
    }
    return key;
}

/*
{
  "責務": {
    "record": "潜在状態で行動が起きたことと、その予測誤差を記録する"
  },
  "処理": [
    "誤差を検査する",
    "鍵ごとの行動統計に出現回数と誤差を加算する"
  ],
  "引数": {
    "latent": "潜在状態",
    "action": "行動index",
    "prediction_error": "予測誤差（非負）"
  },
  "戻り値": {},
  "エラー": {
    "誤差が非有限または負なら std": ":invalid_argument"
  },
  "副作用": [
    "内部統計を変更する"
  ]
}
*/
void MuscleMemory::record(const std::vector<double>& latent, const std::size_t action, const double prediction_error) {
    require_finite(prediction_error, "prediction_error must be finite");
    if (prediction_error < 0.0)
        throw std::invalid_argument("prediction_error must be non-negative");
    Stat& stat = entries_[make_key(latent)][action];
    stat.hits += 1;
    stat.error_sum += prediction_error;
}

/*
{
  "責務": {
    "lookup": "既知局面で採用できる行動を返す"
  },
  "処理": [
    "鍵の統計から出現回数が最大の行動を選ぶ（同数は小さい index）",
    "出現回数と平均誤差が条件を満たすか確認する"
  ],
  "引数": {
    "latent": "潜在状態"
  },
  "戻り値": {
    "std": ":optional<std::size_t>: 採用行動。条件を満たさなければ empty"
  },
  "エラー": {},
  "副作用": {}
}
*/
std::optional<std::size_t> MuscleMemory::lookup(const std::vector<double>& latent) const {
    const auto found = entries_.find(make_key(latent));
    if (found == entries_.end())
        return std::nullopt;
    std::size_t best_action = 0;
    const Stat* best = nullptr;
    for (const auto& [action, stat] : found->second) {
        if (best == nullptr || stat.hits > best->hits || (stat.hits == best->hits && action < best_action)) {
            best = &stat;
            best_action = action;
        }
    }
    if (best == nullptr || best->hits < min_hits_)
        return std::nullopt;
    if (best->error_sum / static_cast<double>(best->hits) > max_error_)
        return std::nullopt;
    return best_action;
}

/*
{
  "責務": {
    "size": "記録された鍵の数を返す"
  },
  "処理": [
    "map の要素数を返す"
  ],
  "引数": {},
  "戻り値": {
    "std": ":size_t: 鍵の数"
  },
  "エラー": {},
  "副作用": {}
}
*/
std::size_t MuscleMemory::size() const {
    return entries_.size();
}

/*
{
  "責務": {
    "choose_mode": "既知性と不確実性から計算モードを選ぶ"
  },
  "処理": [
    "skill があり不確実性が閾値以下なら FastMuscle",
    "それ以外は Planning"
  ],
  "引数": {
    "memory_hit": "skill が見つかったか",
    "uncertainty": "不確実性",
    "trust_uncertainty": "閾値"
  },
  "戻り値": {
    "DecisionMode": "選ばれたモード"
  },
  "エラー": {},
  "副作用": {}
}
*/
DecisionMode choose_mode(const bool memory_hit, const double uncertainty, const double trust_uncertainty) {
    if (memory_hit && uncertainty <= trust_uncertainty)
        return DecisionMode::FastMuscle;
    return DecisionMode::Planning;
}

/*
{
  "責務": {
    "sampling_priority": "SamplingPriority = strategic value + model error + uncertainty + novelty + coverage gain を計算する"
  },
  "処理": [
    "各項と重みの有限性・非負を検査する",
    "重み付き和を返す"
  ],
  "引数": {
    "terms": "優先度の各項",
    "weights": "重み"
  },
  "戻り値": {
    "double": "優先度"
  },
  "エラー": {
    "非有限または負の値は std": ":invalid_argument"
  },
  "副作用": {}
}
*/
double sampling_priority(const PriorityTerms& terms, const PriorityWeights& weights) {
    const double values[] = {terms.strategic_value, terms.model_error, terms.uncertainty, terms.novelty,
                             terms.coverage_gain};
    const double factors[] = {weights.strategic_value, weights.model_error, weights.uncertainty, weights.novelty,
                              weights.coverage_gain};
    double total = 0.0;
    for (std::size_t i = 0; i < 5; ++i) {
        require_finite(values[i], "priority term must be finite");
        require_finite(factors[i], "priority weight must be finite");
        if (values[i] < 0.0 || factors[i] < 0.0)
            throw std::invalid_argument("priority term and weight must be non-negative");
        total += factors[i] * values[i];
    }
    return total;
}

/*
{
  "責務": {
    "select_by_priority": "候補の中で優先度が最大のものを選ぶ（予測できない相手の優先）"
  },
  "処理": [
    "候補が空でないか確認する",
    "各候補の優先度を計算する",
    "最大値を選ぶ（同点は小さい index）"
  ],
  "引数": {
    "candidates": "候補の優先度項",
    "weights": "重み"
  },
  "戻り値": {
    "std": ":size_t: 選んだ候補の index"
  },
  "エラー": {
    "候補が空なら std": ":invalid_argument。不正値も std::invalid_argument"
  },
  "副作用": {}
}
*/
std::size_t select_by_priority(const std::vector<PriorityTerms>& candidates, const PriorityWeights& weights) {
    if (candidates.empty())
        throw std::invalid_argument("candidates must not be empty");
    std::size_t best = 0;
    double best_value = sampling_priority(candidates[0], weights);
    for (std::size_t i = 1; i < candidates.size(); ++i) {
        const double value = sampling_priority(candidates[i], weights);
        if (value > best_value) {
            best_value = value;
            best = i;
        }
    }
    return best;
}

/*
{
  "責務": {
    "VariantShockDetector": "VariantShockDetector を構築する"
  },
  "処理": [
    "係数・倍率を検査する",
    "状態を初期化する"
  ],
  "引数": {
    "smoothing": "移動平均の係数",
    "spike_ratio": "急増とみなす倍率",
    "boost_steps": "予算を増やす step 数"
  },
  "戻り値": {},
  "エラー": {
    "係数・倍率が範囲外なら std": ":invalid_argument"
  },
  "副作用": {}
}
*/
VariantShockDetector::VariantShockDetector(const double smoothing, const double spike_ratio,
                                           const std::size_t boost_steps)
    : smoothing_(smoothing), spike_ratio_(spike_ratio), boost_steps_(boost_steps) {
    require_finite(smoothing, "smoothing must be finite");
    require_finite(spike_ratio, "spike_ratio must be finite");
    if (smoothing <= 0.0 || smoothing > 1.0)
        throw std::invalid_argument("smoothing must be in (0,1]");
    if (spike_ratio <= 1.0)
        throw std::invalid_argument("spike_ratio must be greater than 1");
}

/*
{
  "責務": {
    "observe": "1 step の予測誤差を取り込み、shock かどうかを返す"
  },
  "処理": [
    "誤差を検査する",
    "基準の spike_ratio 倍を超えたら shock として boost を開始する",
    "基準を指数移動平均で更新する",
    "boost が残っていれば1 step 減らす"
  ],
  "引数": {
    "prediction_error": "予測誤差（非負）"
  },
  "戻り値": {
    "bool": "この step で shock を検知したか"
  },
  "エラー": {
    "誤差が非有限または負なら std": ":invalid_argument"
  },
  "副作用": [
    "内部状態を変更する"
  ]
}
*/
bool VariantShockDetector::observe(const double prediction_error) {
    require_finite(prediction_error, "prediction_error must be finite");
    if (prediction_error < 0.0)
        throw std::invalid_argument("prediction_error must be non-negative");
    bool shock = false;
    if (!has_baseline_) {
        baseline_ = prediction_error;
        has_baseline_ = true;
    } else {
        shock = prediction_error > spike_ratio_ * std::max(baseline_, kEpsilon);
        baseline_ = smoothing_ * prediction_error + (1.0 - smoothing_) * baseline_;
    }
    if (shock)
        remaining_boost_ = boost_steps_;
    else if (remaining_boost_ > 0)
        --remaining_boost_;
    return shock;
}

/*
{
  "責務": {
    "search_budget_multiplier": "再探索予算の倍率を返す"
  },
  "処理": [
    "boost 中なら2、それ以外は1を返す"
  ],
  "引数": {},
  "戻り値": {
    "std": ":size_t: 倍率"
  },
  "エラー": {},
  "副作用": {}
}
*/
std::size_t VariantShockDetector::search_budget_multiplier() const {
    return remaining_boost_ > 0 ? 2 : 1;
}

/*
{
  "責務": {
    "failure_mode_name": "失敗様式の名前（Issue #331 の表記）を返す"
  },
  "処理": [
    "列挙値を大文字スネークケースの名前へ対応づける",
    "定義外の値は拒否する"
  ],
  "引数": {
    "mode": "失敗様式"
  },
  "戻り値": {
    "std": ":string: 大文字スネークケースの名前"
  },
  "エラー": {
    "定義外の値は std": ":invalid_argument"
  },
  "副作用": {}
}
*/
std::string failure_mode_name(const FailureMode mode) {
    switch (mode) {
    case FailureMode::MuscleMemoryWrong:
        return "MUSCLE_MEMORY_WRONG";
    case FailureMode::LatentRuleAliasing:
        return "LATENT_RULE_ALIASING";
    case FailureMode::ModelExploitation:
        return "MODEL_EXPLOITATION";
    case FailureMode::ImaginationDrift:
        return "IMAGINATION_DRIFT";
    case FailureMode::ActionSpaceBlindness:
        return "ACTION_SPACE_BLINDNESS";
    case FailureMode::PredictionConfidentlyWrong:
        return "PREDICTION_CONFIDENTLY_WRONG";
    case FailureMode::NoveltyAddiction:
        return "NOVELTY_ADDICTION";
    case FailureMode::StrongOpponentTunnel:
        return "STRONG_OPPONENT_TUNNEL";
    case FailureMode::WeakOpponentOverfit:
        return "WEAK_OPPONENT_OVERFIT";
    case FailureMode::TransferNegative:
        return "TRANSFER_NEGATIVE";
    case FailureMode::VariantShockFailure:
        return "VARIANT_SHOCK_FAILURE";
    case FailureMode::ComputeDrownedByWorldModel:
        return "COMPUTE_DROWNED_BY_WORLD_MODEL";
    }
    throw std::invalid_argument("未定義の FailureMode");
}

/*
{
  "責務": {
    "pure_benchmark_name": "Pure ベンチマークの識別名を返す"
  },
  "処理": [
    "列挙値を設計書の小文字スネークケース名へ対応づける",
    "定義外の値は拒否する"
  ],
  "引数": {
    "benchmark": "ベンチマーク"
  },
  "戻り値": {
    "std": ":string: 小文字スネークケースの識別名"
  },
  "エラー": {
    "定義外の値は std": ":invalid_argument"
  },
  "副作用": {}
}
*/
std::string pure_benchmark_name(const PureBenchmark benchmark) {
    switch (benchmark) {
    case PureBenchmark::LatentGameDiscoveryV1:
        return "pure_latent_game_discovery_v1";
    case PureBenchmark::WorldModelRuleLearningV1:
        return "pure_world_model_rule_learning_v1";
    }
    throw std::invalid_argument("未定義の PureBenchmark");
}

} /* namespace kadoka::embodied */
