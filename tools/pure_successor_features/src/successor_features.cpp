#include "kadoka/pure_successor_features/successor_features.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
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

/* {
  "責務": { "require_finite_result": "有限な入力からの計算結果が桁あふれしていないことを確認する" },
  "引数": { "value": "計算結果" },
  "戻り値": { "value": "有限な計算結果" },
  "エラー": { "std::invalid_argument": "結果が非有限" }
} */
double require_finite_result(const double value) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument("計算結果が有限ではありません");
    }
    return value;
}

/* {
  "責務": { "require_step_size": "学習率が (0, 1] の範囲にあることを確認する" },
  "引数": { "step_size": "学習率 α" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "範囲外または非有限" }
} */
void require_step_size(const double step_size) {
    if (!(step_size > 0.0 && step_size <= 1.0)) {
        throw std::invalid_argument("学習率は0より大きく1以下にしてください");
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
    return require_finite_result(total);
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

FeatureVector update_successor_feature(const FeatureVector& successor_feature, const FeatureVector& feature,
                                       const std::optional<FeatureVector>& next_successor_feature,
                                       const double discount, const double step_size) {
    require_finite_nonempty(successor_feature, "後継特徴量");
    require_finite_nonempty(feature, "特徴量");
    require_same_dimension(successor_feature, feature, "特徴量");
    if (next_successor_feature) {
        require_finite_nonempty(*next_successor_feature, "次の後継特徴量");
        require_same_dimension(successor_feature, *next_successor_feature, "次の後継特徴量");
    }
    if (!(discount >= 0.0 && discount <= 1.0)) {
        throw std::invalid_argument("割引率は0以上1以下にしてください");
    }
    require_step_size(step_size);

    FeatureVector updated(successor_feature.size());
    for (std::size_t i = 0; i < updated.size(); ++i) {
        const double future = next_successor_feature ? discount * (*next_successor_feature)[i] : 0.0;
        const double error = feature[i] + future - successor_feature[i];
        updated[i] = require_finite_result(successor_feature[i] + step_size * error);
    }
    return updated;
}

FeatureVector update_task_weight(const FeatureVector& task_weight, const FeatureVector& feature, const double reward,
                                 const double step_size) {
    require_step_size(step_size);
    if (!std::isfinite(reward)) {
        throw std::invalid_argument("報酬が有限ではありません");
    }
    const double error = reward - task_value(feature, task_weight);

    FeatureVector updated(task_weight.size());
    for (std::size_t i = 0; i < updated.size(); ++i) {
        updated[i] = require_finite_result(task_weight[i] + step_size * error * feature[i]);
    }
    return updated;
}

FeatureVector transfer_task_weight(const FeatureVector& source_weight, const FeatureSchema& source_schema,
                                   const FeatureSchema& target_schema) {
    require_finite_nonempty(source_weight, "課題重み");
    const std::size_t shared = source_schema.abstract_dimension;
    if (shared == 0 || shared != target_schema.abstract_dimension) {
        throw std::invalid_argument("抽象特徴量の数は1以上で、移し元と移し先で同じにしてください");
    }
    // 加算の桁あふれを避けるため、引き算で次元を照合する。
    if (source_weight.size() < shared || source_weight.size() - shared != source_schema.game_specific_dimension) {
        throw std::invalid_argument("課題重みの次元が移し元の境界と一致しません");
    }

    FeatureVector transferred(source_weight.begin(), source_weight.begin() + static_cast<std::ptrdiff_t>(shared));
    transferred.resize(shared + target_schema.game_specific_dimension, 0.0);
    return transferred;
}

std::vector<std::size_t> choose_actions(const std::vector<StateFeatures>& states, const FeatureVector& task_weight) {
    if (states.empty()) {
        throw std::invalid_argument("局面は1つ以上必要です");
    }
    std::vector<std::size_t> actions;
    actions.reserve(states.size());
    for (const auto& state : states) {
        actions.push_back(select_gpi_action(state, task_weight).action_index);
    }
    return actions;
}

double action_disagreement_rate(const std::vector<std::size_t>& first, const std::vector<std::size_t>& second) {
    if (first.empty() || first.size() != second.size()) {
        throw std::invalid_argument("行動列は空でなく、同じ長さにしてください");
    }
    std::size_t different = 0;
    for (std::size_t i = 0; i < first.size(); ++i) {
        if (first[i] != second[i]) {
            ++different;
        }
    }
    return static_cast<double>(different) / static_cast<double>(first.size());
}

TransferReport evaluate_transfer(const std::vector<StateFeatures>& states, const FeatureVector& task_weight,
                                 const FeatureSchema& schema) {
    const FeatureVector abstract_weight = transfer_task_weight(task_weight, schema, schema);
    const std::vector<std::size_t> full = choose_actions(states, task_weight);
    const std::vector<std::size_t> abstract_only = choose_actions(states, abstract_weight);

    double total_regret = 0.0;
    for (std::size_t state = 0; state < states.size(); ++state) {
        // 行動の価値は方策間の最大（GPI）なので、全重みで両方の行動を測り直す。
        const auto value_of = [&](const std::size_t action) {
            double best = task_value(states[state].front()[action], task_weight);
            for (const auto& policy : states[state]) {
                best = std::max(best, task_value(policy[action], task_weight));
            }
            return best;
        };
        total_regret = require_finite_result(total_regret + (value_of(full[state]) - value_of(abstract_only[state])));
    }

    return TransferReport{1.0 - action_disagreement_rate(full, abstract_only),
                          total_regret / static_cast<double>(states.size())};
}

} // namespace kadoka::pure_successor_features
