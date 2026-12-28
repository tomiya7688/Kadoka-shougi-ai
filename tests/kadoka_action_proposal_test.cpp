#include "kadoka/proposal/action_proposal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <vector>

namespace proposal = kadoka::proposal;

/* {
  "責務": "check: 条件がfalseならテストを失敗させる",
  "処理": ["1: 失敗理由を例外で通知する"],
  "引数": ["condition: 検証条件", "message: 失敗理由"],
  "戻り値": "なし"
} */
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "make_legal: 検証用の合法手を作る（action_id は 1 から始まる）",
  "処理": ["1: 事前確率の並びから ActionPrior の列を作る"],
  "引数": ["priors: 合法手ごとの事前確率"],
  "戻り値": "ActionPrior の列"
} */
std::vector<proposal::ActionPrior> make_legal(const std::vector<double>& priors) {
    std::vector<proposal::ActionPrior> legal;
    for (std::size_t i = 0; i < priors.size(); ++i)
        legal.push_back({static_cast<std::uint32_t>(i + 1), priors[i]});
    return legal;
}

/* {
  "責務": "contains: 候補集合に action_id が含まれるかを返す",
  "処理": ["1: 候補を線形に調べる"],
  "引数": ["ids: 候補集合", "id: 探す action_id"],
  "戻り値": "含まれれば true"
} */
bool contains(const std::vector<std::uint32_t>& ids, std::uint32_t id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

/* {
  "責務": "expect_invalid: 不正な入力や設定を拒否することを検証する",
  "処理": ["1: 関数を呼び、std::invalid_argument が出ることを確認する"],
  "引数": ["action: 検証する呼び出し"],
  "戻り値": "なし"
} */
template <typename Action> void expect_invalid(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid input should be rejected");
}

/* {
  "責務": "check_ranking: 事前確率の高い順と同点の action_id 昇順を検査する",
  "処理": [
    "1: 通常時は base_size 個だけを提案し、拡張されないことを確認する",
    "2: 同点は action_id の小さい方が先に並ぶことを確認する",
    "3: 監査確率0では提案外を選ばないことを確認する"
  ],
  "引数": [],
  "戻り値": "なし"
} */
void check_ranking() {
    const auto legal = make_legal({0.1, 0.5, 0.5, 0.3});
    proposal::ProposalPolicy policy;
    policy.base_size = 2;
    policy.audit_probability = 0.0;
    const auto result = proposal::propose_actions(legal, {0.0, 1}, policy);
    check(result.proposed == std::vector<std::uint32_t>({2, 3}), "高い事前確率と同点の順序が違う");
    check(!result.expanded, "uncertainty が閾値未満で拡張された");
    check(!result.audited.has_value(), "監査確率0で監査手が選ばれた");
    check(result.legal_count == 4, "合法手数が違う");
}

/* {
  "責務": "check_expansion: uncertaintyが閾値以上で候補集合が拡張され、合法手数で止まることを検査する",
  "処理": [
    "1: 閾値以上で expanded_size まで広がることを確認する",
    "2: expanded_size が合法手数を超えたら全合法手で止まることを確認する"
  ],
  "引数": [],
  "戻り値": "なし"
} */
void check_expansion() {
    const auto legal = make_legal({0.1, 0.5, 0.5, 0.3});
    proposal::ProposalPolicy policy;
    policy.base_size = 1;
    policy.expanded_size = 3;
    policy.uncertainty_threshold = 0.5;
    policy.audit_probability = 0.0;

    const auto narrow = proposal::propose_actions(legal, {0.49, 7}, policy);
    check(narrow.proposed.size() == 1 && !narrow.expanded, "閾値未満で候補集合が広がった");

    const auto wide = proposal::propose_actions(legal, {0.5, 7}, policy);
    check(wide.expanded, "閾値ちょうどで拡張されなかった");
    check(wide.proposed == std::vector<std::uint32_t>({2, 3, 4}), "拡張後の候補集合が違う");

    policy.expanded_size = 10;
    const auto all = proposal::propose_actions(legal, {1.0, 7}, policy);
    check(all.proposed.size() == 4, "合法手数で止まらなかった");
    check(!all.audited.has_value(), "全合法手を提案した時に監査手が選ばれた");
}

/* {
  "責務": "check_audit: 提案外からの監査が確率と seed に従い、候補の外だけから選ばれることを検査する",
  "処理": [
    "1: 監査確率1では提案外の手が必ず選ばれ、提案集合と重ならないことを確認する",
    "2: 提案外の全ての手が監査の対象になり得ることを確認する",
    "3: 同じ seed は同じ結果、監査確率0.5では約半数が監査されることを確認する"
  ],
  "引数": [],
  "戻り値": "なし"
} */
void check_audit() {
    const auto legal = make_legal({0.9, 0.7, 0.5, 0.3, 0.1});
    proposal::ProposalPolicy policy;
    policy.base_size = 2;
    policy.audit_probability = 1.0;

    std::array<bool, 6> seen{};
    for (std::uint64_t seed = 0; seed < 300; ++seed) {
        const auto result = proposal::propose_actions(legal, {0.0, seed}, policy);
        check(result.audited.has_value(), "監査確率1で監査手が選ばれなかった");
        check(!contains(result.proposed, *result.audited), "監査手が提案集合と重なった");
        seen[*result.audited] = true;
    }
    check(!seen[1] && !seen[2] && seen[3] && seen[4] && seen[5], "監査手が提案外の手だけから選ばれていない");

    policy.audit_probability = 0.5;
    std::size_t audited_count = 0;
    for (std::uint64_t seed = 0; seed < 1000; ++seed) {
        const auto first = proposal::propose_actions(legal, {0.0, seed}, policy);
        const auto second = proposal::propose_actions(legal, {0.0, seed}, policy);
        check(first.audited == second.audited && first.proposed == second.proposed, "同じ seed で結果が変わった");
        if (first.audited.has_value())
            ++audited_count;
    }
    check(audited_count > 400 && audited_count < 600, "監査確率0.5で監査の頻度が大きく外れた");
}

/* {
  "責務": "check_sizes: 評価手数と削減率が提案集合と監査手から正しく求まることを検査する",
  "処理": ["1: 監査なしと監査ありの評価手数と削減率を確認する"],
  "引数": [],
  "戻り値": "なし"
} */
void check_sizes() {
    const auto legal = make_legal({0.9, 0.7, 0.5, 0.3});
    proposal::ProposalPolicy policy;
    policy.base_size = 2;
    policy.audit_probability = 0.0;
    const auto without = proposal::propose_actions(legal, {0.0, 3}, policy);
    check(without.evaluation_size() == 2, "監査なしの評価手数が違う");
    check(std::abs(without.reduction_ratio() - 0.5) < 1e-12, "監査なしの削減率が違う");

    policy.audit_probability = 1.0;
    const auto with = proposal::propose_actions(legal, {0.0, 3}, policy);
    check(with.evaluation_size() == 3, "監査ありの評価手数が違う");
    check(std::abs(with.reduction_ratio() - 0.75) < 1e-12, "監査ありの削減率が違う");

    const proposal::ActionProposal empty{};
    check(empty.reduction_ratio() == 0.0, "合法手数0の削減率が0にならない");
}

/* {
  "責務": "check_invalid: 不正な入力と設定が拒否されることを検査する",
  "処理": ["1: 合法手・事前確率・重複 ID・設定・uncertainty の各不正値を呼び出す"],
  "引数": [],
  "戻り値": "なし"
} */
void check_invalid() {
    const auto legal = make_legal({0.5, 0.5});
    const proposal::ProposalRequest request{0.0, 1};
    const proposal::ProposalPolicy policy{};

    expect_invalid([&] { (void)proposal::propose_actions(std::span<const proposal::ActionPrior>{}, request, policy); });
    expect_invalid([&] {
        const auto bad = make_legal({-0.1, 0.5});
        (void)proposal::propose_actions(bad, request, policy);
    });
    expect_invalid([&] {
        const auto bad = make_legal({std::numeric_limits<double>::quiet_NaN(), 0.5});
        (void)proposal::propose_actions(bad, request, policy);
    });
    expect_invalid([&] {
        const std::vector<proposal::ActionPrior> bad{{5, 0.5}, {5, 0.4}};
        (void)proposal::propose_actions(bad, request, policy);
    });
    expect_invalid([&] { (void)proposal::propose_actions(legal, {1.5, 1}, policy); });
    expect_invalid(
        [&] { (void)proposal::propose_actions(legal, {std::numeric_limits<double>::infinity(), 1}, policy); });

    proposal::ProposalPolicy zero_base = policy;
    zero_base.base_size = 0;
    expect_invalid([&] { (void)proposal::propose_actions(legal, request, zero_base); });

    proposal::ProposalPolicy shrink = policy;
    shrink.base_size = 4;
    shrink.expanded_size = 2;
    expect_invalid([&] { (void)proposal::propose_actions(legal, request, shrink); });

    proposal::ProposalPolicy bad_audit = policy;
    bad_audit.audit_probability = -0.1;
    expect_invalid([&] { (void)proposal::propose_actions(legal, request, bad_audit); });

    proposal::ProposalPolicy bad_threshold = policy;
    bad_threshold.uncertainty_threshold = 1.01;
    expect_invalid([&] { (void)proposal::propose_actions(legal, request, bad_threshold); });
}

/* {
  "責務": "check_sample_subset: Gumbel-top-kサンプルの個数・除外・再現性・頻度と入力検証を検査する",
  "処理": [
    "1: 事前確率0の手が除かれ、個数と昇順が正しいことを確認する",
    "2: 同じ seed で同じ結果、候補が足りなければ全ての正の手を返すことを確認する",
    "3: 事前確率0.9と0.1の2手で、k=1の選択頻度が事前確率に近いことを確認する",
    "4: 不正な入力を拒否することを確認する"
  ],
  "引数": [],
  "戻り値": "なし"
} */
void check_sample_subset() {
    const auto legal = make_legal({0.5, 0.0, 0.3, 0.2});
    const auto subset = proposal::sample_action_subset(legal, 2, 7);
    check(subset.size() == 2, "subset size should match subset_size");
    check(subset[0] < subset[1], "subset should be sorted by action_id without duplicates");
    check(!contains(subset, 2), "zero prior action must not be sampled");
    check(subset == proposal::sample_action_subset(legal, 2, 7), "same seed should give the same subset");

    const auto all = proposal::sample_action_subset(legal, 10, 3);
    check((all == std::vector<std::uint32_t>{1, 3, 4}), "large subset_size should return all positive-prior actions");

    const auto skew = make_legal({0.9, 0.1});
    int hits = 0;
    for (std::uint64_t seed = 1; seed <= 2000; ++seed) {
        if (contains(proposal::sample_action_subset(skew, 1, seed), 1))
            ++hits;
    }
    check(hits > 1700 && hits < 1900, "selection frequency should be close to the prior 0.9");

    expect_invalid([&] { (void)proposal::sample_action_subset(legal, 0, 1); });
    expect_invalid([&] { (void)proposal::sample_action_subset(std::span<const proposal::ActionPrior>{}, 1, 1); });
    expect_invalid([&] { (void)proposal::sample_action_subset(make_legal({0.0, 0.0}), 1, 1); });
    expect_invalid([&] {
        const auto bad = make_legal({std::numeric_limits<double>::quiet_NaN(), 0.5});
        (void)proposal::sample_action_subset(bad, 1, 1);
    });
    expect_invalid([&] {
        const std::vector<proposal::ActionPrior> bad{{5, 0.5}, {5, 0.4}};
        (void)proposal::sample_action_subset(bad, 1, 1);
    });
}

/* {
  "責務": "check_improve_sampled: sampled subset上の改善方策が確率の和1・Q値の単調性・温度の効きを満たすことを検査する",
  "処理": [
    "1: Q値が同じなら事前確率に比例し、和が1になることを確認する",
    "2: Q値が高い手の確率が高くなることを確認する",
    "3: 温度を下げると最大Q値の手に集中することを確認する",
    "4: 不正な入力を拒否することを確認する"
  ],
  "引数": [],
  "戻り値": "なし"
} */
void check_improve_sampled() {
    const std::vector<proposal::SampledAction> same_q{{1, 0.6, 0.0}, {2, 0.4, 0.0}};
    const auto even = proposal::improve_sampled_policy(same_q, 1.0);
    check(std::abs(even[0].probability - 0.6) < 1e-12, "equal Q should keep the prior ratio");
    check(std::abs(even[1].probability - 0.4) < 1e-12, "equal Q should keep the prior ratio");

    const std::vector<proposal::SampledAction> higher{{1, 0.5, 0.0}, {2, 0.5, 1.0}};
    const auto better = proposal::improve_sampled_policy(higher, 1.0);
    check(better[1].probability > better[0].probability, "higher Q should get higher probability");
    check(std::abs(better[0].probability + better[1].probability - 1.0) < 1e-12, "probabilities should sum to 1");

    const std::vector<proposal::SampledAction> sharp{{1, 0.5, 0.0}, {2, 0.5, 0.5}};
    const auto cold = proposal::improve_sampled_policy(sharp, 0.01);
    check(cold[1].probability > 0.999, "low temperature should concentrate on the best Q");

    expect_invalid([&] { (void)proposal::improve_sampled_policy(std::span<const proposal::SampledAction>{}, 1.0); });
    expect_invalid([&] {
        const std::vector<proposal::SampledAction> bad{{1, 0.0, 0.0}, {2, 0.5, 0.0}};
        (void)proposal::improve_sampled_policy(bad, 1.0);
    });
    expect_invalid([&] {
        const std::vector<proposal::SampledAction> bad{{1, 0.5, std::numeric_limits<double>::infinity()}};
        (void)proposal::improve_sampled_policy(bad, 1.0);
    });
    expect_invalid([&] { (void)proposal::improve_sampled_policy(same_q, 0.0); });
    expect_invalid([&] { (void)proposal::improve_sampled_policy(same_q, std::numeric_limits<double>::quiet_NaN()); });
    expect_invalid([&] {
        const std::vector<proposal::SampledAction> huge{{1, 0.5, 1e308}, {2, 0.5, 0.0}};
        (void)proposal::improve_sampled_policy(huge, 1e-10);
    });
    expect_invalid([&] {
        const std::vector<proposal::SampledAction> bad{{3, 0.5, 0.0}, {3, 0.4, 0.0}};
        (void)proposal::improve_sampled_policy(bad, 1.0);
    });
}

/* {
  "責務": "check_select_proposed: 探索の子の選択が候補集合に限られ、未訪問の監査手が先に選ばれることを検査する",
  "処理": [
    "1: 候補外の高いQ値の手が選ばれないことを確認する",
    "2: 未訪問の監査手が先に選ばれ、訪問後は戦略が選ぶことを確認する",
    "3: 空の候補集合、重複、欠落の扱いを確認する"
  ],
  "引数": [],
  "戻り値": "なし"
} */
void check_select_proposed() {
    const kadoka::tree_strategy::PuctStrategy puct(1.0);
    proposal::ActionProposal chosen;
    chosen.proposed = {1, 2};
    std::vector<proposal::CandidateChild> children{
        {1, {1, 0.2, 0.6}}, {2, {1, 0.8, 0.4}}, {3, {1, 100.0, 0.9}}, {4, {0, 0.0, 0.0}}};

    check(proposal::select_proposed_child(chosen, children, puct) == 2U, "候補外の手が選ばれた");

    chosen.audited = 4;
    check(proposal::select_proposed_child(chosen, children, puct) == 4U, "未訪問の監査手が選ばれなかった");
    children[3].stats = {1, -1.0, 0.0};
    check(proposal::select_proposed_child(chosen, children, puct) == 2U, "訪問済みの監査手の扱いが違う");

    check(!proposal::select_proposed_child(proposal::ActionProposal{}, children, puct).has_value(),
          "空の候補集合で手が選ばれた");

    expect_invalid([&] {
        const std::vector<proposal::CandidateChild> duplicate{{1, {}}, {2, {}}, {4, {}}, {4, {}}};
        (void)proposal::select_proposed_child(chosen, duplicate, puct);
    });
    expect_invalid([&] {
        const std::vector<proposal::CandidateChild> missing{{1, {}}, {2, {}}};
        (void)proposal::select_proposed_child(chosen, missing, puct);
    });
}

/* {
  "責務": "check_compare_reduction: ゲームごとの削減率と参照手の残り方の集計を検査する",
  "処理": [
    "1: 2ゲームの局面を集計し、ゲーム名順と各数値を確認する",
    "2: 監査で残った参照手を別に数えることを確認する",
    "3: 空入力と不正入力を確認する"
  ],
  "引数": [],
  "戻り値": "なし"
} */
void check_compare_reduction() {
    proposal::ProposalPolicy policy;
    policy.base_size = 2;
    policy.expanded_size = 3;
    policy.audit_probability = 0.0;

    const std::vector<proposal::ReductionPosition> positions{{"tetris", make_legal({0.4, 0.3, 0.2, 0.1}), {0.0, 1}, 4U},
                                                             {"shogi", make_legal({0.4, 0.3, 0.2, 0.1}), {0.0, 1}, 1U},
                                                             {"shogi", make_legal({0.6, 0.4}), {1.0, 2}, std::nullopt}};
    const auto summaries = proposal::compare_candidate_reduction(positions, policy);
    check(summaries.size() == 2 && summaries[0].game == "shogi" && summaries[1].game == "tetris",
          "ゲームごとの集計順が違う");
    const auto& shogi = summaries[0];
    check(shogi.positions == 2 && shogi.legal_total == 6 && shogi.evaluated_total == 4, "手数の合計が違う");
    check(std::abs(shogi.mean_reduction_ratio - 0.75) < 1e-12, "平均削減率が違う");
    check(shogi.expanded_positions == 1 && shogi.audited_positions == 0, "拡張数または監査数が違う");
    check(shogi.reference_positions == 1 && shogi.reference_proposed == 1, "参照手の集計が違う");
    check(summaries[1].reference_proposed == 0 && summaries[1].reference_audited == 0, "提案外の参照手を数えた");

    policy.audit_probability = 1.0;
    const std::vector<proposal::ReductionPosition> audit{{"chess", make_legal({0.5, 0.3, 0.2}), {0.0, 1}, 3U}};
    const auto audited = proposal::compare_candidate_reduction(audit, policy);
    check(audited[0].reference_audited == 1 && audited[0].reference_proposed == 0, "監査で残った参照手が違う");

    check(proposal::compare_candidate_reduction({}, policy).empty(), "空入力の結果が空でない");
    expect_invalid([&] {
        const std::vector<proposal::ReductionPosition> bad{{"", make_legal({1.0}), {}, std::nullopt}};
        (void)proposal::compare_candidate_reduction(bad, policy);
    });
    expect_invalid([&] {
        const std::vector<proposal::ReductionPosition> bad{{"mahjong", make_legal({1.0}), {}, 9U}};
        (void)proposal::compare_candidate_reduction(bad, policy);
    });
}

/* {
  "責務": "main: 候補集合の選び方、拡張、監査、削減率、入力検証を検査する",
  "処理": [
    "1: 事前確率の順序と拡張を確認する",
    "2: 監査の範囲・再現性・頻度を確認する",
    "3: 評価手数と不正入力の拒否を確認する",
    "4: 候補集合に限った子の選択と、削減の集計を確認する"
  ],
  "引数": ["argc: 引数の数（未使用）", "argv: 引数（未使用）"],
  "戻り値": "成功なら0、失敗なら1"
} */
int main(int, char**) {
    try {
        check_ranking();
        check_expansion();
        check_audit();
        check_sizes();
        check_invalid();
        check_sample_subset();
        check_improve_sampled();
        check_select_proposed();
        check_compare_reduction();
    } catch (const std::exception& error) {
        std::cerr << "action_proposal test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "action_proposal test passed\n";
    return 0;
}
