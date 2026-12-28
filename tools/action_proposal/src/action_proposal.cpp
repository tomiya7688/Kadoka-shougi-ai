#include "kadoka/proposal/action_proposal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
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

/* {
  "責務": "sample_action_subset: 事前確率に比例する重みで、重複なしに候補手をサンプルする（Gumbel-top-k）",
  "処理": [
    "1: 合法手と事前確率を検証し、action_id の重複を拒否する",
    "2: 事前確率が0の手を除き、action_id 昇順に並べる",
    "3: 各手に1つ一様乱数を割り当て、log(事前確率) + Gumbel雑音 の大きい順に並べる（同点は action_id 昇順）",
    "4: 上位 min(subset_size, 候補数) 手を取り、action_id 昇順で返す"
  ],
  "引数": [
    "legal_actions: 合法手と事前確率。空は不可",
    "subset_size: サンプルする手数。1以上",
    "seed: 再現用の乱数初期値"
  ],
  "戻り値": "サンプルした action_id の昇順の列",
  "エラー": "空の合法手、不正な事前確率、重複、subset_size が0、正の事前確率が無い場合は std::invalid_argument",
  "副作用": "引数を変更しない。同じ入力と seed なら同じ結果を返す"
} */
std::vector<std::uint32_t> sample_action_subset(std::span<const ActionPrior> legal_actions, std::size_t subset_size,
                                                std::uint64_t seed) {
    if (subset_size == 0)
        throw std::invalid_argument("subset_size は1以上にしてください");
    if (legal_actions.empty())
        throw std::invalid_argument("合法手が空です");

    std::vector<ActionPrior> sorted(legal_actions.begin(), legal_actions.end());
    for (const ActionPrior& action : sorted) {
        if (!std::isfinite(action.prior) || action.prior < 0.0)
            throw std::invalid_argument("事前確率は0以上の有限値にしてください");
    }
    std::sort(sorted.begin(), sorted.end(),
              [](const ActionPrior& lhs, const ActionPrior& rhs) { return lhs.action_id < rhs.action_id; });
    for (std::size_t i = 1; i < sorted.size(); ++i) {
        if (sorted[i - 1].action_id == sorted[i].action_id)
            throw std::invalid_argument("action_id が重複しています");
    }

    /* 事前確率0の手は確率的にも選ばれないため、サンプル候補から除く。 */
    struct Keyed {
        std::uint32_t action_id;
        double key;
    };
    std::vector<Keyed> keyed;
    keyed.reserve(sorted.size());
    std::mt19937_64 engine(seed);
    for (const ActionPrior& action : sorted) {
        if (action.prior <= 0.0)
            continue;
        /* u は (0, 1) の値にする。0 と 1 を避けるため、半分の刻みを足す。 */
        const double u = (static_cast<double>(engine() >> 11) + 0.5) * (1.0 / 9007199254740992.0);
        const double gumbel = -std::log(-std::log(u));
        keyed.push_back({action.action_id, std::log(action.prior) + gumbel});
    }
    if (keyed.empty())
        throw std::invalid_argument("事前確率が正の合法手がありません");

    std::sort(keyed.begin(), keyed.end(), [](const Keyed& lhs, const Keyed& rhs) {
        if (lhs.key != rhs.key)
            return lhs.key > rhs.key;
        return lhs.action_id < rhs.action_id;
    });

    const std::size_t take = std::min(subset_size, keyed.size());
    std::vector<std::uint32_t> chosen;
    chosen.reserve(take);
    for (std::size_t i = 0; i < take; ++i)
        chosen.push_back(keyed[i].action_id);
    std::sort(chosen.begin(), chosen.end());
    return chosen;
}

/* {
  "責務": "improve_sampled_policy: sampled subset上で、事前確率とQ値から改善後の方策を作る",
  "処理": [
    "1: サンプル集合・温度を検証し、action_id の重複を拒否する",
    "2: 各手の logit を log(事前確率) + Q値 / 温度 とする",
    "3: 最大値を引いてから指数を取り、和で割って確率にする"
  ],
  "引数": [
    "sampled: サンプルした候補手、事前確率、Q値。空は不可",
    "temperature: Q値の重みの温度。0より大きい有限値"
  ],
  "戻り値": "入力と同じ順序の改善後の確率。確率の和は1",
  "エラー": "空の集合、事前確率が0以下または非有限、Q値が非有限、重複、温度が不正、logit が非有限は std::invalid_argument",
  "副作用": "引数を変更しない"
} */
std::vector<ImprovedAction> improve_sampled_policy(std::span<const SampledAction> sampled, double temperature) {
    if (sampled.empty())
        throw std::invalid_argument("サンプル集合が空です");
    if (!std::isfinite(temperature) || temperature <= 0.0)
        throw std::invalid_argument("temperature は0より大きい有限値にしてください");

    std::vector<std::uint32_t> ids;
    ids.reserve(sampled.size());
    std::vector<double> logits;
    logits.reserve(sampled.size());
    for (const SampledAction& action : sampled) {
        if (!std::isfinite(action.prior) || action.prior <= 0.0)
            throw std::invalid_argument("サンプルした手の事前確率は0より大きい有限値にしてください");
        if (!std::isfinite(action.q))
            throw std::invalid_argument("Q値は有限値にしてください");
        const double logit = std::log(action.prior) + action.q / temperature;
        if (!std::isfinite(logit))
            throw std::invalid_argument("logit が非有限です（温度またはQ値が大きすぎます）");
        ids.push_back(action.action_id);
        logits.push_back(logit);
    }
    std::sort(ids.begin(), ids.end());
    if (std::adjacent_find(ids.begin(), ids.end()) != ids.end())
        throw std::invalid_argument("action_id が重複しています");

    /* 最大値を引いてから指数を取り、桁あふれを防ぐ。 */
    const double top = *std::max_element(logits.begin(), logits.end());
    std::vector<double> weights;
    weights.reserve(logits.size());
    double total = 0.0;
    for (const double logit : logits) {
        weights.push_back(std::exp(logit - top));
        total += weights.back();
    }

    std::vector<ImprovedAction> result;
    result.reserve(sampled.size());
    for (std::size_t i = 0; i < sampled.size(); ++i)
        result.push_back({sampled[i].action_id, weights[i] / total});
    return result;
}

/* {
  "責務": "select_proposed_child: 探索の子のうち候補集合（提案集合と監査手）だけから次に訪問する手を選ぶ",
  "処理": [
    "1: 子の action_id の重複と、候補集合の手が子に無いことを拒否する",
    "2: 候補集合の子だけを入力順に残す",
    "3: 監査手が未訪問なら監査手を返し、それ以外は探索戦略に選ばせる"
  ],
  "引数": [
    "proposal: propose_actions の結果",
    "children: 合法手ごとの action_id と子の統計。候補集合の手を全て含むこと",
    "strategy: 子を選ぶ探索戦略（UCT、PUCT など）"
  ],
  "戻り値": "選んだ action_id。候補集合が空なら nullopt",
  "エラー": "action_id の重複、候補集合の手の欠落は std::invalid_argument。統計の不正は strategy の例外",
  "副作用": "引数を変更しない",
  "補足": "探索木の展開と backup の繰り返しは呼び出し側が行う（依存: #210）"
} */
std::optional<std::uint32_t> select_proposed_child(const ActionProposal& proposal,
                                                   std::span<const CandidateChild> children,
                                                   const tree_strategy::TreeSearchStrategy& strategy) {
    std::vector<std::uint32_t> wanted = proposal.proposed;
    if (proposal.audited.has_value())
        wanted.push_back(*proposal.audited);
    std::sort(wanted.begin(), wanted.end());

    std::vector<std::uint32_t> seen;
    seen.reserve(children.size());
    std::vector<std::uint32_t> ids;
    std::vector<tree_strategy::ChildStats> stats;
    for (const CandidateChild& child : children) {
        seen.push_back(child.action_id);
        if (std::binary_search(wanted.begin(), wanted.end(), child.action_id)) {
            ids.push_back(child.action_id);
            stats.push_back(child.stats);
        }
    }
    std::sort(seen.begin(), seen.end());
    if (std::adjacent_find(seen.begin(), seen.end()) != seen.end())
        throw std::invalid_argument("子の action_id が重複しています");
    if (!std::includes(seen.begin(), seen.end(), wanted.begin(), wanted.end()))
        throw std::invalid_argument("候補集合の手が子にありません");

    /* 事前確率が低い監査手はPUCTで選ばれないことがあるため、最初の1回を保証する。 */
    for (const CandidateChild& child : children) {
        if (proposal.audited == child.action_id && child.stats.visits == 0)
            return child.action_id;
    }
    const std::optional<std::size_t> index = strategy.select_child(stats);
    if (!index.has_value())
        return std::nullopt;
    return ids.at(*index);
}

/* {
  "責務": "compare_candidate_reduction: 局面の列に候補提案を適用し、ゲームごとの削減率と参照手の残り方を集計する",
  "処理": [
    "1: 局面ごとに propose_actions を呼ぶ",
    "2: ゲーム名ごとに局面数、合法手数、評価手数、削減率、拡張数、監査数、参照手の数を足す",
    "3: 削減率を局面平均にして、ゲーム名の昇順で返す"
  ],
  "引数": [
    "positions: ゲーム名、合法手と事前確率、uncertainty、seed、任意の参照手。空なら空の結果",
    "policy: 全局面に使う提案の設定"
  ],
  "戻り値": "ゲームごとの集計",
  "エラー": "空のゲーム名、合法手に無い参照手、propose_actions が拒否する入力は std::invalid_argument",
  "副作用": "引数を変更しない"
} */
std::vector<ReductionSummary> compare_candidate_reduction(std::span<const ReductionPosition> positions,
                                                          const ProposalPolicy& policy) {
    std::map<std::string, ReductionSummary> totals;
    for (const ReductionPosition& position : positions) {
        if (position.game.empty())
            throw std::invalid_argument("ゲーム名が空です");
        const ActionProposal result = propose_actions(position.legal_actions, position.request, policy);

        ReductionSummary& summary = totals[position.game];
        summary.game = position.game;
        ++summary.positions;
        summary.legal_total += result.legal_count;
        summary.evaluated_total += result.evaluation_size();
        summary.mean_reduction_ratio += result.reduction_ratio();
        summary.expanded_positions += result.expanded ? 1U : 0U;
        summary.audited_positions += result.audited.has_value() ? 1U : 0U;

        if (!position.reference_action.has_value())
            continue;
        const std::uint32_t reference = *position.reference_action;
        const bool legal =
            std::any_of(position.legal_actions.begin(), position.legal_actions.end(),
                        [reference](const ActionPrior& action) { return action.action_id == reference; });
        if (!legal)
            throw std::invalid_argument("参照手が合法手にありません");
        ++summary.reference_positions;
        if (std::find(result.proposed.begin(), result.proposed.end(), reference) != result.proposed.end())
            ++summary.reference_proposed;
        else if (result.audited == reference)
            ++summary.reference_audited;
    }

    std::vector<ReductionSummary> summaries;
    summaries.reserve(totals.size());
    for (auto& [game, summary] : totals) {
        summary.mean_reduction_ratio /= static_cast<double>(summary.positions);
        summaries.push_back(std::move(summary));
    }
    return summaries;
}

} /* namespace kadoka::proposal */
