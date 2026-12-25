#include "kadoka/dormant/dormant_library.hpp"

#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::dormant {

namespace {

/*
{
  "責務": { "require_finite": "値が有限であることを確かめ、そうでなければ例外を投げる" },
  "引数": { "value": "確かめる値", "what": "例外文に出す名前" },
  "エラー": { "std::invalid_argument": "値が無限大または NaN の場合" }
}
*/
void require_finite(double value, const char* what) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(what) + " は有限値であること");
    }
}

/*
{
  "責務": { "require_sample": "学習例の次元・値・世代を確かめる" },
  "処理": [
    "特徴量の長さが次元と一致することを確かめる",
    "特徴量と教師値が有限であることを確かめる"
  ],
  "引数": {
    "sample": "確かめる学習例",
    "dimension": "期待する特徴量の次元"
  },
  "エラー": { "std::invalid_argument": "次元が違う、または値が有限でない場合" }
}
*/
void require_sample(const Sample& sample, std::size_t dimension) {
    if (sample.features.size() != dimension) {
        throw std::invalid_argument("特徴量の次元が設定と一致しない");
    }
    for (const double value : sample.features) {
        require_finite(value, "特徴量");
    }
    require_finite(sample.target, "教師値");
}

/*
{
  "責務": { "splitmix64": "決定的な64ビット乱数を1つ進める" },
  "引数": { "state": "内部状態。呼び出しごとに更新される" },
  "戻り値": { "value": "次の64ビット乱数" }
}
*/
std::uint64_t splitmix64(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": { "dot": "重みの先頭 dimension 個と特徴量の内積を返す（切片は含まない）" },
  "引数": {
    "weights": "重み（末尾に切片を持ってよい）",
    "features": "特徴量"
  },
  "戻り値": { "value": "内積" }
}
*/
double dot(const std::vector<double>& weights, const std::vector<double>& features) {
    double sum = 0.0;
    for (std::size_t i = 0; i < features.size(); ++i) {
        sum += weights[i] * features[i];
    }
    return sum;
}

/*
{
  "責務": { "fnv_mix": "64 bit の値を FNV-1a のハッシュへ1バイトずつ混ぜる（#557 の設定とモデル版）" },
  "処理": ["値の下位から上位へ8バイトを順に XOR し、FNV の素数を掛ける"],
  "引数": {
    "hash": "現在のハッシュ値",
    "value": "混ぜる 64 bit の値"
  },
  "戻り値": { "hash": "混ぜた後のハッシュ値" },
  "副作用": { "状態": "なし" }
}
*/
std::uint64_t fnv_mix(std::uint64_t hash, std::uint64_t value) {
    constexpr std::uint64_t kPrime = 0x100000001b3ULL;
    for (int shift = 0; shift < 64; shift += 8) {
        hash ^= (value >> shift) & 0xffULL;
        hash *= kPrime;
    }
    return hash;
}

/*
{
  "責務": { "fnv_mix_double": "double のビット表現を FNV-1a のハッシュへ混ぜる（#557 の設定とモデル版）" },
  "処理": ["double を IEEE 754 のビット表現の 64 bit 整数として fnv_mix へ渡す"],
  "引数": {
    "hash": "現在のハッシュ値",
    "value": "混ぜる double"
  },
  "戻り値": { "hash": "混ぜた後のハッシュ値" },
  "副作用": { "状態": "なし" }
}
*/
std::uint64_t fnv_mix_double(std::uint64_t hash, double value) {
    return fnv_mix(hash, std::bit_cast<std::uint64_t>(value));
}

} // namespace

ReplayReservoir::ReplayReservoir(std::size_t capacity, std::uint64_t seed) : capacity_(capacity), state_(seed) {
    if (capacity_ == 0) {
        throw std::invalid_argument("再生標本庫の容量は 1 以上であること");
    }
    samples_.reserve(capacity_);
}

void ReplayReservoir::offer(const Sample& sample) {
    for (const double value : sample.features) {
        require_finite(value, "特徴量");
    }
    require_finite(sample.target, "教師値");
    ++seen_;
    if (samples_.size() < capacity_) {
        samples_.push_back(sample);
        return;
    }
    const std::uint64_t slot = splitmix64(state_) % static_cast<std::uint64_t>(seen_);
    if (slot < capacity_) {
        samples_[static_cast<std::size_t>(slot)] = sample;
    }
}

const std::vector<Sample>& ReplayReservoir::samples() const noexcept {
    return samples_;
}

std::size_t ReplayReservoir::seen() const noexcept {
    return seen_;
}

std::size_t ReplayReservoir::capacity() const noexcept {
    return capacity_;
}

DormantLibrary::DormantLibrary(DormantConfig config) : config_(config) {
    if (config_.dimension == 0) {
        throw std::invalid_argument("次元は 1 以上であること");
    }
    if (config_.replay_capacity_per_generation == 0) {
        throw std::invalid_argument("再生標本の容量は 1 以上であること");
    }
    require_finite(config_.learning_rate, "学習率");
    if (config_.learning_rate <= 0.0) {
        throw std::invalid_argument("学習率は正の値であること");
    }
    require_finite(config_.distill_weight, "蒸留の重み");
    if (config_.distill_weight < 0.0) {
        throw std::invalid_argument("蒸留の重みは 0 以上であること");
    }
    if (config_.epochs == 0) {
        throw std::invalid_argument("epochs は 1 以上であること");
    }
    weights_.assign(config_.dimension + 1, 0.0);
    owner_.assign(config_.dimension + 1, 0U);
}

double DormantLibrary::predict(const std::vector<double>& features) const {
    if (features.size() != config_.dimension) {
        throw std::invalid_argument("特徴量の次元が設定と一致しない");
    }
    for (const double value : features) {
        require_finite(value, "特徴量");
    }
    return dot(weights_, features) + weights_[config_.dimension];
}

void DormantLibrary::begin_generation(std::uint32_t generation, std::size_t claim_count) {
    if (generation == 0) {
        throw std::invalid_argument("世代番号は 1 以上であること");
    }
    if (current_ != 0) {
        throw std::invalid_argument("学習中の世代があるため、新しい世代を開始できない");
    }
    if (generation <= last_begun_) {
        throw std::invalid_argument("世代番号は直前の世代より大きいこと");
    }
    std::vector<std::size_t> free_indices;
    for (std::size_t i = 0; i < config_.dimension; ++i) {
        if (owner_[i] == 0U) {
            free_indices.push_back(i);
        }
    }
    if (claim_count > free_indices.size()) {
        throw std::invalid_argument("割り当てる重みが未所有の重みの数を超えている");
    }
    /* 例外が出うる確保（標本庫・教師の写し・標本庫の配列への追加）を先に行い、状態の設定は最後にまとめて行う（失敗時に状態を変えないため。#557） */
    ReplayReservoir reservoir(config_.replay_capacity_per_generation,
                              config_.seed + static_cast<std::uint64_t>(generation));
    std::vector<double> teacher = weights_;
    reservoirs_.push_back(std::move(reservoir));
    for (std::size_t k = 0; k < claim_count; ++k) {
        owner_[free_indices[k]] = generation;
    }
    teacher_ = std::move(teacher);
    current_ = generation;
    last_begun_ = generation;
}

TrainResult DormantLibrary::train_generation(const std::vector<Sample>& data, const TrainControl& control) {
    if (current_ == 0) {
        throw std::invalid_argument("学習中の世代が無いため、学習できない");
    }
    for (const Sample& sample : data) {
        if (sample.generation != current_) {
            throw std::invalid_argument("学習例の世代が学習中の世代と一致しない");
        }
        require_sample(sample, config_.dimension);
    }

    /* 再生の候補は凍結済みの世代の標本庫。学習中の世代は最後に追加された庫なので除く。 */
    const std::size_t pool_reservoirs = reservoirs_.size() - 1;
    std::size_t pool_size = 0;
    for (std::size_t r = 0; r < pool_reservoirs; ++r) {
        pool_size += reservoirs_[r].samples().size();
    }

    const auto trainable = [this](std::size_t index) { return owner_[index] == 0U || owner_[index] == current_; };

    /* 重みを1回更新する。g は損失の勾配の係数で、特徴量の各成分に掛けて重みを下げる。 */
    const auto step = [&](const std::vector<double>& features, double g) {
        for (std::size_t i = 0; i < config_.dimension; ++i) {
            if (trainable(i)) {
                weights_[i] -= config_.learning_rate * g * features[i];
            }
        }
        if (trainable(config_.dimension)) {
            weights_[config_.dimension] -= config_.learning_rate * g;
        }
    };

    /* 取り消しフラグか時間制限が満たされたら true を返す。例の途中では判定しないため、重みは例ごとに整合する（#557）。 */
    const auto stop_requested = [&control]() {
        if (control.cancel != nullptr && control.cancel->load()) {
            return true;
        }
        return control.deadline.has_value() && std::chrono::steady_clock::now() >= *control.deadline;
    };

    TrainResult result;
    for (std::size_t epoch = 0; epoch < config_.epochs; ++epoch) {
        for (const Sample& sample : data) {
            if (stop_requested()) {
                return result;
            }
            /* 新例の二乗誤差の勾配で更新する。 */
            step(sample.features, predict(sample.features) - sample.target);

            /* 凍結済みの世代の標本を巡回して取り出し、教師値への誤差と教師への蒸留項で更新する。 */
            for (std::size_t k = 0; k < config_.replay_batch_size && pool_size > 0; ++k) {
                std::size_t position = replay_cursor_ % pool_size;
                replay_cursor_ = (replay_cursor_ + 1) % pool_size;
                for (std::size_t r = 0; r < pool_reservoirs; ++r) {
                    const std::vector<Sample>& stored = reservoirs_[r].samples();
                    if (position < stored.size()) {
                        const Sample& replay = stored[position];
                        const double pred = predict(replay.features);
                        const double teacher_pred = dot(teacher_, replay.features) + teacher_[config_.dimension];
                        step(replay.features, (pred - replay.target) + config_.distill_weight * (pred - teacher_pred));
                        break;
                    }
                    position -= stored.size();
                }
            }
            ++result.examples_processed;
        }
    }

    /* 各例は学習後に一度だけ標本庫へ入れる。 */
    for (const Sample& sample : data) {
        reservoirs_.back().offer(sample);
    }
    result.completed = true;
    return result;
}

void DormantLibrary::end_generation() {
    if (current_ == 0) {
        throw std::invalid_argument("学習中の世代が無いため、凍結できない");
    }
    frozen_.push_back(current_);
    current_ = 0;
    teacher_.clear();
}

double DormantLibrary::mse(const std::vector<Sample>& data) const {
    if (data.empty()) {
        throw std::invalid_argument("平均二乗誤差の計算には1件以上の学習例が必要");
    }
    double sum = 0.0;
    for (const Sample& sample : data) {
        require_sample(sample, config_.dimension);
        const double diff = predict(sample.features) - sample.target;
        sum += diff * diff;
    }
    return sum / static_cast<double>(data.size());
}

std::uint32_t DormantLibrary::owner(std::size_t index) const {
    return owner_.at(index);
}

std::vector<double> DormantLibrary::weights() const {
    return weights_;
}

std::size_t DormantLibrary::replay_size() const noexcept {
    std::size_t total = 0;
    for (const ReplayReservoir& reservoir : reservoirs_) {
        total += reservoir.samples().size();
    }
    return total;
}

std::uint64_t DormantLibrary::model_version() const {
    constexpr std::uint64_t kOffsetBasis = 0xcbf29ce484222325ULL;
    std::uint64_t hash = kOffsetBasis;
    hash = fnv_mix(hash, config_.dimension);
    hash = fnv_mix(hash, config_.replay_capacity_per_generation);
    hash = fnv_mix(hash, config_.replay_batch_size);
    hash = fnv_mix_double(hash, config_.learning_rate);
    hash = fnv_mix_double(hash, config_.distill_weight);
    hash = fnv_mix(hash, config_.epochs);
    hash = fnv_mix(hash, config_.seed);
    for (const double weight : weights_) {
        hash = fnv_mix_double(hash, weight);
    }
    for (const std::uint32_t owner : owner_) {
        hash = fnv_mix(hash, owner);
    }
    for (const double teacher : teacher_) {
        hash = fnv_mix_double(hash, teacher);
    }
    hash = fnv_mix(hash, current_);
    hash = fnv_mix(hash, last_begun_);
    hash = fnv_mix(hash, replay_cursor_);
    hash = fnv_mix(hash, frozen_.size());
    for (const std::uint32_t generation : frozen_) {
        hash = fnv_mix(hash, generation);
    }
    hash = fnv_mix(hash, reservoirs_.size());
    for (const ReplayReservoir& reservoir : reservoirs_) {
        hash = fnv_mix(hash, reservoir.capacity());
        hash = fnv_mix(hash, reservoir.seen());
        hash = fnv_mix(hash, reservoir.samples().size());
        for (const Sample& sample : reservoir.samples()) {
            hash = fnv_mix(hash, sample.generation);
            hash = fnv_mix_double(hash, sample.target);
            hash = fnv_mix(hash, sample.features.size());
            for (const double feature : sample.features) {
                hash = fnv_mix_double(hash, feature);
            }
        }
    }
    return hash;
}

double forgetting_amount(double before_mse, double after_mse) {
    require_finite(before_mse, "学習前の誤差");
    require_finite(after_mse, "学習後の誤差");
    if (before_mse < 0.0 || after_mse < 0.0) {
        throw std::invalid_argument("平均二乗誤差は 0 以上であること");
    }
    return after_mse - before_mse;
}

DormantConfig apply_ablation(const DormantConfig& base, Ablation ablation) {
    DormantConfig config = base;
    switch (ablation) {
    case Ablation::kFull:
        break;
    case Ablation::kNoReplay:
        // 再生バッチを 0 にすると、新例だけで更新する（#557）
        config.replay_batch_size = 0;
        break;
    case Ablation::kNoDistill:
        // 蒸留の重みを 0 にすると、蒸留項が勾配に入らない（#557）
        config.distill_weight = 0.0;
        break;
    }
    return config;
}

UnseenSplit split_unseen_opponents(const std::vector<OpponentRecord>& records,
                                   const std::set<std::uint32_t>& training_opponents) {
    UnseenSplit split;
    // 特徴量の長さは先頭の例に揃える（#557）
    const std::size_t dimension = records.empty() ? 0 : records.front().sample.features.size();
    for (const OpponentRecord& record : records) {
        const Sample& sample = record.sample;
        if (sample.features.size() != dimension) {
            throw std::invalid_argument("学習例の特徴量の長さが揃っていません");
        }
        for (const double value : sample.features) {
            require_finite(value, "特徴量");
        }
        require_finite(sample.target, "教師値");
        if (training_opponents.count(record.opponent) > 0) {
            split.seen.push_back(sample);
        } else {
            split.unseen.push_back(sample);
        }
    }
    return split;
}

} // namespace kadoka::dormant
