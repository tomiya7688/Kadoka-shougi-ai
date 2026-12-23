#include "kadoka/merge/task_arithmetic.hpp"

#include <cmath>
#include <cstddef>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::merge {

namespace {

/*
{
  "責務": { "element_count": "形状の各次元の積（要素数）を求める" },
  "処理": ["各次元の大きさを順に掛け合わせる"],
  "引数": { "shape": "テンソルの形状" },
  "戻り値": { "count": "要素数。空の形状は1" },
  "副作用": ["なし"]
}
*/
std::size_t element_count(const std::vector<std::size_t>& shape) {
    // 空の形状はスカラーとして要素数1とする
    std::size_t count = 1;
    for (std::size_t dim : shape) {
        count *= dim;
    }
    return count;
}

/*
{
  "責務": { "check_same_structure": "2つの WeightSet がテンソル数・名前・順序・形状で一致するかを検査する" },
  "処理": [
    "両者の内部整合を validate_weight_set で検査する",
    "テンソル数が一致することを確かめる",
    "各位置でテンソル名と形状が一致することを確かめる"
  ],
  "引数": {
    "lhs": "比較する一方の重み",
    "rhs": "比較するもう一方の重み"
  },
  "戻り値": { "なし": "一致しなければ例外を送出する" },
  "エラー": { "std::invalid_argument": "テンソル数・名前・形状のいずれかが一致しない" },
  "副作用": ["なし"]
}
*/
void check_same_structure(const WeightSet& lhs, const WeightSet& rhs) {
    validate_weight_set(lhs);
    validate_weight_set(rhs);
    if (lhs.size() != rhs.size()) {
        throw std::invalid_argument("テンソル数が一致しません");
    }
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        // 位置ごとに名前と形状を比べ、並びの違いも検出する
        if (lhs[i].name != rhs[i].name) {
            throw std::invalid_argument("テンソル名または順序が一致しません: " + lhs[i].name);
        }
        if (lhs[i].shape != rhs[i].shape) {
            throw std::invalid_argument("テンソルの形状が一致しません: " + lhs[i].name);
        }
    }
}

} // namespace

void validate_weight_set(const WeightSet& weights) {
    // 既に確認したテンソル名を集め、重複と空の名前を検出する
    std::set<std::string> names;
    for (const Tensor& tensor : weights) {
        if (tensor.name.empty()) {
            throw std::invalid_argument("テンソル名が空です");
        }
        if (!names.insert(tensor.name).second) {
            throw std::invalid_argument("テンソル名が重複しています: " + tensor.name);
        }
        if (element_count(tensor.shape) != tensor.values.size()) {
            throw std::invalid_argument("要素数が形状と一致しません: " + tensor.name);
        }
    }
}

WeightSet make_task_vector(const WeightSet& finetuned, const WeightSet& base) {
    check_same_structure(finetuned, base);
    WeightSet task_vector = base;
    for (std::size_t i = 0; i < base.size(); ++i) {
        // 同じ位置の要素同士の差を取り、タスクベクトルの値にする
        for (std::size_t j = 0; j < base[i].values.size(); ++j) {
            const double diff = static_cast<double>(finetuned[i].values[j]) - static_cast<double>(base[i].values[j]);
            task_vector[i].values[j] = static_cast<float>(diff);
        }
    }
    return task_vector;
}

void validate_coefficients(const std::vector<double>& coefficients, std::size_t task_vector_count,
                           const CoefficientLimits& limits) {
    if (limits.min > limits.max) {
        throw std::invalid_argument("係数の範囲の下限が上限より大きくなっています");
    }
    if (coefficients.size() != task_vector_count) {
        throw std::invalid_argument("係数の個数がタスクベクトルの個数と一致しません");
    }
    for (double coefficient : coefficients) {
        // NaN と無限大は範囲比較をすり抜けるため、先に有限性を確かめる
        if (!std::isfinite(coefficient)) {
            throw std::invalid_argument("係数が有限な値ではありません");
        }
        if (coefficient < limits.min || coefficient > limits.max) {
            throw std::invalid_argument("係数が許容範囲の外にあります");
        }
    }
}

WeightSet merge_task_vectors(const WeightSet& base, const std::vector<WeightSet>& task_vectors,
                             const std::vector<double>& coefficients, const CoefficientLimits& limits) {
    validate_coefficients(coefficients, task_vectors.size(), limits);
    for (const WeightSet& task_vector : task_vectors) {
        check_same_structure(task_vector, base);
    }

    WeightSet merged = base;
    for (std::size_t i = 0; i < merged.size(); ++i) {
        // 途中の加算は double で行い、最後に float へ戻す
        for (std::size_t j = 0; j < merged[i].values.size(); ++j) {
            double accumulated = static_cast<double>(base[i].values[j]);
            for (std::size_t k = 0; k < task_vectors.size(); ++k) {
                accumulated += coefficients[k] * static_cast<double>(task_vectors[k][i].values[j]);
            }
            merged[i].values[j] = static_cast<float>(accumulated);
        }
    }
    return merged;
}

} // namespace kadoka::merge
