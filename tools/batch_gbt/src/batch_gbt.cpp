#include "kadoka/training/batch_gbt.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace kadoka::training {

namespace {

/* 分岐として認める最小の誤差減少量。定数の残差で浮動小数の誤差から分岐しないための下限 */
constexpr double kMinGain = 1e-12;

/* {
  "責務": { "validate_config": "学習設定の値が範囲内かを検査する" },
  "引数": { "config": "検査する学習設定" },
  "戻り値": { "ok": "検査に通ったことを示す（失敗時は例外）" },
  "エラー": { "invalid_argument": "特徴量の数・木の数・深さ・葉の最小件数が0、学習率が(0,1]外、設定の識別子が空の場合" }
} */
void validate_config(const BatchGbtConfig& config) {
    if (config.feature_count == 0 || config.num_trees == 0 || config.max_depth == 0 || config.min_leaf_size == 0) {
        throw std::invalid_argument("batch gbt: 特徴量の数・木の数・深さ・葉の最小件数は1以上にしてください");
    }
    if (!std::isfinite(config.learning_rate) || config.learning_rate <= 0.0 || config.learning_rate > 1.0) {
        throw std::invalid_argument("batch gbt: 学習率は0より大きく1以下の有限値にしてください");
    }
    if (config.config_hash.empty()) {
        throw std::invalid_argument("batch gbt: 設定の識別子が空です");
    }
}

/* {
  "責務": { "validate_examples": "学習データ・検証データの形と値を検査する" },
  "引数": {
    "data": "検査するデータ",
    "feature_count": "期待する特徴量の数"
  },
  "戻り値": { "ok": "検査に通ったことを示す（失敗時は例外）" },
  "エラー": { "invalid_argument": "特徴量の数が一致しない、値が有限でない場合" }
} */
void validate_examples(const std::vector<TrainingExample>& data, std::size_t feature_count) {
    for (const TrainingExample& example : data) {
        if (example.features.size() != feature_count) {
            throw std::invalid_argument("batch gbt: 特徴量の数が設定と一致しません");
        }
        if (!std::isfinite(example.target)) {
            throw std::invalid_argument("batch gbt: 教師値が有限ではありません");
        }
        for (double value : example.features) {
            if (!std::isfinite(value)) {
                throw std::invalid_argument("batch gbt: 特徴量が有限ではありません");
            }
        }
    }
}

/* {
  "責務": { "mean_squared_error": "予測と目的値の平均二乗誤差を返す" },
  "引数": {
    "targets": "目的値",
    "predictions": "予測値（targetsと同じ件数）"
  },
  "戻り値": { "mse": "平均二乗誤差" }
} */
double mean_squared_error(const std::vector<double>& targets, const std::vector<double>& predictions) {
    double total = 0.0;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const double diff = targets[i] - predictions[i];
        total += diff * diff;
    }
    return total / static_cast<double>(targets.size());
}

/* {
  "責務": { "grow_node": "残差の集合から1ノードを作り、誤差を最も減らす分岐で子を再帰的に作る" },
  "処理": [
    "ノードを葉として作り、残差の平均を値にする",
    "深さか件数が上限に達していれば葉のまま返す",
    "各特徴量を値の順（同値は行番号順）に並べて分岐を走査する",
    "葉の最小件数を満たし誤差減少が最大の分岐を選ぶ",
    "行を左（値が閾値以下）と右に分け、それぞれ子を作る"
  ],
  "引数": {
    "nodes": "木のノードの列（追加先）",
    "features": "学習データの特徴量（行ごと）",
    "residuals": "各件の残差",
    "rows": "このノードに属する行番号",
    "depth": "このノードの深さ",
    "max_depth": "木の最大の深さ",
    "min_leaf_size": "葉に必要な最小件数"
  },
  "戻り値": { "index": "作ったノードの位置" }
} */
std::size_t grow_node(BatchGbtTree& nodes, const std::vector<std::vector<double>>& features,
                      const std::vector<double>& residuals, const std::vector<std::size_t>& rows, std::size_t depth,
                      std::size_t max_depth, std::size_t min_leaf_size) {
    const std::size_t index = nodes.size();
    nodes.emplace_back();

    /* 残差の合計と件数から葉の値を決める */
    double total = 0.0;
    for (std::size_t row : rows) {
        total += residuals[row];
    }
    const auto count = static_cast<double>(rows.size());
    nodes[index].value = total / count;

    /* 深さ・件数の上限に達したら葉のまま返す */
    if (depth >= max_depth || rows.size() < 2 * min_leaf_size) {
        return index;
    }

    double best_gain = kMinGain;
    bool found = false;
    std::size_t best_feature = 0;
    double best_threshold = 0.0;
    const std::size_t feature_count = features.empty() ? 0 : features.front().size();

    for (std::size_t feature = 0; feature < feature_count; ++feature) {
        /* 値の順に並べる。同値は行番号で決めて結果を決定的にする */
        std::vector<std::size_t> sorted = rows;
        std::sort(sorted.begin(), sorted.end(), [&](std::size_t a, std::size_t b) {
            if (features[a][feature] != features[b][feature]) {
                return features[a][feature] < features[b][feature];
            }
            return a < b;
        });

        double left_sum = 0.0;
        for (std::size_t k = 0; k + 1 < sorted.size(); ++k) {
            left_sum += residuals[sorted[k]];
            const std::size_t left_count = k + 1;
            const std::size_t right_count = sorted.size() - left_count;

            /* 同じ値の間では分けられないので飛ばす */
            if (features[sorted[k]][feature] == features[sorted[k + 1]][feature]) {
                continue;
            }
            if (left_count < min_leaf_size || right_count < min_leaf_size) {
                continue;
            }

            /* 分岐前後の二乗和の差（誤差の減少量に比例する） */
            const double right_sum = total - left_sum;
            const double gain = left_sum * left_sum / static_cast<double>(left_count) +
                                right_sum * right_sum / static_cast<double>(right_count) - total * total / count;
            if (gain > best_gain) {
                best_gain = gain;
                best_feature = feature;
                best_threshold = features[sorted[k]][feature];
                found = true;
            }
        }
    }

    if (!found) {
        return index;
    }

    /* 行を左右に分ける。元の順序を保つ */
    std::vector<std::size_t> left_rows;
    std::vector<std::size_t> right_rows;
    for (std::size_t row : rows) {
        if (features[row][best_feature] <= best_threshold) {
            left_rows.push_back(row);
        } else {
            right_rows.push_back(row);
        }
    }

    nodes[index].is_leaf = false;
    nodes[index].feature = best_feature;
    nodes[index].threshold = best_threshold;

    /* 子を作ると配列が伸びるので、添字で代入し直す */
    const std::size_t left_index =
        grow_node(nodes, features, residuals, left_rows, depth + 1, max_depth, min_leaf_size);
    nodes[index].left = left_index;
    const std::size_t right_index =
        grow_node(nodes, features, residuals, right_rows, depth + 1, max_depth, min_leaf_size);
    nodes[index].right = right_index;
    return index;
}

} /* namespace */

BatchGbtLearner::BatchGbtLearner(BatchGbtConfig config) : config_(std::move(config)) {
    validate_config(config_);
}

BatchGbtFitReport BatchGbtLearner::fit(const std::vector<TrainingExample>& train,
                                       const std::vector<TrainingExample>& validation) {
    if (train.empty()) {
        throw std::invalid_argument("batch gbt: 学習データが空です");
    }
    validate_examples(train, config_.feature_count);
    validate_examples(validation, config_.feature_count);

    /* 非incremental なので、以前の木は捨てて作り直す */
    trees_.clear();
    fitted_ = false;

    const std::size_t n = train.size();
    std::vector<std::vector<double>> train_features(n);
    std::vector<double> train_targets(n);
    double target_sum = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        train_features[i] = train[i].features;
        train_targets[i] = train[i].target;
        target_sum += train[i].target;
    }
    base_ = target_sum / static_cast<double>(n);

    const std::size_t m = validation.size();
    std::vector<std::vector<double>> valid_features(m);
    std::vector<double> valid_targets(m);
    for (std::size_t j = 0; j < m; ++j) {
        valid_features[j] = validation[j].features;
        valid_targets[j] = validation[j].target;
    }

    std::vector<double> train_predictions(n, base_);
    std::vector<double> valid_predictions(m, base_);
    std::vector<std::size_t> all_rows(n);
    for (std::size_t i = 0; i < n; ++i) {
        all_rows[i] = i;
    }

    /* 検証損失が最良だった木の数と、その損失 */
    std::size_t best_count = 0;
    double best_valid = std::numeric_limits<double>::infinity();
    std::size_t rounds_without_gain = 0;

    for (std::size_t t = 0; t < config_.num_trees; ++t) {
        /* 残差（目的値 - 現在の予測）に木を当てはめる */
        std::vector<double> residuals(n);
        for (std::size_t i = 0; i < n; ++i) {
            residuals[i] = train_targets[i] - train_predictions[i];
        }
        BatchGbtTree nodes;
        grow_node(nodes, train_features, residuals, all_rows, 0, config_.max_depth, config_.min_leaf_size);

        /* learning_rate を掛けて予測を更新する */
        for (std::size_t i = 0; i < n; ++i) {
            train_predictions[i] += config_.learning_rate * tree_predict(nodes, train_features[i]);
        }
        for (std::size_t j = 0; j < m; ++j) {
            valid_predictions[j] += config_.learning_rate * tree_predict(nodes, valid_features[j]);
        }
        trees_.push_back(std::move(nodes));

        if (m == 0) {
            best_count = trees_.size();
            continue;
        }

        /* 検証損失が改善したかで早期停止を判断する */
        const double valid_loss = mean_squared_error(valid_targets, valid_predictions);
        if (valid_loss < best_valid) {
            best_valid = valid_loss;
            best_count = trees_.size();
            rounds_without_gain = 0;
        } else {
            ++rounds_without_gain;
            if (config_.early_stopping_rounds > 0 && rounds_without_gain >= config_.early_stopping_rounds) {
                break;
            }
        }
    }

    /* 早期停止を使う場合は、検証損失が最良だった木の数まで残す */
    if (m > 0 && config_.early_stopping_rounds > 0) {
        trees_.resize(best_count);
    }

    fitted_ = true;
    std::vector<double> final_train(n);
    for (std::size_t i = 0; i < n; ++i) {
        final_train[i] = predict(train_features[i]);
    }
    BatchGbtFitReport report;
    report.trees_used = trees_.size();
    report.train_mse = mean_squared_error(train_targets, final_train);
    report.has_validation = m > 0;
    if (m > 0) {
        std::vector<double> final_valid(m);
        for (std::size_t j = 0; j < m; ++j) {
            final_valid[j] = predict(valid_features[j]);
        }
        report.valid_mse = mean_squared_error(valid_targets, final_valid);
    }
    return report;
}

double BatchGbtLearner::predict(const std::vector<double>& features) const {
    if (!fitted_) {
        throw std::runtime_error("batch gbt: fitを呼ぶ前に予測しました");
    }
    if (features.size() != config_.feature_count) {
        throw std::invalid_argument("batch gbt: 特徴量の数が設定と一致しません");
    }
    for (double value : features) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument("batch gbt: 特徴量が有限ではありません");
        }
    }
    double prediction = base_;
    for (const BatchGbtTree& tree : trees_) {
        prediction += config_.learning_rate * tree_predict(tree, features);
    }
    return prediction;
}

std::size_t BatchGbtLearner::tree_count() const {
    return trees_.size();
}

double BatchGbtLearner::tree_predict(const BatchGbtTree& tree, const std::vector<double>& features) {
    std::size_t node = 0;
    while (!tree[node].is_leaf) {
        node = features[tree[node].feature] <= tree[node].threshold ? tree[node].left : tree[node].right;
    }
    return tree[node].value;
}

} /* namespace kadoka::training */
