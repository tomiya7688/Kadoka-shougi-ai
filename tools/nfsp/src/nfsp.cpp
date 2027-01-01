#include "kadoka/nfsp/nfsp.hpp"

#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::nfsp {

namespace {

/*
{
  "責務": { "require_probability": "値が0以上1以下の有限値であることを確かめる" },
  "引数": { "value": "検査する値", "name": "エラー文に出す項目名" },
  "エラー": { "invalid_argument": "範囲外、または有限でない場合" }
}
*/
void require_probability(double value, const std::string& name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
        throw std::invalid_argument(name + " は 0 以上 1 以下の有限値である必要があります");
    }
}

/*
{
  "責務": { "validate_config": "NFSP の設定が範囲内であることを確かめる" },
  "引数": { "config": "検査する設定" },
  "エラー": { "invalid_argument": "行動数・容量が0、またはいずれかの率が範囲外の場合" }
}
*/
void validate_config(const NfspConfig& config) {
    if (config.action_count == 0) {
        throw std::invalid_argument("action_count は 1 以上である必要があります");
    }
    if (config.reservoir_capacity == 0) {
        throw std::invalid_argument("reservoir_capacity は 1 以上である必要があります");
    }
    require_probability(config.anticipatory_eta, "anticipatory_eta");
    require_probability(config.discount, "discount");
    require_probability(config.epsilon, "epsilon");
    if (!std::isfinite(config.learning_rate) || config.learning_rate <= 0.0 || config.learning_rate > 1.0) {
        throw std::invalid_argument("learning_rate は 0 より大きく 1 以下の有限値である必要があります");
    }
}

/*
{
  "責務": { "validate_legal_actions": "合法行動の一覧が空でなく、重複がなく、行動数の範囲内であることを確かめる" },
  "引数": { "legal_actions": "検査する合法行動の一覧", "action_count": "行動の総数" },
  "エラー": { "invalid_argument": "空、重複、または範囲外の行動がある場合" }
}
*/
void validate_legal_actions(const std::vector<std::size_t>& legal_actions, std::size_t action_count) {
    if (legal_actions.empty()) {
        throw std::invalid_argument("合法行動が空です");
    }
    std::vector<bool> seen(action_count, false);
    for (const std::size_t action : legal_actions) {
        if (action >= action_count) {
            throw std::invalid_argument("合法行動が行動の総数の範囲外です");
        }
        if (seen[action]) {
            throw std::invalid_argument("合法行動に重複があります");
        }
        seen[action] = true;
    }
}

/*
{
  "責務": { "contains": "行動が合法行動の一覧に含まれるかを返す" },
  "引数": { "legal_actions": "合法行動の一覧", "action": "調べる行動" },
  "戻り値": { "contained": "含まれれば true" }
}
*/
bool contains(const std::vector<std::size_t>& legal_actions, std::size_t action) {
    for (const std::size_t legal : legal_actions) {
        if (legal == action) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "uniform01": "[0,1) の一様な乱数を引く" },
  "引数": { "rng": "乱数生成器" },
  "戻り値": { "value": "[0,1) の値" }
}
*/
double uniform01(std::mt19937_64& rng) {
    return std::uniform_real_distribution<double>(0.0, 1.0)(rng);
}

/*
{
  "責務": { "pick_uniform": "合法行動の一覧から一様に1つ選ぶ" },
  "引数": { "legal_actions": "空でない合法行動の一覧", "rng": "乱数生成器" },
  "戻り値": { "action": "選んだ行動" }
}
*/
std::size_t pick_uniform(const std::vector<std::size_t>& legal_actions, std::mt19937_64& rng) {
    std::uniform_int_distribution<std::size_t> index(0, legal_actions.size() - 1);
    return legal_actions[index(rng)];
}

} /* namespace */

ReservoirBuffer::ReservoirBuffer(std::size_t capacity) : capacity_(capacity) {
    if (capacity == 0) {
        throw std::invalid_argument("reservoir の容量は 1 以上である必要があります");
    }
    samples_.reserve(capacity);
}

bool ReservoirBuffer::push(const SupervisedSample& sample, std::mt19937_64& rng) {
    ++seen_;
    /* 容量に達するまではすべて保持する。 */
    if (samples_.size() < capacity_) {
        samples_.push_back(sample);
        return true;
    }
    /* 1..seen の一様な番号 j が容量未満なら、その位置を新しい件で置き換える。 */
    std::uniform_int_distribution<std::uint64_t> index(0, seen_ - 1);
    const std::uint64_t slot = index(rng);
    if (slot < capacity_) {
        samples_[static_cast<std::size_t>(slot)] = sample;
        return true;
    }
    return false;
}

const std::vector<SupervisedSample>& ReservoirBuffer::samples() const {
    return samples_;
}

std::uint64_t ReservoirBuffer::seen() const {
    return seen_;
}

BestResponseLearner::BestResponseLearner(const NfspConfig& config)
    : action_count_(config.action_count), learning_rate_(config.learning_rate), discount_(config.discount),
      epsilon_(config.epsilon) {
    validate_config(config);
}

std::size_t BestResponseLearner::select_action(const std::string& state_key,
                                               const std::vector<std::size_t>& legal_actions,
                                               std::mt19937_64& rng) const {
    validate_legal_actions(legal_actions, action_count_);
    /* 確率 epsilon で探索し、それ以外は現在の Q 値が最大の合法行動を選ぶ。 */
    if (uniform01(rng) < epsilon_) {
        return pick_uniform(legal_actions, rng);
    }
    std::size_t best = legal_actions.front();
    double best_value = q_value(state_key, best);
    for (std::size_t i = 1; i < legal_actions.size(); ++i) {
        const double value = q_value(state_key, legal_actions[i]);
        /* 同点は先に現れた行動を残す。 */
        if (value > best_value) {
            best = legal_actions[i];
            best_value = value;
        }
    }
    return best;
}

void BestResponseLearner::learn(const Transition& transition) {
    validate_legal_actions(transition.legal_actions, action_count_);
    if (!contains(transition.legal_actions, transition.action)) {
        throw std::invalid_argument("遷移の行動が合法行動に含まれません");
    }
    if (!std::isfinite(transition.reward)) {
        throw std::invalid_argument("報酬は有限値である必要があります");
    }
    if (!transition.terminal) {
        validate_legal_actions(transition.next_legal_actions, action_count_);
    }

    /* TD 目標: 終端では報酬のみ、非終端では次状態の合法行動の最大 Q を割り引いて加える。 */
    double target = transition.reward;
    if (!transition.terminal) {
        double next_best = q_value(transition.next_state_key, transition.next_legal_actions.front());
        for (std::size_t i = 1; i < transition.next_legal_actions.size(); ++i) {
            const double value = q_value(transition.next_state_key, transition.next_legal_actions[i]);
            if (value > next_best) {
                next_best = value;
            }
        }
        target += discount_ * next_best;
    }

    std::vector<double>& row = q_[transition.state_key];
    if (row.empty()) {
        row.assign(action_count_, 0.0);
    }
    const double current = row[transition.action];
    row[transition.action] = current + learning_rate_ * (target - current);
}

double BestResponseLearner::q_value(const std::string& state_key, std::size_t action) const {
    const auto found = q_.find(state_key);
    if (found == q_.end() || action >= found->second.size()) {
        return 0.0;
    }
    return found->second[action];
}

AveragePolicy::AveragePolicy(std::size_t action_count) : action_count_(action_count) {
    if (action_count == 0) {
        throw std::invalid_argument("action_count は 1 以上である必要があります");
    }
}

double AveragePolicy::train(const std::vector<SupervisedSample>& samples) {
    /* 教師データの出現数から作り直す。これは交差エントロピーを最小にする表形式の解である。 */
    std::map<std::string, std::vector<std::uint64_t>> counts;
    for (const SupervisedSample& sample : samples) {
        validate_legal_actions(sample.legal_actions, action_count_);
        if (!contains(sample.legal_actions, sample.action)) {
            throw std::invalid_argument("教師データの行動が合法行動に含まれません");
        }
        std::vector<std::uint64_t>& row = counts[sample.state_key];
        if (row.empty()) {
            row.assign(action_count_, 0);
        }
        ++row[sample.action];
    }
    counts_ = std::move(counts);

    if (samples.empty()) {
        return 0.0;
    }
    /* 作り直した確率で、各サンプルの負の対数尤度を平均する。 */
    double total_nll = 0.0;
    for (const SupervisedSample& sample : samples) {
        const std::vector<double> probs = probabilities(sample.state_key, sample.legal_actions);
        for (std::size_t i = 0; i < sample.legal_actions.size(); ++i) {
            if (sample.legal_actions[i] == sample.action) {
                total_nll -= std::log(probs[i]);
                break;
            }
        }
    }
    return total_nll / static_cast<double>(samples.size());
}

std::vector<double> AveragePolicy::probabilities(const std::string& state_key,
                                                 const std::vector<std::size_t>& legal_actions) const {
    validate_legal_actions(legal_actions, action_count_);
    const auto found = counts_.find(state_key);

    std::vector<double> probs(legal_actions.size(), 0.0);
    std::uint64_t total = 0;
    if (found != counts_.end()) {
        for (const std::size_t action : legal_actions) {
            total += found->second[action];
        }
    }
    /* 件数が無い局面は合法行動の一様分布にする。 */
    if (total == 0) {
        const double uniform = 1.0 / static_cast<double>(legal_actions.size());
        for (double& prob : probs) {
            prob = uniform;
        }
        return probs;
    }
    for (std::size_t i = 0; i < legal_actions.size(); ++i) {
        probs[i] = static_cast<double>(found->second[legal_actions[i]]) / static_cast<double>(total);
    }
    return probs;
}

std::size_t AveragePolicy::sample(const std::string& state_key, const std::vector<std::size_t>& legal_actions,
                                  std::mt19937_64& rng) const {
    const std::vector<double> probs = probabilities(state_key, legal_actions);
    const double draw = uniform01(rng);
    double cumulative = 0.0;
    for (std::size_t i = 0; i < probs.size(); ++i) {
        cumulative += probs[i];
        if (draw < cumulative) {
            return legal_actions[i];
        }
    }
    /* 浮動小数の誤差で末尾に届いた場合は最後の合法行動を選ぶ。 */
    return legal_actions.back();
}

NfspAgent::NfspAgent(const NfspConfig& config)
    : config_(config), rng_(config.seed), best_response_(config), average_(config.action_count),
      reservoir_(config.reservoir_capacity) {}

Policy NfspAgent::begin_episode() {
    /* anticipatory mixing: 確率 eta で応答方策、残りで平均戦略を使う。 */
    current_ = uniform01(rng_) < config_.anticipatory_eta ? Policy::best_response : Policy::average;
    return current_;
}

std::size_t NfspAgent::act(const std::string& state_key, const std::vector<std::size_t>& legal_actions) {
    if (current_ == Policy::average) {
        /* 平均戦略で選んだ行動は教師データに入れない。 */
        return average_.sample(state_key, legal_actions, rng_);
    }
    const std::size_t action = best_response_.select_action(state_key, legal_actions, rng_);
    /* 応答方策で選んだ (局面, 行動) だけを平均戦略の教師データにする。 */
    reservoir_.push(SupervisedSample{state_key, legal_actions, action}, rng_);
    return action;
}

void NfspAgent::observe(const Transition& transition) {
    best_response_.learn(transition);
}

double NfspAgent::train_average_policy() {
    return average_.train(reservoir_.samples());
}

Policy NfspAgent::current_policy() const {
    return current_;
}

const ReservoirBuffer& NfspAgent::reservoir() const {
    return reservoir_;
}

const AveragePolicy& NfspAgent::average_policy() const {
    return average_;
}

namespace {

/*
{
  "責務": { "require_distribution": "確率分布として有効（空でなく、各要素が0以上1以下の有限値、合計が1）であることを確かめる" },
  "引数": { "probabilities": "検査する確率分布", "name": "エラー文に出す項目名" },
  "エラー": { "invalid_argument": "空、確率が負や有限でない、または合計が1から1e-9を超えて離れる場合" },
  "補足": ["合計の許容差 1e-9 は浮動小数点の丸め誤差を許すための値"]
}
*/
void require_distribution(const std::vector<double>& probabilities, const std::string& name) {
    if (probabilities.empty()) {
        throw std::invalid_argument(name + " は空にできません");
    }
    double total = 0.0;
    for (const double prob : probabilities) {
        if (!std::isfinite(prob) || prob < 0.0 || prob > 1.0) {
            throw std::invalid_argument(name + " の各要素は 0 以上 1 以下の有限値である必要があります");
        }
        total += prob;
    }
    if (std::fabs(total - 1.0) > 1e-9) {
        throw std::invalid_argument(name + " の合計は 1 である必要があります");
    }
}

} /* namespace */

std::vector<double> mixed_policy(const std::vector<double>& best_response, const std::vector<double>& average,
                                 double eta) {
    require_probability(eta, "anticipatory_eta");
    require_distribution(best_response, "best_response");
    require_distribution(average, "average");
    if (best_response.size() != average.size()) {
        throw std::invalid_argument("best_response と average の長さが一致しません");
    }
    std::vector<double> mixed(best_response.size(), 0.0);
    for (std::size_t i = 0; i < mixed.size(); ++i) {
        mixed[i] = eta * best_response[i] + (1.0 - eta) * average[i];
    }
    return mixed;
}

double policy_entropy(const std::vector<double>& probabilities) {
    require_distribution(probabilities, "probabilities");
    double entropy = 0.0;
    for (const double prob : probabilities) {
        if (prob > 0.0) {
            entropy -= prob * std::log(prob);
        }
    }
    return entropy;
}

double total_variation_distance(const std::vector<double>& lhs, const std::vector<double>& rhs) {
    require_distribution(lhs, "lhs");
    require_distribution(rhs, "rhs");
    if (lhs.size() != rhs.size()) {
        throw std::invalid_argument("lhs と rhs の長さが一致しません");
    }
    double sum = 0.0;
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        sum += std::fabs(lhs[i] - rhs[i]);
    }
    return 0.5 * sum;
}

} /* namespace kadoka::nfsp */
