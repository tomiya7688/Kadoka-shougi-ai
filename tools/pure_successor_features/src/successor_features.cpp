#include "kadoka/pure_successor_features/successor_features.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::pure_successor_features {

namespace {

// ベクトルが空でなく、全要素が有限であることを確認する。違反なら名前付きの例外を投げる。
void require_finite_nonempty(const FeatureVector& vector, const std::string& name) {
    if (vector.empty()) {
        throw std::invalid_argument(name + " は空にできません");
    }
    for (const double element : vector) {
        if (!std::isfinite(element)) {
            throw std::invalid_argument(name + " に有限でない要素があります");
        }
    }
}

// 2つのベクトルの次元が一致することを確認する。違反なら例外を投げる。
void require_same_dimension(const FeatureVector& expected, const FeatureVector& actual, const std::string& name) {
    if (expected.size() != actual.size()) {
        throw std::invalid_argument(name + " の次元が課題重みと一致しません");
    }
}

} // namespace

double task_value(const FeatureVector& successor_feature, const FeatureVector& task_weight) {
    require_finite_nonempty(successor_feature, "後継特徴量");
    require_finite_nonempty(task_weight, "課題重み");
    require_same_dimension(task_weight, successor_feature, "後継特徴量");

    // 要素ごとの積を先頭から順に加算し、結果を決定的にする。
    double total = 0.0;
    for (std::size_t i = 0; i < task_weight.size(); ++i) {
        total += task_weight[i] * successor_feature[i];
    }
    return total;
}

GpiChoice select_gpi_action(const std::vector<std::vector<FeatureVector>>& successor_features_by_policy,
                            const FeatureVector& task_weight) {
    if (successor_features_by_policy.empty()) {
        throw std::invalid_argument("方策は1つ以上必要です");
    }
    const std::size_t action_count = successor_features_by_policy.front().size();
    if (action_count == 0) {
        throw std::invalid_argument("行動は1つ以上必要です");
    }
    require_finite_nonempty(task_weight, "課題重み");

    // 全方策の行動数と各ベクトルの次元・有限性を、選択の前にまとめて検査する。
    for (const auto& policy_features : successor_features_by_policy) {
        if (policy_features.size() != action_count) {
            throw std::invalid_argument("方策ごとの行動数が揃っていません");
        }
        for (const auto& feature : policy_features) {
            require_finite_nonempty(feature, "後継特徴量");
            require_same_dimension(task_weight, feature, "後継特徴量");
        }
    }

    // 行動を番号順、各行動の中で方策を番号順に走査する。厳密に大きい時だけ更新するため、同点は先に現れた組が残る。
    GpiChoice best{};
    bool has_best = false;
    for (std::size_t action = 0; action < action_count; ++action) {
        for (std::size_t policy = 0; policy < successor_features_by_policy.size(); ++policy) {
            const double value = task_value(successor_features_by_policy[policy][action], task_weight);
            if (!has_best || value > best.value) {
                best = GpiChoice{action, policy, value};
                has_best = true;
            }
        }
    }
    return best;
}

} // namespace kadoka::pure_successor_features
