#include "kadoka/muzero/model.hpp"

#include <algorithm>
#include <cmath>
#include <random>
#include <stdexcept>

namespace kadoka::shogi::muzero {
namespace {

/*
{
  "責務": { "add_matrix": "out に行列 weights（行数 out、列数 in）と in の積を足す" },
  "引数": { "weights": "行優先の重み", "in": "入力", "out": "出力" }
}
*/
void add_matrix(const std::vector<float>& weights, const Latent& in, float* out, std::size_t rows) {
    for (std::size_t r = 0; r < rows; ++r) {
        for (std::size_t c = 0; c < in.size(); ++c) {
            out[r] += weights[r * in.size() + c] * in[c];
        }
    }
}

/*
{
  "責務": { "backward_matrix": "線形層の逆伝播と SGD 更新を行う" },
  "処理": ["更新前の重みで入力側の勾配を足してから、重みを更新する"],
  "引数": { "weights": "重み", "in": "順伝播の入力", "grad": "出力側の勾配", "rows": "出力数", "rate": "学習率", "in_grad": "入力側の勾配の加算先" }
}
*/
void backward_matrix(std::vector<float>& weights, const Latent& in, const float* grad, std::size_t rows, float rate,
                     Latent& in_grad) {
    for (std::size_t r = 0; r < rows; ++r) {
        for (std::size_t c = 0; c < in.size(); ++c) {
            float& w = weights[r * in.size() + c];
            in_grad[c] += w * grad[r];
            w -= rate * grad[r] * in[c];
        }
    }
}

/*
{
  "責務": { "action_slots": "行動が使う3つの特徴番号を返す" },
  "引数": { "action": "行動" },
  "戻り値": { "slots": "移動元・移動先・成りの番号" }
}
*/
std::array<std::size_t, 3> action_slots(const Action& action) {
    return {action.from, kFromSlots + action.to, kFromSlots + 81 + (action.promote ? 1U : 0U)};
}

} // namespace

Observation encode_observation(const Position& position) {
    const Color side = position.side_to_move();
    Observation out;
    // 回した後の升の順に並べ、後手番でも浮動小数の加算順を同じにする
    for (std::size_t square = 0; square < position.board().size(); ++square) {
        const Piece& piece = position.board()[side == Color::Black ? square : 80 - square];
        if (piece.empty()) {
            continue;
        }
        const std::size_t plane = static_cast<std::size_t>(piece.type) - 1 + (piece.color == side ? 0 : 14);
        out.push_back({square * 28 + plane, 1.0F});
    }
    const bool black = side == Color::Black;
    const auto& own = black ? position.hands().black : position.hands().white;
    const auto& other = black ? position.hands().white : position.hands().black;
    for (std::size_t k = 0; k < 7; ++k) {
        if (own[k] != 0) {
            out.push_back({81 * 28 + k, static_cast<float>(own[k])});
        }
        if (other[k] != 0) {
            out.push_back({81 * 28 + 7 + k, static_cast<float>(other[k])});
        }
    }
    return out;
}

Action encode_action(const Move& move, Color side) {
    /*
    {
      "責務": { "square": "升を手番側から見た添字へ変換する" },
      "引数": { "s": "升" },
      "戻り値": { "index": "0-80" }
    }
    */
    const auto square = [side](Square s) {
        // board() の並びと同じ (段-1)*9+(筋-1)
        const std::size_t i = (static_cast<std::size_t>(s.rank) - 1U) * 9U + static_cast<std::size_t>(s.file) - 1U;
        return static_cast<std::uint8_t>(side == Color::Black ? i : 80 - i);
    };
    // 打ち駒は PieceType の歩(1)から飛(7)までを 81-87 に置く
    const auto from =
        move.from ? square(*move.from) : static_cast<std::uint8_t>(80 + static_cast<std::uint8_t>(move.drop_piece));
    return {from, square(move.to), move.promote};
}

ReferenceModel::ReferenceModel(std::size_t latent_size, std::uint64_t seed) : size_(latent_size) {
    if (size_ == 0) {
        throw std::invalid_argument("latent_size must be positive");
    }
    std::mt19937_64 engine(seed);
    /*
    {
      "責務": { "init": "[-scale, scale] の一様乱数で重みを作る" },
      "引数": { "weights": "対象", "count": "要素数", "scale": "幅" }
    }
    */
    const auto init = [&engine](std::vector<float>& weights, std::size_t count, float scale) {
        weights.resize(count);
        for (float& w : weights) {
            w = scale * (2.0F * static_cast<float>(engine() >> 40U) / static_cast<float>(1U << 24U) - 1.0F);
        }
    };
    const float unit = 1.0F / std::sqrt(static_cast<float>(size_));
    init(wr_, size_ * kObservationSize, 0.1F);
    init(br_, size_, 0.1F);
    init(wd_, size_ * size_, unit);
    init(ea_, size_ * kActionFeatures, 0.3F);
    init(bd_, size_, 0.1F);
    init(rw_, size_, 0.1F * unit);
    init(wp_, kActionFeatures * size_, 0.1F * unit);
    init(bp_, kActionFeatures, 0.0F);
    init(vw_, size_, 0.1F * unit);
}

Latent ReferenceModel::represent(const Observation& observation) const {
    Latent out = br_;
    for (const Feature& f : observation) {
        for (std::size_t r = 0; r < size_; ++r) {
            out[r] += wr_[r * kObservationSize + f.index] * f.value;
        }
    }
    for (float& x : out) {
        x = std::tanh(x);
    }
    return out;
}

Transition ReferenceModel::step(const Latent& latent, const Action& action) const {
    Transition out{bd_, 0.0F};
    add_matrix(wd_, latent, out.latent.data(), size_);
    float reward = rb_;
    for (std::size_t r = 0; r < size_; ++r) {
        for (const std::size_t slot : action_slots(action)) {
            out.latent[r] += ea_[r * kActionFeatures + slot];
        }
        out.latent[r] = std::tanh(out.latent[r]);
        reward += rw_[r] * out.latent[r];
    }
    out.reward = std::tanh(reward);
    return out;
}

Prediction ReferenceModel::predict(const Latent& latent) const {
    Prediction out;
    std::copy(bp_.begin(), bp_.end(), out.logits.begin());
    add_matrix(wp_, latent, out.logits.data(), kActionFeatures);
    float value = vb_;
    for (std::size_t r = 0; r < size_; ++r) {
        value += vw_[r] * latent[r];
    }
    out.value = std::tanh(value);
    return out;
}

float ReferenceModel::train(const TrainingSample& sample, float learning_rate) {
    for (const TrainingStep& step_target : sample.steps) {
        if (step_target.actions.size() != step_target.policy.size()) {
            throw std::invalid_argument("policy and actions must have the same size");
        }
    }
    if (sample.steps.empty()) {
        return 0.0F;
    }
    std::vector<Latent> states{represent(sample.observation)};
    std::vector<float> rewards{0.0F};
    for (std::size_t k = 1; k < sample.steps.size(); ++k) {
        Transition t = step(states.back(), sample.steps[k - 1].action);
        states.push_back(std::move(t.latent));
        rewards.push_back(t.reward);
    }
    float loss = 0.0F;
    Latent carry(size_, 0.0F);
    for (std::size_t k = sample.steps.size(); k-- > 0;) {
        const TrainingStep& target = sample.steps[k];
        const Latent& state = states[k];
        const Prediction p = predict(state);
        Latent grad = carry;

        // 価値: (v - z)^2
        const float error = p.value - target.value;
        loss += error * error;
        const float dv = 2.0F * error * (1.0F - p.value * p.value);
        for (std::size_t r = 0; r < size_; ++r) {
            grad[r] += dv * vw_[r];
            vw_[r] -= learning_rate * dv * state[r];
        }
        vb_ -= learning_rate * dv;

        // 方策: 合法行動上の softmax と目標分布の交差エントロピー
        if (!target.actions.empty()) {
            float top = p.logit(target.actions.front());
            for (const Action& a : target.actions) {
                top = std::max(top, p.logit(a));
            }
            float sum = 0.0F;
            for (const Action& a : target.actions) {
                sum += std::exp(p.logit(a) - top);
            }
            std::array<float, kActionFeatures> dl{};
            for (std::size_t i = 0; i < target.actions.size(); ++i) {
                const float log_q = p.logit(target.actions[i]) - top - std::log(sum);
                loss -= target.policy[i] * log_q;
                for (const std::size_t slot : action_slots(target.actions[i])) {
                    dl[slot] += std::exp(log_q) - target.policy[i];
                }
            }
            backward_matrix(wp_, state, dl.data(), kActionFeatures, learning_rate, grad);
            for (std::size_t i = 0; i < kActionFeatures; ++i) {
                bp_[i] -= learning_rate * dl[i];
            }
        }

        if (k == 0) {
            // representation の更新（観測に現れた列だけ）
            for (std::size_t r = 0; r < size_; ++r) {
                const float d = grad[r] * (1.0F - state[r] * state[r]);
                br_[r] -= learning_rate * d;
                for (const Feature& f : sample.observation) {
                    wr_[r * kObservationSize + f.index] -= learning_rate * d * f.value;
                }
            }
            break;
        }

        // 報酬: (r - u)^2
        const float reward_error = rewards[k] - sample.steps[k - 1].reward;
        loss += reward_error * reward_error;
        const float dr = 2.0F * reward_error * (1.0F - rewards[k] * rewards[k]);
        for (std::size_t r = 0; r < size_; ++r) {
            grad[r] += dr * rw_[r];
            rw_[r] -= learning_rate * dr * state[r];
        }
        rb_ -= learning_rate * dr;

        // dynamics の逆伝播
        for (std::size_t r = 0; r < size_; ++r) {
            grad[r] *= 1.0F - state[r] * state[r];
            bd_[r] -= learning_rate * grad[r];
            for (const std::size_t slot : action_slots(sample.steps[k - 1].action)) {
                ea_[r * kActionFeatures + slot] -= learning_rate * grad[r];
            }
        }
        carry.assign(size_, 0.0F);
        backward_matrix(wd_, states[k - 1], grad.data(), size_, learning_rate, carry);
    }
    return loss;
}

} // namespace kadoka::shogi::muzero
