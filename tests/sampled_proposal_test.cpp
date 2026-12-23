#include "kadoka/sampled_proposal/sampled_proposal.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::sampled_proposal::coverage_mass;
using kadoka::sampled_proposal::expanded_k;
using kadoka::sampled_proposal::importance_corrected_mean;
using kadoka::sampled_proposal::importance_weight;
using kadoka::sampled_proposal::normalize_priors;
using kadoka::sampled_proposal::Proposal;
using kadoka::sampled_proposal::proposal_distribution;
using kadoka::sampled_proposal::ProposalConfig;
using kadoka::sampled_proposal::ProposalSampler;
using kadoka::sampled_proposal::ProposalSource;
using kadoka::sampled_proposal::propose_from;
using kadoka::sampled_proposal::reduction_ratio;
using kadoka::sampled_proposal::validate_config;

/* {
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": "条件が偽なら runtime_error を送出する",
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待条件が偽なら runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "near: 2 つの実数が許容誤差内で等しいかを判定する",
  "処理": "差の絶対値が tolerance 以下か調べる",
  "引数": { "lhs": "比較する値", "rhs": "比較する値", "tolerance": "許容誤差" },
  "戻り値": "許容誤差内なら true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool near(const double lhs, const double rhs, const double tolerance = 1e-12) {
    return std::fabs(lhs - rhs) <= tolerance;
}

/* {
  "責務": "expect_throw: 関数が指定の例外を送出することを確かめる",
  "処理": "関数を呼び、T 型の例外が出なければ runtime_error を送出する",
  "引数": { "action": "呼び出す関数", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "関数の副作用が起きる",
  "エラー": "T が送出されない場合は runtime_error"
} */
template <typename T> void expect_throw(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const T&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "make_config: テスト用の設定値を作る",
  "処理": "全フィールドを明示的に設定する",
  "引数": { "base_k": "通常の引く回数", "max_k": "上限", "step": "拡張する回数", "mix": "一様混合率", "audit": "監査確率" },
  "戻り値": "設定値",
  "副作用": "なし",
  "エラー": "なし"
} */
ProposalConfig make_config(const std::size_t base_k, const std::size_t max_k, const std::size_t step, const double mix,
                           const double audit) {
    ProposalConfig config;
    config.base_k = base_k;
    config.max_k = max_k;
    config.expand_step = step;
    config.uncertainty_threshold = 0.5;
    config.uniform_mix = mix;
    config.audit_rate = audit;
    return config;
}

/* {
  "責務": "test_normalize_priors: 正規化と入力の拒否を検証する",
  "処理": "合計 1 になることと、不正な入力で invalid_argument になることを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_normalize_priors() {
    const std::vector<double> raw{2.0, 1.0, 1.0};
    const std::vector<double> normalized = normalize_priors(raw);
    require(near(normalized[0], 0.5) && near(normalized[1], 0.25) && near(normalized[2], 0.25), "正規化の値が違います");
    expect_throw<std::invalid_argument>([] { normalize_priors(std::vector<double>{}); }, "空を拒否しません");
    expect_throw<std::invalid_argument>([] { normalize_priors(std::vector<double>{1.0, -0.1}); },
                                        "負の値を拒否しません");
    expect_throw<std::invalid_argument>(
        [] { normalize_priors(std::vector<double>{1.0, std::numeric_limits<double>::quiet_NaN()}); },
        "NaN を拒否しません");
    expect_throw<std::invalid_argument>([] { normalize_priors(std::vector<double>{0.0, 0.0}); },
                                        "合計 0 を拒否しません");
}

/* {
  "責務": "test_validate_config: 設定値の範囲検査を検証する",
  "処理": "正しい設定を通し、範囲外の設定を拒否することを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_validate_config() {
    validate_config(make_config(4, 8, 2, 0.1, 0.05));
    expect_throw<std::invalid_argument>([] { validate_config(make_config(0, 8, 2, 0.1, 0.05)); },
                                        "base_k が 0 を拒否しません");
    expect_throw<std::invalid_argument>([] { validate_config(make_config(4, 3, 2, 0.1, 0.05)); },
                                        "max_k < base_k を拒否しません");
    expect_throw<std::invalid_argument>([] { validate_config(make_config(4, 8, 2, 1.5, 0.05)); },
                                        "uniform_mix の範囲外を拒否しません");
    expect_throw<std::invalid_argument>([] { validate_config(make_config(4, 8, 2, 0.1, -0.5)); },
                                        "audit_rate の範囲外を拒否しません");
    ProposalConfig bad_threshold = make_config(4, 8, 2, 0.1, 0.05);
    bad_threshold.uncertainty_threshold = std::numeric_limits<double>::infinity();
    expect_throw<std::invalid_argument>([&] { validate_config(bad_threshold); }, "無限大の閾値を拒否しません");
}

/* {
  "責務": "test_expanded_k: 不確かさに応じて候補集合を広げる量を検証する",
  "処理": "閾値以下は base_k、超えると拡張し max_k で頭打ちになることを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_expanded_k() {
    const ProposalConfig config = make_config(4, 10, 3, 0.0, 0.0);
    require(expanded_k(config, 0.5) == 4, "閾値ちょうどは拡張しない想定です");
    require(expanded_k(config, 0.1) == 4, "低い不確かさで拡張しています");
    require(expanded_k(config, 0.6) == 7, "高い不確かさで base_k + step になりません");
    require(expanded_k(config, 100.0) == 7, "step 1 回分の拡張が正しくありません");
    const ProposalConfig capped = make_config(4, 6, 3, 0.0, 0.0);
    require(expanded_k(capped, 100.0) == 6, "max_k で頭打ちになりません");
    expect_throw<std::invalid_argument>([&] { expanded_k(config, std::numeric_limits<double>::quiet_NaN()); },
                                        "NaN の不確かさを拒否しません");
}

/* {
  "責務": "test_proposal_distribution_and_identity: 提案分布と重要度補正の恒等式を検証する",
  "処理": "β が合計 1 で正、ε=0 で π に一致、ε=1 で一様になり、Σ β ρ f = Σ π f が成り立つことを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_proposal_distribution_and_identity() {
    const std::vector<double> pi{0.5, 0.3, 0.2, 0.0};
    const std::vector<double> same = proposal_distribution(pi, 0.0);
    for (std::size_t i = 0; i < pi.size(); ++i)
        require(near(same[i], pi[i]), "ε=0 で π と一致しません");

    const std::vector<double> uniform = proposal_distribution(pi, 1.0);
    for (const double value : uniform)
        require(near(value, 0.25), "ε=1 で一様になりません");

    const std::vector<double> beta = proposal_distribution(pi, 0.2);
    double total = 0.0;
    for (const double value : beta) {
        require(value > 0.0, "ε>0 で確率 0 の行動が残っています");
        total += value;
    }
    require(near(total, 1.0), "提案分布の合計が 1 になりません");

    // E_β[ρ f] = Σ π f が、行動ごとに正確に成り立つことを確かめる。
    const std::vector<double> values{1.0, -2.0, 4.0, 3.0};
    double expected = 0.0;
    double estimated = 0.0;
    for (std::size_t i = 0; i < pi.size(); ++i) {
        expected += pi[i] * values[i];
        estimated += beta[i] * importance_weight(pi[i], beta[i]) * values[i];
    }
    require(near(expected, estimated), "重要度補正の恒等式が成り立ちません");
}

/* {
  "責務": "test_importance_weight_rejects_invalid: 重要度の不正な入力を拒否することを検証する",
  "処理": "β が 0 や負、π が負の場合に invalid_argument になることを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_importance_weight_rejects_invalid() {
    require(near(importance_weight(0.5, 0.25), 2.0), "ρ の値が違います");
    expect_throw<std::invalid_argument>([] { importance_weight(0.5, 0.0); }, "β=0 を拒否しません");
    expect_throw<std::invalid_argument>([] { importance_weight(-0.1, 0.5); }, "π の負を拒否しません");
}

/* {
  "責務": "test_importance_corrected_mean: 重要度補正付きの推定値を手計算と比べる",
  "処理": "π=[0.5,0.5], β=[0.25,0.75], f=[1,2] で引きが [0,1] のとき 5/3 になることを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_importance_corrected_mean() {
    const std::vector<double> pi{0.5, 0.5};
    const std::vector<double> beta{0.25, 0.75};
    const std::vector<double> values{1.0, 2.0};
    const std::vector<std::size_t> drawn{0, 1};
    require(near(importance_corrected_mean(pi, beta, drawn, values), 5.0 / 3.0, 1e-12),
            "重要度補正付きの平均が手計算と違います");
    const std::vector<std::size_t> none;
    require(importance_corrected_mean(pi, beta, none, values) == 0.0, "空の標本は 0 になる想定です");
    const std::vector<std::size_t> out_of_range{2};
    expect_throw<std::out_of_range>([&] { importance_corrected_mean(pi, beta, out_of_range, values); },
                                    "範囲外の行動を拒否しません");
}

/* {
  "責務": "test_coverage_and_reduction: 被覆率と削減率の計算を検証する",
  "処理": "重複を 1 回だけ数えることと、範囲外・不正な入力の拒否を確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_coverage_and_reduction() {
    const std::vector<double> pi{0.5, 0.3, 0.2};
    const std::vector<std::size_t> actions{0, 2, 0};
    require(near(coverage_mass(pi, actions), 0.7), "被覆率が重複を含んでいます");
    const std::vector<std::size_t> bad{3};
    expect_throw<std::out_of_range>([&] { coverage_mass(pi, bad); }, "範囲外の行動番号を拒否しません");
    require(near(reduction_ratio(10, 3), 0.7), "削減率が違います");
    expect_throw<std::invalid_argument>([] { reduction_ratio(0, 0); }, "行動数 0 を拒否しません");
    expect_throw<std::invalid_argument>([] { reduction_ratio(3, 4); }, "候補数が行動数を超えるのを拒否しません");
}

/* {
  "責務": "test_proposal_well_formed: 候補集合の基本的な性質を検証する",
  "処理": "重複なし・範囲内・引いた回数・提案分布の長さ、監査なしの動きを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_proposal_well_formed() {
    const std::size_t count = 50;
    std::vector<double> priors(count, 0.0);
    for (std::size_t i = 0; i < count; ++i)
        priors[i] = 1.0 + static_cast<double>(i);
    ProposalSampler sampler(make_config(8, 16, 4, 0.2, 0.0), 12345);
    const Proposal proposal = sampler.propose(priors, 0.0);
    require(proposal.k_used == 8 && proposal.draws == 8, "引いた回数が base_k と一致しません");
    require(proposal.sampling_probability.size() == count, "提案分布の長さが N と一致しません");
    require(!proposal.actions.empty() && proposal.actions.size() <= 8, "候補数が範囲外です");
    std::vector<bool> seen(count, false);
    for (const std::size_t action : proposal.actions) {
        require(action < count, "候補の行動番号が範囲外です");
        require(!seen[action], "候補に重複があります");
        seen[action] = true;
    }
    require(!proposal.audit_action.has_value(), "audit_rate=0 で監査されています");
}

/* {
  "責務": "test_deterministic_and_audit: seed の再現性と監査の動きを検証する",
  "処理": "同じ seed で同じ結果になること、確率 0 の行動は引かれないこと、監査手は提案の外になることを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_deterministic_and_audit() {
    const std::vector<double> priors{0.7, 0.2, 0.1, 0.0, 0.0};
    ProposalSampler first(make_config(6, 6, 0, 0.0, 0.5), 7);
    ProposalSampler second(make_config(6, 6, 0, 0.0, 0.5), 7);
    const Proposal a = first.propose(priors, 0.0);
    const Proposal b = second.propose(priors, 0.0);
    require(a.actions == b.actions && a.audit_action == b.audit_action, "同じ seed で結果が変わりました");
    for (const std::size_t action : a.actions)
        require(priors[action] > 0.0, "確率 0 の行動が引かれました");

    // 1 つの行動に集中する方策では、監査手は必ず提案の外から選ばれる。
    const std::vector<double> one_hot{1.0, 0.0, 0.0, 0.0};
    ProposalSampler auditor(make_config(3, 3, 0, 0.0, 1.0), 99);
    const Proposal audited = auditor.propose(one_hot, 0.0);
    require(audited.actions.size() == 1 && audited.actions[0] == 0, "集中した方策で提案が 1 つになりません");
    require(audited.audit_action.has_value(), "audit_rate=1 で監査されません");
    require(*audited.audit_action != 0 && *audited.audit_action < one_hot.size(), "監査手が提案の外ではありません");
}

/* {
  "責務": "test_uncertainty_expands_set: 不確かさが高いと候補集合が広がり、低い時の集合を含むことを検証する",
  "処理": "同じ seed で低い不確かさと高い不確かさを比べ、低い側の候補が高い側の先頭に一致することを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_uncertainty_expands_set() {
    const std::vector<double> priors(50, 1.0 / 50.0);
    const ProposalConfig config = make_config(4, 32, 8, 0.0, 0.0);
    ProposalSampler low(config, 2026);
    ProposalSampler high(config, 2026);
    const Proposal calm = low.propose(priors, 0.1);
    const Proposal uncertain = high.propose(priors, 0.9);
    require(calm.k_used == 4 && uncertain.k_used == 12, "不確かさで引く回数が変わりません");
    require(uncertain.actions.size() >= calm.actions.size(), "拡張した候補集合が小さくなりました");
    for (std::size_t i = 0; i < calm.actions.size(); ++i)
        require(uncertain.actions[i] == calm.actions[i], "低い不確かさの候補が先頭に残りません");
}

/* {
  "責務": "FixedSource: テスト用の固定値の供給元",
  "フィールド": { "priors_": "方策の確率", "uncertainty_": "不確かさ" },
  "副作用": "なし",
  "エラー": "なし"
} */
class FixedSource final : public ProposalSource {
  public:
    /* {
      "責務": "FixedSource: 方策と不確かさを固定して作る",
      "引数": { "priors": "方策の確率", "uncertainty": "不確かさ" },
      "副作用": "なし",
      "エラー": "なし"
    } */
    FixedSource(std::vector<double> priors, double uncertainty)
        : priors_(std::move(priors)), uncertainty_(uncertainty) {}

    /* {
      "責務": "priors: 固定の方策の確率を返す",
      "戻り値": "方策の確率",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] std::vector<double> priors() const override {
        return priors_;
    }

    /* {
      "責務": "uncertainty: 固定の不確かさを返す",
      "戻り値": "不確かさ",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] double uncertainty() const override {
        return uncertainty_;
    }

  private:
    std::vector<double> priors_;
    double uncertainty_;
};

/* {
  "責務": "test_propose_from_source: ProposalSource の口から直接提案できることを検証する",
  "処理": "供給元経由の結果が、同じ値を直接渡した結果と一致することを確かめる",
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と違えば runtime_error"
} */
void test_propose_from_source() {
    const std::vector<double> priors{0.4, 0.3, 0.2, 0.1};
    const FixedSource source(priors, 0.0);
    ProposalSampler via_source(make_config(3, 3, 0, 0.1, 0.3), 5);
    ProposalSampler direct(make_config(3, 3, 0, 0.1, 0.3), 5);
    const Proposal a = propose_from(via_source, source);
    const Proposal b = direct.propose(priors, 0.0);
    require(a.actions == b.actions && a.audit_action == b.audit_action, "供給元経由の結果が一致しません");
}

} // namespace

/* {
  "責務": "main: 候補提案の検証を順に実行し、失敗があれば非0で終了する",
  "処理": "各テストを実行し、例外が出たら失敗として報告する",
  "引数": { "argc": "引数の数（未使用）", "argv": "引数（未使用）" },
  "戻り値": "全て成功なら 0、失敗があれば 1",
  "副作用": "標準出力・標準エラーに結果を出す",
  "エラー": "例外は捕捉して報告する"
} */
int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"normalize_priors", test_normalize_priors},
        {"validate_config", test_validate_config},
        {"expanded_k", test_expanded_k},
        {"proposal_distribution_and_identity", test_proposal_distribution_and_identity},
        {"importance_weight_rejects_invalid", test_importance_weight_rejects_invalid},
        {"importance_corrected_mean", test_importance_corrected_mean},
        {"coverage_and_reduction", test_coverage_and_reduction},
        {"proposal_well_formed", test_proposal_well_formed},
        {"deterministic_and_audit", test_deterministic_and_audit},
        {"uncertainty_expands_set", test_uncertainty_expands_set},
        {"propose_from_source", test_propose_from_source},
    };
    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "PASS " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cerr << "FAIL " << name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
