#include "kadoka/score_fusion/candidate_fusion.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::score_fusion::CandidateDanger;
using kadoka::score_fusion::CatastropheFirstFusion;
using kadoka::score_fusion::CatastropheGateConfig;
using kadoka::score_fusion::HeadWeights;
using kadoka::score_fusion::WeightedCandidateFusion;

/* {
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": ["1: 条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": "なし",
  "エラー": "期待条件が偽なら runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "near: 2つの浮動小数が許容誤差内で等しいかを判定する",
  "処理": ["1: 差の絶対値を許容誤差と比べる"],
  "引数": {"left": "比較する値", "right": "比較する値"},
  "戻り値": "許容誤差内なら true",
  "副作用": "なし"
} */
bool near(const double left, const double right) {
    return std::abs(left - right) < 1e-9;
}

/* {
  "責務": "candidate: 危険評価1件を作る",
  "処理": ["1: 指定された値をそのまま詰める"],
  "引数": {"badness": "手の悪さ", "risk": "危険（欠損可）", "collapse": "大崩壊（欠損可）", "confidence": "信頼度"},
  "戻り値": "危険評価1件",
  "副作用": "なし"
} */
CandidateDanger candidate(const double badness, const std::optional<double> risk, const std::optional<double> collapse,
                          const double confidence = 1.0) {
    CandidateDanger value;
    value.badness = badness;
    value.risk = risk;
    value.collapse = collapse;
    value.confidence = confidence;
    return value;
}

/* {
  "責務": "test_weighted_fused_value: 観測 head の重み付き平均と、欠損の再正規化を確かめる",
  "処理": ["1: 3 head 観測の平均を確かめる", "2: risk 欠損で観測 head の重みに再正規化されることを確かめる", "3: 欠損を0扱いしないことを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_weighted_fused_value() {
    const WeightedCandidateFusion fusion;
    const auto all = fusion.fuse(candidate(0.2, 0.4, 0.6));
    require(all.has_value() && near(*all, 0.4), "three equal-weight heads must average to 0.4");
    const auto missing = fusion.fuse(candidate(0.2, std::nullopt, 0.6));
    require(missing.has_value() && near(*missing, 0.4), "missing risk must be renormalized over observed heads");
    // 欠損を0扱いすると (0.2 + 0.6) / 3 になるため、それと区別できることを確かめる。
    require(!near(*missing, 0.8 / 3.0), "missing risk must not be treated as 0");
    const auto badness_only = fusion.fuse(candidate(0.3, std::nullopt, std::nullopt));
    require(badness_only.has_value() && near(*badness_only, 0.3), "badness alone must be used as is");
}

/* {
  "責務": "test_confidence_pulls_toward_unsafe: 信頼度が低いほど悪い側（1.0）へ寄ることを確かめる",
  "処理": ["1: 信頼度 1 では値がそのまま使われることを確かめる", "2: 信頼度 0.5 では 0.5 と 1.0 の中間になることを確かめる", "3: 信頼度 0 では 1.0 になることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_confidence_pulls_toward_unsafe() {
    const WeightedCandidateFusion fusion;
    require(near(*fusion.fuse(candidate(0.2, std::nullopt, std::nullopt, 1.0)), 0.2),
            "confidence 1 must keep the value");
    require(near(*fusion.fuse(candidate(0.2, std::nullopt, std::nullopt, 0.5)), 0.6),
            "confidence 0.5 must pull the value halfway to 1.0");
    require(near(*fusion.fuse(candidate(0.2, std::nullopt, std::nullopt, 0.0)), 1.0),
            "confidence 0 must give the unsafe value 1.0");
}

/* {
  "責務": "test_weighted_zero_weight_is_nullopt: 観測 head の重みが0の候補は統合できず末尾になることを確かめる",
  "処理": ["1: 全重みが0の統合値が nullopt であることを確かめる", "2: 統合できない候補が末尾になることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_weighted_zero_weight_is_nullopt() {
    const WeightedCandidateFusion fusion(HeadWeights{0.0, 0.0, 0.0});
    require(!fusion.fuse(candidate(0.2, 0.2, 0.2)).has_value(), "zero total weight must not produce a value");
    const std::vector<CandidateDanger> candidates{candidate(0.2, 0.2, 0.2), candidate(0.9, std::nullopt, std::nullopt)};
    const auto order = fusion.rank(candidates);
    require(order.size() == 2 && order[0] == 0 && order[1] == 1,
            "candidates without a value must be ranked last in input order");
}

/* {
  "責務": "test_weighted_rank_and_ties: 加重方式の順位と同点の決定性を確かめる",
  "処理": ["1: 統合値の小さい順に並ぶことを確かめる", "2: 同点は入力順になることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_weighted_rank_and_ties() {
    const WeightedCandidateFusion fusion;
    const std::vector<CandidateDanger> candidates{
        candidate(0.7, 0.7, 0.7),
        candidate(0.1, 0.1, 0.1),
        candidate(0.1, 0.1, 0.1),
    };
    const auto first = fusion.rank(candidates);
    require((first == std::vector<std::size_t>{1, 2, 0}),
            "weighted rank must be ascending with input order as tie break");
    require(fusion.rank(candidates) == first, "rank must be deterministic");
    require(fusion.name() == "candidate_weighted", "weighted name must be candidate_weighted");
}

/* {
  "責務": "test_catastrophe_gate_excludes_before_badness: 重大危険の候補は、badness が低くても安全な候補の後ろへ回ることを確かめる",
  "処理": ["1: risk が閾値以上の候補が後ろへ回ることを確かめる", "2: 重大度の小さい順に並ぶことを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_catastrophe_gate_excludes_before_badness() {
    const CatastropheFirstFusion fusion;
    const std::vector<CandidateDanger> candidates{
        candidate(0.1, 0.6, 0.1), // 0: risk が閾値 0.5 以上なので重大危険
        candidate(0.9, 0.1, 0.1), // 1: 安全に見える候補（badness は高い）
        candidate(0.2, 0.9, 0.1), // 2: 重大危険だが 0 より重大度が高い
    };
    const auto order = fusion.rank(candidates);
    require((order == std::vector<std::size_t>{1, 0, 2}),
            "safe candidate must precede gated ones, gated ones by severity");
    require(fusion.name() == "catastrophe_first", "catastrophe-first name must be catastrophe_first");
}

/* {
  "責務": "test_missing_gate_head_is_not_safe: gate head が欠損した候補を安全扱いしないことを確かめる",
  "処理": ["1: 全 head が揃った安全候補が、欠損の候補より先になることを確かめる", "2: 欠損の候補が、低信頼度の候補より先になることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_missing_gate_head_is_not_safe() {
    const CatastropheFirstFusion fusion(CatastropheGateConfig{0.5, 0.5, 0.5});
    const std::vector<CandidateDanger> candidates{
        candidate(0.0, std::nullopt, 0.0), // 0: risk 欠損。badness は最小だが安全扱いしない
        candidate(0.5, 0.1, 0.1),          // 1: 全 head が揃った安全候補
        candidate(0.0, 0.0, 0.0, 0.0),     // 2: 信頼度0の候補は低信頼度として後ろへ回る
        candidate(0.6, std::nullopt, 0.1), // 3: risk 欠損で badness が高い
    };
    const auto order = fusion.rank(candidates);
    require((order == std::vector<std::size_t>{1, 0, 3, 2}),
            "verified safe first, then missing-head candidates, then low-confidence");
}

/* {
  "責務": "test_confidence_threshold: 最小信頼度の閾値で低信頼度の候補が後ろへ回ることを確かめる",
  "処理": ["1: 閾値 0.5 未満の候補が閾値以上の候補より後ろになることを確かめる", "2: 閾値 0 では信頼度による降格が起きないことを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_confidence_threshold() {
    const CatastropheFirstFusion strict(CatastropheGateConfig{0.5, 0.5, 0.5});
    const std::vector<CandidateDanger> candidates{
        candidate(0.0, 0.1, 0.1, 0.3), // 0: 信頼度が閾値未満。補正 badness は 0.7
        candidate(0.9, 0.1, 0.1, 0.9), // 1: 信頼度が閾値以上。補正 badness は 0.91
    };
    require((strict.rank(candidates) == std::vector<std::size_t>{1, 0}),
            "low confidence must rank after confident candidates");
    const CatastropheFirstFusion lenient;
    require((lenient.rank(candidates) == std::vector<std::size_t>{0, 1}),
            "default threshold 0 must not demote by confidence");
}

/* {
  "責務": "test_rank_is_permutation_and_deterministic: 順位が全候補を1回ずつ含み、同じ入力で同じ結果になることを確かめる",
  "処理": ["1: 順位の件数と重複の無さを確かめる", "2: 同じ入力を2回評価して結果が同じことを確かめる", "3: 全候補が同点でも入力順になることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_rank_is_permutation_and_deterministic() {
    const CatastropheFirstFusion fusion;
    const std::vector<CandidateDanger> candidates{
        candidate(0.3, std::nullopt, std::nullopt),
        candidate(0.3, 0.1, std::nullopt),
        candidate(0.3, 0.1, 0.1),
        candidate(0.3, 0.1, 0.1),
    };
    const auto order = fusion.rank(candidates);
    require(order.size() == candidates.size(), "rank must contain every candidate");
    std::vector<bool> seen(candidates.size(), false);
    for (const auto index : order) {
        require(index < candidates.size() && !seen[index], "rank must be a permutation");
        seen[index] = true;
    }
    require(fusion.rank(candidates) == order, "rank must be deterministic");
    require((order == std::vector<std::size_t>{2, 3, 0, 1}), "ties must keep input order within each tier");
}

/* {
  "責務": "test_invalid_inputs_rejected: 不正な評価値・信頼度・重み・閾値が拒否されることを確かめる",
  "処理": ["1: NaN と範囲外の評価値を拒否することを確かめる", "2: 範囲外の信頼度を拒否することを確かめる", "3: 負または非有限の重みを拒否することを確かめる", "4: 範囲外の閾値を拒否することを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_invalid_inputs_rejected() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const auto rejects_rank = [](const CandidateDanger& value) {
        const CatastropheFirstFusion fusion;
        try {
            (void)fusion.rank(std::vector<CandidateDanger>{value});
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    require(rejects_rank(candidate(nan, std::nullopt, std::nullopt)), "NaN badness must be rejected");
    require(rejects_rank(candidate(1.5, std::nullopt, std::nullopt)), "badness above 1 must be rejected");
    require(rejects_rank(candidate(0.1, 1.5, std::nullopt)), "risk above 1 must be rejected");
    require(rejects_rank(candidate(0.1, std::nullopt, -0.1)), "negative collapse must be rejected");
    require(rejects_rank(candidate(0.1, std::nullopt, std::nullopt, -0.1)), "negative confidence must be rejected");
    require(rejects_rank(candidate(0.1, std::nullopt, std::nullopt, 1.1)), "confidence above 1 must be rejected");

    bool weight_rejected = false;
    try {
        const WeightedCandidateFusion bad(HeadWeights{1.0, -1.0, 1.0});
    } catch (const std::invalid_argument&) {
        weight_rejected = true;
    }
    require(weight_rejected, "negative head weight must be rejected");

    bool gate_rejected = false;
    try {
        const CatastropheFirstFusion bad(CatastropheGateConfig{nan, 0.5, 0.0});
    } catch (const std::invalid_argument&) {
        gate_rejected = true;
    }
    require(gate_rejected, "NaN gate threshold must be rejected");
}

} // namespace

int main() {
    try {
        test_weighted_fused_value();
        test_confidence_pulls_toward_unsafe();
        test_weighted_zero_weight_is_nullopt();
        test_weighted_rank_and_ties();
        test_catastrophe_gate_excludes_before_badness();
        test_missing_gate_head_is_not_safe();
        test_confidence_threshold();
        test_rank_is_permutation_and_deterministic();
        test_invalid_inputs_rejected();
    } catch (const std::exception& error) {
        std::cerr << "candidate_fusion_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
