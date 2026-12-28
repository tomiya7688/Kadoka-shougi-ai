#include "kadoka/score_fusion/score_fusion.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::score_fusion::FusionInput;
using kadoka::score_fusion::WeightedFusion;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [near: 2つの浮動小数が許容誤差内で等しいかを判定する],
//   処理: [1: 差の絶対値を許容誤差と比べる],
//   引数: [lhs: 比較値] [rhs: 比較値],
//   戻り値: [same: 許容誤差内ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-12;
}

// {
//   責務: [test_weighted_average_after_normalization: 尺度で正規化した値の加重平均を確かめる],
//   処理: [1: 尺度の違う2成分を重み付きで統合する] [2: 期待値と一致するか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_weighted_average_after_normalization() {
    WeightedFusion fusion;
    // ML: 200/100=2 を重み1、手書き: 3/1=3 を重み3。 (1*2 + 3*3) / 4 = 2.75
    const std::vector<FusionInput> inputs{{200.0, 100.0, 1.0, 1.0}, {3.0, 1.0, 3.0, 1.0}};
    const auto score = fusion.fuse(inputs);
    require(score.has_value() && near(*score, 2.75), "weighted average after normalization must be 2.75");
    require(fusion.name() == "weighted", "fusion name");
}

// {
//   責務: [test_confidence_scales_weight: 信頼度が重みに掛かることを確かめる],
//   処理: [1: 同じ重みで信頼度だけ違う2成分を統合する] [2: 信頼度の高い成分に寄ることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_confidence_scales_weight() {
    WeightedFusion fusion;
    // 値1の信頼度0.9 と 値0の信頼度0.1。 (0.9*1 + 0.1*0) / 1.0 = 0.9
    const std::vector<FusionInput> inputs{{1.0, 1.0, 1.0, 0.9}, {0.0, 1.0, 1.0, 0.1}};
    const auto score = fusion.fuse(inputs);
    require(score.has_value() && near(*score, 0.9), "confidence must scale the weight");
}

// {
//   責務: [test_missing_component_renormalized: 欠損の成分を外して残りの重みで統合することを確かめる],
//   処理: [1: 1成分を欠損にする] [2: 残りの成分だけの平均になるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_missing_component_renormalized() {
    WeightedFusion fusion;
    const std::vector<FusionInput> inputs{{std::nullopt, 1.0, 5.0, 1.0}, {0.5, 1.0, 1.0, 1.0}};
    const auto score = fusion.fuse(inputs);
    require(score.has_value() && near(*score, 0.5), "missing component must be excluded and weights renormalized");
}

// {
//   責務: [test_no_usable_component_is_nullopt: 使える成分が無いときnulloptを返すことを確かめる],
//   処理: [1: 全て欠損の列と、重みが0の列で呼ぶ] [2: どちらもnulloptか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_no_usable_component_is_nullopt() {
    WeightedFusion fusion;
    const std::vector<FusionInput> all_missing{{std::nullopt, 1.0, 1.0, 1.0}};
    const std::vector<FusionInput> zero_weight{{0.7, 1.0, 0.0, 1.0}};
    const std::vector<FusionInput> empty;
    require(!fusion.fuse(all_missing).has_value(), "all-missing must be nullopt");
    require(!fusion.fuse(zero_weight).has_value(), "zero total weight must be nullopt");
    require(!fusion.fuse(empty).has_value(), "empty input must be nullopt");
}

// {
//   責務: [test_invalid_inputs_rejected: 尺度・重み・信頼度・評価値の不正を拒否することを確かめる],
//   処理: [1: 不正な成分を1つずつ渡す] [2: いずれもinvalid_argumentになるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [例外が出ない場合はruntime_error]
// }
void test_invalid_inputs_rejected() {
    WeightedFusion fusion;
    const auto rejects = [&fusion](const FusionInput& input) {
        try {
            (void)fusion.fuse(std::vector<FusionInput>{input});
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    const double nan = std::numeric_limits<double>::quiet_NaN();
    require(rejects({1.0, 0.0, 1.0, 1.0}), "zero scale must be rejected");
    require(rejects({1.0, -1.0, 1.0, 1.0}), "negative scale must be rejected");
    require(rejects({1.0, 1.0, -0.5, 1.0}), "negative weight must be rejected");
    require(rejects({1.0, 1.0, 1.0, 1.5}), "confidence above 1 must be rejected");
    require(rejects({nan, 1.0, 1.0, 1.0}), "NaN value must be rejected");
}

/* {
  "責務": "[make_input: 正規化済み（尺度1・重み1・信頼度1）の成分を作る]",
  "処理": ["1: 値（欠損可）を持つ成分を尺度1・重み1・信頼度1で作る"],
  "引数": {"value": "[評価値。nulloptなら欠損]"},
  "戻り値": "[作った成分]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
FusionInput make_input(const std::optional<double> value) {
    return FusionInput{value, 1.0, 1.0, 1.0};
}

/* {
  "責務": "[make_candidate: badnessの1成分とrisk・collapseから候補手1件の危険評価を作る]",
  "処理": ["1: badnessを1成分の列にする", "2: risk・collapseを正規化済みの成分にする"],
  "引数": {"badness": "[badnessの値]", "risk": "[riskの値（欠損可）]", "collapse": "[collapseの値（欠損可）]"},
  "戻り値": "[作った候補手の危険評価]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
kadoka::score_fusion::CandidateHeads make_candidate(const std::optional<double> badness,
                                                    const std::optional<double> risk,
                                                    const std::optional<double> collapse) {
    kadoka::score_fusion::CandidateHeads candidate;
    if (badness.has_value())
        candidate.badness.push_back(make_input(badness));
    candidate.risk = make_input(risk);
    candidate.collapse = make_input(collapse);
    return candidate;
}

/* {
  "責務": "[make_ranker: 参照のweighted統合と閾値で順位付け器を作る]",
  "処理": ["1: WeightedFusionを共有ポインタで持つ", "2: 閾値を渡して順位付け器を作る"],
  "引数": {"risk_limit": "[riskの閾値]", "collapse_limit": "[collapseの閾値]"},
  "戻り値": "[順位付け器]",
  "副作用": "[なし]",
  "エラー": "[閾値が非有限ならinvalid_argument]"
} */
kadoka::score_fusion::CatastropheFirstRanker make_ranker(const double risk_limit, const double collapse_limit) {
    return kadoka::score_fusion::CatastropheFirstRanker(std::make_shared<const WeightedFusion>(),
                                                        {risk_limit, collapse_limit});
}

/* {
  "責務": "[test_catastrophe_gate_excludes_before_average: 崩壊の兆候がある候補は平均の良さで復活しないことを確かめる]",
  "処理": ["1: 平均のbadnessが最も低いがriskが閾値以上の候補を置く", "2: 除外されて最後に並ぶか確かめる", "3: 通過した候補が先頭に並ぶか確かめる"],
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[不一致ならruntime_error]"
} */
void test_catastrophe_gate_excludes_before_average() {
    const auto ranker = make_ranker(0.8, 0.9);
    const std::vector<kadoka::score_fusion::CandidateHeads> candidates{
        make_candidate(0.05, 0.85, 0.1),
        make_candidate(0.5, 0.2, 0.1),
        make_candidate(0.3, 0.2, 0.95),
    };
    const auto ranked = ranker.rank(candidates);
    require(ranked.size() == 3, "ranking must keep all candidates");
    require(ranked[0].index == 1 && ranked[0].state == kadoka::score_fusion::RankState::Ranked &&
                near(*ranked[0].score, 0.5),
            "the passing candidate must be ranked first");
    require(ranked[1].index == 0 && ranked[1].state == kadoka::score_fusion::RankState::Excluded &&
                !ranked[1].score.has_value(),
            "high-risk candidate must be excluded even with the lowest badness");
    require(ranked[2].index == 2 && ranked[2].state == kadoka::score_fusion::RankState::Excluded,
            "high-collapse candidate must be excluded");
}

/* {
  "責務": "[test_missing_head_is_not_safe: 欠損のheadを0扱いせず、通過より後ろに置くことを確かめる]",
  "処理": ["1: risk欠損・collapse欠損・badness欠損の候補を置く", "2: いずれもRankedにならないか確かめる", "3: 欠損のあるものは通過した候補より後ろに並ぶか確かめる"],
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[不一致ならruntime_error]"
} */
void test_missing_head_is_not_safe() {
    const auto ranker = make_ranker(0.8, 0.9);
    const std::vector<kadoka::score_fusion::CandidateHeads> candidates{
        make_candidate(0.0, std::nullopt, 0.1),
        make_candidate(0.5, 0.2, 0.1),
        make_candidate(0.1, 0.2, std::nullopt),
        make_candidate(std::nullopt, 0.2, 0.1),
    };
    const auto ranked = ranker.rank(candidates);
    require(ranked.size() == 4, "ranking must keep all candidates");
    require(ranked[0].index == 1 && ranked[0].state == kadoka::score_fusion::RankState::Ranked,
            "only the fully observed candidate may be Ranked");
    require(ranked[1].index == 0 && ranked[1].state == kadoka::score_fusion::RankState::Unobserved &&
                near(*ranked[1].score, 0.0),
            "missing risk must not be treated as safe, even with badness 0");
    require(ranked[2].index == 2 && ranked[2].state == kadoka::score_fusion::RankState::Unobserved &&
                near(*ranked[2].score, 0.1),
            "missing collapse must be Unobserved");
    require(ranked[3].index == 3 && ranked[3].state == kadoka::score_fusion::RankState::Unobserved &&
                !ranked[3].score.has_value(),
            "missing badness must be Unobserved without a score");
}

/* {
  "責務": "[test_deterministic_tie_by_index: 同点の候補は添字順に並び、同じ入力で同じ結果になることを確かめる]",
  "処理": ["1: 同じbadnessの候補を3件置く", "2: 添字順に並ぶか確かめる", "3: 2回呼んで結果が同じか確かめる"],
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[不一致ならruntime_error]"
} */
void test_deterministic_tie_by_index() {
    const auto ranker = make_ranker(0.8, 0.9);
    const std::vector<kadoka::score_fusion::CandidateHeads> candidates{
        make_candidate(0.3, 0.1, 0.1),
        make_candidate(0.3, 0.1, 0.1),
        make_candidate(0.3, 0.1, 0.1),
    };
    const auto first = ranker.rank(candidates);
    const auto second = ranker.rank(candidates);
    require(first.size() == 3 && first[0].index == 0 && first[1].index == 1 && first[2].index == 2,
            "ties must keep the candidate order");
    require(first.size() == second.size(), "repeated ranking must have the same size");
    for (std::size_t i = 0; i < first.size(); ++i)
        require(first[i].index == second[i].index && first[i].state == second[i].state,
                "repeated ranking must be identical");
}

/* {
  "責務": "[test_ranker_rejects_invalid_arguments: 統合方式がnull・閾値が非有限・成分が不正なら拒否することを確かめる]",
  "処理": ["1: nullの統合方式を渡す", "2: 非有限の閾値を渡す", "3: 尺度が0の危険成分を渡す"],
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[拒否されなければruntime_error]"
} */
void test_ranker_rejects_invalid_arguments() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    bool null_rejected = false;
    try {
        (void)kadoka::score_fusion::CatastropheFirstRanker(nullptr, {0.8, 0.9});
    } catch (const std::invalid_argument&) {
        null_rejected = true;
    }
    require(null_rejected, "null badness fusion must be rejected");

    bool limit_rejected = false;
    try {
        (void)make_ranker(nan, 0.9);
    } catch (const std::invalid_argument&) {
        limit_rejected = true;
    }
    require(limit_rejected, "non-finite gate limit must be rejected");

    bool input_rejected = false;
    try {
        auto candidate = make_candidate(0.3, 0.1, 0.1);
        candidate.risk = FusionInput{0.1, 0.0, 1.0, 1.0};
        const std::vector<kadoka::score_fusion::CandidateHeads> candidates{candidate};
        (void)make_ranker(0.8, 0.9).rank(candidates);
    } catch (const std::invalid_argument&) {
        input_rejected = true;
    }
    require(input_rejected, "zero scale in the risk head must be rejected");
}

/* {
  "責務": "[test_max_risk_keeps_danger: max-risk は他の成分の良さで危険を薄めないことを確かめる]",
  "処理": ["1: 低いbadnessと高いcollapseを統合する", "2: 欠損・重み0の扱いを確かめる"],
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[不一致ならruntime_error]"
} */
void test_max_risk_keeps_danger() {
    const kadoka::score_fusion::MaxRiskFusion fusion;
    const auto candidate = make_candidate(0.1, std::nullopt, 0.9);
    const auto score = fusion.fuse(kadoka::score_fusion::danger_inputs(candidate));
    require(score.has_value() && near(*score, 0.9), "max-risk must return the most dangerous head");
    require(!fusion.fuse(std::vector<FusionInput>{{std::nullopt, 1.0, 1.0, 1.0}, {0.5, 1.0, 0.0, 1.0}}).has_value(),
            "max-risk without usable input must be nullopt");
    require(fusion.name() == "max_risk", "max-risk name");
}

/* {
  "責務": "[test_confidence_aware_is_pessimistic: 低信頼度の低い危険度が悲観値へ寄ることを確かめる]",
  "処理": ["1: 単独の低信頼度の成分を統合する", "2: 順位付けで高信頼度の候補が先になることを確かめる", "3: 非有限の悲観値を拒否する"],
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[不一致ならruntime_error]"
} */
void test_confidence_aware_is_pessimistic() {
    using kadoka::score_fusion::ConfidenceAwareFusion;
    const ConfidenceAwareFusion fusion(1.0);
    const std::vector<FusionInput> unsure{{0.0, 1.0, 1.0, 0.2}};
    const auto score = fusion.fuse(unsure);
    require(score.has_value() && near(*score, 0.8), "low confidence must move toward the pessimistic value");
    const auto unknown = ConfidenceAwareFusion().fuse(std::vector<FusionInput>{{0.0, 1.0, 1.0, 0.0}});
    require(unknown.has_value() && near(*unknown, 0.75), "zero confidence must become the default pessimistic value");
    require(!fusion.fuse(std::vector<FusionInput>{}).has_value(), "empty input must be nullopt");
    require(fusion.name() == "confidence_aware", "confidence-aware name");

    const kadoka::score_fusion::CatastropheFirstRanker ranker(std::make_shared<const ConfidenceAwareFusion>(),
                                                              {0.8, 0.9});
    auto shaky = make_candidate(0.0, 0.1, 0.1);
    shaky.badness[0].confidence = 0.1;
    const auto ranked =
        ranker.rank(std::vector<kadoka::score_fusion::CandidateHeads>{shaky, make_candidate(0.3, 0.1, 0.1)});
    require(ranked[0].index == 1, "a confident estimate must beat an unsupported low badness");

    bool rejected = false;
    try {
        (void)ConfidenceAwareFusion(std::numeric_limits<double>::infinity());
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "non-finite pessimistic value must be rejected");
}

/* {
  "責務": "[test_low_confidence_head_is_unobserved: 低信頼度のrisk・collapseは観測済みと扱わず、超過なら除外することを確かめる]",
  "処理": ["1: 最小信頼度を持つゲートで順位付けする", "2: 区分を確かめる", "3: 範囲外の最小信頼度を拒否する"],
  "引数": "[なし]",
  "戻り値": "[]",
  "副作用": "[なし]",
  "エラー": "[不一致ならruntime_error]"
} */
void test_low_confidence_head_is_unobserved() {
    using kadoka::score_fusion::RankState;
    const auto ranker =
        kadoka::score_fusion::CatastropheFirstRanker(std::make_shared<const WeightedFusion>(), {0.8, 0.9, 0.5});
    auto low_risk = make_candidate(0.0, 0.1, 0.1);
    low_risk.risk.confidence = 0.2;
    auto high_risk = make_candidate(0.0, 0.9, 0.1);
    high_risk.risk.confidence = 0.2;
    const auto ranked = ranker.rank(
        std::vector<kadoka::score_fusion::CandidateHeads>{low_risk, high_risk, make_candidate(0.5, 0.1, 0.1)});
    require(ranked[0].index == 2 && ranked[0].state == RankState::Ranked, "confident candidate must be first");
    require(ranked[1].index == 0 && ranked[1].state == RankState::Unobserved, "low confidence must be Unobserved");
    require(ranked[2].index == 1 && ranked[2].state == RankState::Excluded, "low confidence danger must be excluded");

    bool rejected = false;
    try {
        (void)kadoka::score_fusion::CatastropheFirstRanker(std::make_shared<const WeightedFusion>(), {0.8, 0.9, 1.5});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "min_confidence above 1 must be rejected");
}

} // namespace

int main() {
    try {
        test_weighted_average_after_normalization();
        test_confidence_scales_weight();
        test_missing_component_renormalized();
        test_no_usable_component_is_nullopt();
        test_invalid_inputs_rejected();
        test_catastrophe_gate_excludes_before_average();
        test_missing_head_is_not_safe();
        test_deterministic_tie_by_index();
        test_ranker_rejects_invalid_arguments();
        test_max_risk_keeps_danger();
        test_confidence_aware_is_pessimistic();
        test_low_confidence_head_is_unobserved();
    } catch (const std::exception& error) {
        std::cerr << "score_fusion_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
