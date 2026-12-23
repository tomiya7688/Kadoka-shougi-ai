#include "kadoka/proposal/action_proposal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::proposal {

namespace {

/* {
  "責務": "require_unit_interval: 値が0から1の有限値であることを検証する",
  "処理": ["1: NaNと無限値を拒否する", "2: 0未満または1より大きい値を拒否する"],
  "引数": ["value: 検証する値", "name: エラー文に出す設定名"],
  "戻り値": "なし",
  "エラー": "範囲外または非有限値は std::invalid_argument"
} */
void require_unit_interval(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " は0以上1以下の有限値にしてください");
}

/* {
  "責務": "next_unit: 乱数機から0以上1未満の一様な実数を作る",
  "処理": ["1: 64bit値の上位53bitを取り出す", "2: 2の53乗で割る"],
  "引数": ["engine: 状態を1つ進める乱数機"],
  "戻り値": "0以上1未満の実数",
  "副作用": "engine の状態を1つ進める",
  "補足": "標準の分布クラスは処理系ごとに値が変わるため使わない。同じ seed で同じ値を得るため"
} */
double next_unit(std::mt19937_64& engine) {
    return static_cast<double>(engine() >> 11) * (1.0 / 9007199254740992.0);
}

/* {
  "責務": "next_index: 0以上 count 未満の一様な整数を作る",
  "処理": [
    "1: 2の64乗を count で割り切れる上限を求める",
    "2: 上限未満の値だけを採用し、count で割った余りを返す（拒否法で偏りを除く）"
  ],
  "引数": ["engine: 状態を進める乱数機", "count: 1以上の個数"],
  "戻り値": "0以上 count 未満の index",
  "副作用": "engine の状態を進める"
} */
std::size_t next_index(std::mt19937_64& engine, std::size_t count) {
    const auto n = static_cast<std::uint64_t>(count);
    const std::uint64_t max = std::numeric_limits<std::uint64_t>::max();
    const std::uint64_t limit = max - max % n;
    std::uint64_t value = engine();
    while (value >= limit)
        value = engine();
    return static_cast<std::size_t>(value % n);
}

} /* namespace */

/* {
  "責務": "evaluation_size: 探索が評価する手の数（提案集合と監査手の和）を返す",
  "処理": ["1: proposed の要素数を数える", "2: 監査手があれば1を加える"],
  "引数": [],
  "戻り値": "評価する手の数",
  "副作用": "なし"
} */
std::size_t ActionProposal::evaluation_size() const noexcept {
    return proposed.size() + (audited.has_value() ? 1U : 0U);
}

/* {
  "責務": "reduction_ratio: 合法手数に対する評価手数の割合を返す（候補削減の比較用）",
  "処理": ["1: 合法手数が0なら0を返す", "2: 評価手数を合法手数で割る"],
  "引数": [],
  "戻り値": "0から1の割合。小さいほど候補を削減している",
  "副作用": "なし"
} */
double ActionProposal::reduction_ratio() const noexcept {
    if (legal_count == 0)
        return 0.0;
    return static_cast<double>(evaluation_size()) / static_cast<double>(legal_count);
}

/* {
  "責務": "propose_actions: policyの事前確率から候補集合を選び、提案外の1手を確率的に監査対象へ加える",
  "処理": [
    "1: 設定・不確実性・合法手を検証し、action_id の重複を拒否する",
    "2: 事前確率の高い順（同点は action_id 昇順）に並べる",
    "3: uncertaintyが閾値以上なら expanded_size、未満なら base_size を提案数にし、合法手数で止める",
    "4: seed固定の乱数で監査確率を判定し、成立かつ提案外があれば提案外から一様に1手を選ぶ"
  ],
  "引数": [
    "legal_actions: 合法手と事前確率。空は不可",
    "request: uncertaintyと再現用seed",
    "policy: 提案数・拡張条件・監査確率"
  ],
  "戻り値": "提案集合、監査手、合法手数、拡張の有無",
  "エラー": [
    "空の合法手、負または非有限の事前確率、action_id の重複は std::invalid_argument",
    "提案数が0、expanded_size が base_size 未満、確率や不確実性が0から1の外は std::invalid_argument"
  ],
  "副作用": "引数を変更しない。同じ入力と seed なら同じ結果を返す"
} */
ActionProposal propose_actions(std::span<const ActionPrior> legal_actions, const ProposalRequest& request,
                               const ProposalPolicy& policy) {
    if (policy.base_size == 0)
        throw std::invalid_argument("base_size は1以上にしてください");
    if (policy.expanded_size < policy.base_size)
        throw std::invalid_argument("expanded_size は base_size 以上にしてください");
    require_unit_interval(policy.uncertainty_threshold, "uncertainty_threshold");
    require_unit_interval(policy.audit_probability, "audit_probability");
    require_unit_interval(request.uncertainty, "uncertainty");

    if (legal_actions.empty())
        throw std::invalid_argument("合法手が空です");
    for (const ActionPrior& action : legal_actions) {
        if (!std::isfinite(action.prior) || action.prior < 0.0)
            throw std::invalid_argument("事前確率は0以上の有限値にしてください");
    }

    std::vector<std::uint32_t> ids;
    ids.reserve(legal_actions.size());
    for (const ActionPrior& action : legal_actions)
        ids.push_back(action.action_id);
    std::sort(ids.begin(), ids.end());
    if (std::adjacent_find(ids.begin(), ids.end()) != ids.end())
        throw std::invalid_argument("action_id が重複しています");

    std::vector<ActionPrior> ranked(legal_actions.begin(), legal_actions.end());
    std::sort(ranked.begin(), ranked.end(), [](const ActionPrior& lhs, const ActionPrior& rhs) {
        if (lhs.prior != rhs.prior)
            return lhs.prior > rhs.prior;
        return lhs.action_id < rhs.action_id;
    });

    const bool expanded = request.uncertainty >= policy.uncertainty_threshold;
    const std::size_t wanted = expanded ? policy.expanded_size : policy.base_size;
    const std::size_t proposal_size = std::min(wanted, ranked.size());

    ActionProposal result;
    result.legal_count = ranked.size();
    result.expanded = expanded;
    result.proposed.reserve(proposal_size);
    for (std::size_t i = 0; i < proposal_size; ++i)
        result.proposed.push_back(ranked[i].action_id);

    /* 監査確率の判定には乱数を必ず1回使う。提案外の選択は判定が成立し提案外がある時だけ乱数を使う。 */
    std::mt19937_64 engine(request.seed);
    const bool audit_drawn = next_unit(engine) < policy.audit_probability;
    if (audit_drawn && proposal_size < ranked.size()) {
        const std::size_t outside_count = ranked.size() - proposal_size;
        result.audited = ranked[proposal_size + next_index(engine, outside_count)].action_id;
    }
    return result;
}

} /* namespace kadoka::proposal */
