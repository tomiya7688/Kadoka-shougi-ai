#include "kadoka/regret_decomposition/regret_decomposition.hpp"

#include "kadoka/minimax_regret/minimax_regret.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_set>

namespace kadoka::regret_decomposition {

namespace {

/* {
  "責務": "値が有限かつ0以上かを判定する",
  "処理": [
    "有限性を確かめる",
    "負でないことを確かめる"
  ],
  "引数": {
    "value": "判定する値"
  },
  "戻り値": {
    "ok": "有限かつ0以上ならtrue"
  },
  "副作用": [],
  "エラー": []
} */
bool is_finite_non_negative(const double value) {
    // 非有限値（NaN・無限大）は比較が不定になるため先に除く。
    return std::isfinite(value) && value >= 0.0;
}

} // namespace

/* {
  "責務": "実際に指した手の悪手の損失（後悔）を、後知恵の最善との差として求める",
  "処理": [
    "realized_regret で差を求める",
    "差が負なら拒否する"
  ],
  "引数": {
    "hindsight_best_value": "後知恵の最善の評価値",
    "played_value": "実際に指した手の評価値"
  },
  "戻り値": {
    "loss": "損失"
  },
  "副作用": [],
  "エラー": [
    "非有限の値、または差が負なら std::invalid_argument"
  ]
} */
double total_loss_of_move(const double hindsight_best_value, const double played_value) {
    const double loss = kadoka::minimax_regret::realized_regret(hindsight_best_value, played_value);
    // 損失は0以上の値として扱う。負の差は後知恵の最善の定義と矛盾するため拒否する。
    if (loss < 0.0)
        throw std::invalid_argument("loss must be non-negative");
    return loss;
}

/* {
  "責務": "寄与の一覧が分解の契約を満たすか検査する",
  "処理": [
    "損失と許容誤差を確かめる",
    "各寄与の名前と値を確かめる",
    "寄与の合計と損失の差を許容誤差と比べる"
  ],
  "引数": {
    "total_loss": "分解する損失",
    "contributions": "要因ごとの寄与",
    "config": "許容誤差"
  },
  "戻り値": {},
  "副作用": [],
  "エラー": [
    "契約違反なら std::invalid_argument"
  ]
} */
void validate_decomposition(const double total_loss, const std::span<const FactorContribution> contributions,
                            const DecompositionConfig& config) {
    if (!is_finite_non_negative(total_loss))
        throw std::invalid_argument("total loss must be finite and non-negative");
    if (!is_finite_non_negative(config.tolerance))
        throw std::invalid_argument("tolerance must be finite and non-negative");

    // 同じ名前の寄与が2つあると割合の対応が曖昧になるため、名前の重複を拒否する。
    std::unordered_set<std::string> names;
    double sum = 0.0;
    for (const FactorContribution& contribution : contributions) {
        if (contribution.factor.empty())
            throw std::invalid_argument("factor name must not be empty");
        if (!names.insert(contribution.factor).second)
            throw std::invalid_argument("factor name must be unique");
        if (!is_finite_non_negative(contribution.value))
            throw std::invalid_argument("contribution value must be finite and non-negative");
        sum += contribution.value;
    }

    // 寄与の合計が損失と許容誤差の範囲で一致することを確かめる。
    if (std::abs(sum - total_loss) > config.tolerance)
        throw std::invalid_argument("sum of contributions must match total loss");
}

/* {
  "責務": "損失全体に占める各要因の割合を求める",
  "処理": [
    "寄与を検査する",
    "寄与の合計が0なら空を返す",
    "各寄与を寄与の合計で割る"
  ],
  "引数": {
    "total_loss": "分解する損失",
    "contributions": "要因ごとの寄与",
    "config": "許容誤差"
  },
  "戻り値": {
    "shares": "要因ごとの割合（入力と同じ順序）"
  },
  "副作用": [],
  "エラー": [
    "契約違反なら std::invalid_argument"
  ]
} */
std::vector<FactorShare> compute_shares(const double total_loss,
                                        const std::span<const FactorContribution> contributions,
                                        const DecompositionConfig& config) {
    validate_decomposition(total_loss, contributions, config);

    double sum = 0.0;
    for (const FactorContribution& contribution : contributions)
        sum += contribution.value;

    // 寄与が全て0なら割合を定義できないため、空の結果を返す。
    if (sum == 0.0)
        return {};

    // 割合は寄与の合計で割るため、許容誤差内の差があっても合計は1になる。
    std::vector<FactorShare> shares;
    shares.reserve(contributions.size());
    for (const FactorContribution& contribution : contributions)
        shares.push_back(FactorShare{contribution.factor, contribution.value / sum});
    return shares;
}

/* {
  "責務": "標準の要因名の一覧を返す",
  "処理": [
    "material・tactical・risk・mobility・king_safety・shape の6件を、この順で返す"
  ],
  "引数": {},
  "戻り値": {
    "names": "標準の要因名の一覧"
  },
  "副作用": [],
  "エラー": []
} */
std::vector<std::string> canonical_factor_names() {
    return {"material", "tactical", "risk", "mobility", "king_safety", "shape"};
}

/* {
  "責務": "名前が標準の要因名の一覧に含まれるかを判定する",
  "処理": [
    "標準の一覧から一致する名前を探す"
  ],
  "引数": {
    "name": "判定する要因名"
  },
  "戻り値": {
    "canonical": "標準の要因名なら true"
  },
  "副作用": [],
  "エラー": []
} */
bool is_canonical_factor(const std::string_view name) {
    const std::vector<std::string> names = canonical_factor_names();
    return std::find(names.begin(), names.end(), name) != names.end();
}

/* {
  "責務": "同じ損失を分解した複数の情報源の寄与を、重みつきの平均の割合へ合成する",
  "処理": [
    "損失と情報源が契約を満たすかを確かめる",
    "各情報源の寄与を compute_shares で検査し、割合を求める",
    "異なる情報源の数と手製の教師の重みの割合を policy と比べる",
    "損失が0なら空を返す",
    "各情報源の割合を重みの比で足し合わせる"
  ],
  "引数": {
    "total_loss": "分解する損失",
    "sources": "情報源ごとの寄与と重み",
    "policy": "情報源の要求と許容誤差"
  },
  "戻り値": {
    "shares": "合成後の割合（最初に現れた順）"
  },
  "副作用": [],
  "エラー": [
    "契約違反なら std::invalid_argument"
  ]
} */
std::vector<FactorShare> merge_source_shares(const double total_loss,
                                             const std::span<const SourcedDecomposition> sources,
                                             const MergePolicy& policy) {
    if (!is_finite_non_negative(total_loss))
        throw std::invalid_argument("total loss must be finite and non-negative");
    if (sources.empty())
        throw std::invalid_argument("at least one source is required");
    if (policy.min_distinct_sources == 0)
        throw std::invalid_argument("min distinct sources must be at least 1");
    if (!std::isfinite(policy.max_handcrafted_weight_share) || policy.max_handcrafted_weight_share < 0.0 ||
        policy.max_handcrafted_weight_share > 1.0)
        throw std::invalid_argument("max handcrafted weight share must be within [0, 1]");

    double total_weight = 0.0;
    double handcrafted_weight = 0.0;
    std::vector<EvidenceSource> distinct;
    std::vector<std::vector<FactorShare>> per_source;
    per_source.reserve(sources.size());
    for (const SourcedDecomposition& source : sources) {
        // 重みが0以下や非有限だと、重みの比が定義できないため拒否する。
        if (!std::isfinite(source.weight) || source.weight <= 0.0)
            throw std::invalid_argument("source weight must be finite and positive");
        // compute_shares が寄与の合計と損失の一致を検査するため、同じ損失を分解していることが保証される。
        per_source.push_back(compute_shares(total_loss, source.contributions, policy.config));
        total_weight += source.weight;
        if (source.source == EvidenceSource::handcrafted_teacher)
            handcrafted_weight += source.weight;
        if (std::find(distinct.begin(), distinct.end(), source.source) == distinct.end())
            distinct.push_back(source.source);
    }

    if (distinct.size() < policy.min_distinct_sources)
        throw std::invalid_argument("not enough distinct evidence sources");
    if (handcrafted_weight / total_weight > policy.max_handcrafted_weight_share)
        throw std::invalid_argument("handcrafted teacher weight exceeds the limit");

    // 損失が0の時は全ての情報源が空の割合を返す。一部だけが空なら割合を定義できず、合成の前提が崩れるため拒否する。
    std::size_t empty_count = 0;
    for (const std::vector<FactorShare>& shares : per_source)
        if (shares.empty())
            ++empty_count;
    if (empty_count == per_source.size())
        return {};
    if (empty_count != 0)
        throw std::invalid_argument("either all or none of the sources may have empty shares");

    std::vector<FactorShare> merged;
    for (std::size_t i = 0; i < sources.size(); ++i) {
        const double ratio = sources[i].weight / total_weight;
        for (const FactorShare& share : per_source[i]) {
            auto found = std::find_if(merged.begin(), merged.end(),
                                      [&share](const FactorShare& item) { return item.factor == share.factor; });
            if (found == merged.end()) {
                merged.push_back(FactorShare{share.factor, 0.0});
                found = merged.end() - 1;
            }
            // 他の情報源に同じ要因がなければ、その情報源では 0 として扱う。
            found->share += ratio * share.share;
        }
    }
    return merged;
}

} // namespace kadoka::regret_decomposition
