#include "kadoka/soup/model_soup.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::soup {

namespace {

/*
{
  "責務": {
    "kMinIngredientCount": "統合に必要な checkpoint の最少件数を保持する（1件では統合の意味がない）"
  }
}
*/
constexpr std::size_t kMinIngredientCount = 2;

/*
{
  "責務": {
    "require_finite": "値が有限（NaNや無限大でない）ことを検査する"
  },
  "引数": {
    "value": "検査する値",
    "message": "失敗時の説明"
  },
  "エラー": {
    "std": ":invalid_argument: 値が有限でない場合"
  }
}
*/
void require_finite(double value, const std::string& message) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(message);
    }
}

/*
{
  "責務": {
    "tensor_element_count": "形状から要素数を求め、0や空の次元を拒否する"
  },
  "引数": {
    "shape": "検査する形状"
  },
  "戻り値": [
    "各次元の積（要素数）"
  ],
  "エラー": {
    "std": ":invalid_argument: 形状が空、または0の次元を含む場合"
  },
  "処理": [
    "1: 形状が空なら拒否する",
    "2: 各次元が1以上であることを確かめ、積を求める"
  ]
}
*/
std::size_t tensor_element_count(const std::vector<std::size_t>& shape) {
    if (shape.empty()) {
        throw std::invalid_argument("重みの形状が空です");
    }
    std::size_t count = 1;
    for (const std::size_t dimension : shape) {
        if (dimension == 0) {
            throw std::invalid_argument("重みの形状に0の次元があります");
        }
        count *= dimension;
    }
    return count;
}

/*
{
  "責務": {
    "validate_weight_set": "1つの checkpoint の重みが名前・形状・値について整合しているかを検査する"
  },
  "引数": {
    "weights": "検査する重みの集合"
  },
  "エラー": {
    "std": ":invalid_argument: 重み集合が空、重み名が空、形状が不正、要素数と形状の積が不一致、非有限値を含む場合"
  },
  "処理": [
    "1: 重み集合が空でないことを確かめる",
    "2: 重み名が空でないこと、形状の要素数と値の個数が一致すること、値が有限であることを確かめる"
  ]
}
*/
void validate_weight_set(const WeightSet& weights) {
    if (weights.tensors.empty()) {
        throw std::invalid_argument("重み集合が空です");
    }
    for (const auto& [name, tensor] : weights.tensors) {
        if (name.empty()) {
            throw std::invalid_argument("重みの名前が空です");
        }
        const std::size_t expected = tensor_element_count(tensor.shape);
        if (tensor.values.size() != expected) {
            throw std::invalid_argument("重み " + name + " の値の個数が形状と一致しません");
        }
        for (const double value : tensor.values) {
            require_finite(value, "重み " + name + " に非有限値があります");
        }
    }
}

} // namespace

/*
{
  "責務": {
    "average_weights": "複数 checkpoint の重みを一様に平均した統合候補を作る"
  },
  "引数": {
    "checkpoints": "統合する checkpoint の重み（2件以上、名前と形状が全て一致すること）"
  },
  "戻り値": [
    "重み名ごとに各要素を checkpoint 数で割った平均を持つ WeightSet"
  ],
  "エラー": {
    "std": ":invalid_argument: 件数不足、名前・形状の不一致、値の個数や有限性の不正"
  },
  "処理": [
    "1: 各 checkpoint を単独で検査する",
    "2: 先頭を基準に、名前・形状の一致を確かめる",
    "3: 重み名ごとに checkpoint の順に加算し、件数で割る"
  ]
}
*/
WeightSet average_weights(const std::vector<WeightSet>& checkpoints) {
    if (checkpoints.size() < kMinIngredientCount) {
        throw std::invalid_argument("統合には checkpoint が2件以上必要です");
    }
    // 各 checkpoint が単独で整合しているかを先に確かめる。
    for (const WeightSet& checkpoint : checkpoints) {
        validate_weight_set(checkpoint);
    }

    const WeightSet& reference = checkpoints.front();
    // 全 checkpoint が基準と同じ重み名・同じ形状を持つかを確かめる。
    for (const WeightSet& checkpoint : checkpoints) {
        if (checkpoint.tensors.size() != reference.tensors.size()) {
            throw std::invalid_argument("checkpoint の重み名の集合が一致しません");
        }
        for (const auto& [name, tensor] : checkpoint.tensors) {
            const auto found = reference.tensors.find(name);
            if (found == reference.tensors.end()) {
                throw std::invalid_argument("checkpoint の重み名 " + name + " が基準と一致しません");
            }
            if (found->second.shape != tensor.shape) {
                throw std::invalid_argument("重み " + name + " の形状が checkpoint 間で一致しません");
            }
        }
    }

    // 重み名ごとに、checkpoint の順に加算して件数で割る。加算順を固定して結果を決定的にする。
    WeightSet soup;
    const auto count = static_cast<double>(checkpoints.size());
    for (const auto& [name, reference_tensor] : reference.tensors) {
        WeightTensor averaged;
        averaged.shape = reference_tensor.shape;
        averaged.values.assign(reference_tensor.values.size(), 0.0);
        for (const WeightSet& checkpoint : checkpoints) {
            const std::vector<double>& values = checkpoint.tensors.at(name).values;
            for (std::size_t index = 0; index < values.size(); ++index) {
                averaged.values[index] += values[index];
            }
        }
        for (double& value : averaged.values) {
            value /= count;
        }
        soup.tensors.emplace(name, std::move(averaged));
    }
    return soup;
}

/*
{
  "責務": {
    "decide_soup_adoption": "統合候補を単独 checkpoint と比べ、採用するかを決める"
  },
  "引数": {
    "input": "統合候補と単独の検証値、検証件数、採用の数値条件"
  },
  "戻り値": [
    "採用の可否、最小の差、件数の充足、理由"
  ],
  "エラー": {
    "std": ":invalid_argument: 単独の検証値が2件未満、非有限の検証値、max_drop の不正、検証件数の下限が0の場合"
  },
  "処理": [
    "1: 入力の件数・有限性・許容幅の範囲を検査する",
    "2: 統合候補と各単独の差（統合候補 - 単独）の最小値を求める",
    "3: 件数が下限以上で、最小の差が -max_drop 以上なら採用する"
  ]
}
*/
SoupAdoptionDecision decide_soup_adoption(const SoupAdoptionInput& input) {
    if (input.ingredient_scores.size() < kMinIngredientCount) {
        throw std::invalid_argument("統合候補の判定には単独 checkpoint の検証値が2件以上必要です");
    }
    if (input.policy.min_validation_samples == 0) {
        throw std::invalid_argument("検証件数の下限は1以上である必要があります");
    }
    require_finite(input.policy.max_drop, "max_drop は有限値である必要があります");
    if (input.policy.max_drop < 0.0) {
        throw std::invalid_argument("max_drop は0以上である必要があります");
    }
    require_finite(input.soup_score, "統合候補の検証値は有限値である必要があります");
    for (const double score : input.ingredient_scores) {
        require_finite(score, "単独 checkpoint の検証値は有限値である必要があります");
    }

    SoupAdoptionDecision decision;
    decision.samples_sufficient = input.validation_samples >= input.policy.min_validation_samples;

    // 統合候補と各単独の差（統合候補 - 単独）の最小値を求める。
    decision.worst_gap = input.soup_score - input.ingredient_scores.front();
    for (const double score : input.ingredient_scores) {
        const double gap = input.soup_score - score;
        if (gap < decision.worst_gap) {
            decision.worst_gap = gap;
        }
    }

    const bool within_drop = decision.worst_gap >= -input.policy.max_drop;
    decision.adopted = decision.samples_sufficient && within_drop;

    // 不採用の理由は、件数不足と低下幅超過の順に説明する。
    if (!decision.samples_sufficient) {
        decision.reason = "検証件数が下限に届いていないため不採用です";
    } else if (!within_drop) {
        decision.reason = "統合候補が単独 checkpoint のいずれかを許容幅を超えて下回るため不採用です";
    } else {
        decision.reason = "統合候補は全ての単独 checkpoint を許容幅以内の差で下回らないため採用です";
    }
    return decision;
}

} // namespace kadoka::soup
