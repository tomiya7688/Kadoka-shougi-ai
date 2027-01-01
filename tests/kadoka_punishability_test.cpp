#include "kadoka/punishability/punishability.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

/*
{
  "責務": { "check": "条件がfalseならテストを失敗させる" },
  "処理": ["失敗理由を例外で通知する"],
  "引数": { "condition": "検証条件", "message": "失敗理由" },
  "戻り値": { "void": "条件が真なら何も返さない" }
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "near": "2つの実数が許容誤差内で一致するかを判定する" },
  "処理": ["差の絶対値を許容誤差と比較する"],
  "引数": { "a": "比較する値", "b": "比較する値", "tolerance": "許容誤差" },
  "戻り値": { "result": "許容誤差内なら真" }
}
*/
bool near(const double a, const double b, const double tolerance = 1e-12) {
    return std::abs(a - b) <= tolerance;
}

/*
{
  "責務": { "expect_invalid_degree": "度合い計算が不正入力を拒否することを検証する" },
  "処理": ["不正入力で呼び出し、invalid_argument が出ることを確認する"],
  "引数": { "move_value": "候補手の評価", "replies": "応手の評価一覧" },
  "戻り値": { "void": "拒否されれば何も返さない" },
  "エラー": { "std::runtime_error": "拒否されなかったとき" }
}
*/
void expect_invalid_degree(const double move_value, const std::vector<double>& replies) {
    try {
        (void)kadoka::punishability::punishability_degree(move_value, replies);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid input should be rejected");
}

/*
{
  "責務": { "expect_invalid_target": "教師変換が不正な採用条件・入力を拒否することを検証する" },
  "処理": ["不正入力で呼び出し、invalid_argument が出ることを確認する"],
  "引数": {
    "action": "候補手の表記",
    "move_value": "候補手の評価",
    "replies": "応手の評価一覧",
    "config": "採用条件"
  },
  "戻り値": { "void": "拒否されれば何も返さない" },
  "エラー": { "std::runtime_error": "拒否されなかったとき" }
}
*/
void expect_invalid_target(const std::string& action, const double move_value, const std::vector<double>& replies,
                           const kadoka::punishability::PunishabilityConfig& config) {
    try {
        (void)kadoka::punishability::to_punishability_target(action, move_value, replies, config);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid target input should be rejected");
}

/*
{
  "責務": { "expect_invalid_argument": "与えた処理が invalid_argument で入力を拒否することを検証する" },
  "処理": ["処理を実行し、invalid_argument が出ることを確認する"],
  "引数": {
    "fn": "検証する処理",
    "message": "拒否されなかったときの失敗理由"
  },
  "戻り値": { "void": "拒否されれば何も返さない" },
  "エラー": { "std::runtime_error": "拒否されなかったとき" }
}
*/
template <typename Fn> void expect_invalid_argument(Fn&& fn, const char* message) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": { "main": "罰せる度合いの正規化・教師変換・入力検査・CVaR・来歴・hidden false negative・サンプリングをCTestで検証する" },
  "処理": [
    "差の正規化（差を幅2で割る）の既知の値を確認する",
    "報復できない場合（差が0以下）は度合い0になることを確認する",
    "差が値域を超える場合も1に切り詰められることを確認する",
    "閾値未満の手は教師にならず、閾値以上の手は重みを度合いとして教師になることを確認する",
    "非有限値・範囲外・応手が空の入力を拒否することを確認する",
    "CVaR の既知の値、最悪応手との一致、誤差に強い件数の切り上げを確認する",
    "来歴の既知 source の区別と、source 不一致・空の評価器・探索深さ不正の拒否を確認する",
    "hidden false negative を安全判定・実戦結果・度合いの条件どおりに抽出することを確認する",
    "サンプリングが優先度の順・入力順・予算を守り、不正入力を拒否することを確認する"
  ],
  "戻り値": { "exit_code": "成功時は0" }
}
*/
int main() {
    try {
        using kadoka::punishability::punishability_degree;
        using kadoka::punishability::PunishabilityConfig;
        using kadoka::punishability::to_punishability_target;

        const double inf = std::numeric_limits<double>::infinity();
        const double nan = std::numeric_limits<double>::quiet_NaN();

        // 正規化の既知値: 手 0.5、最善応手 -0.5 なら差 1.0 を幅 2 で割り 0.5
        check(near(punishability_degree(0.5, std::vector<double>{-0.5}), 0.5), "degree golden value");
        // 応手が複数なら最小（相手に最も有利な応手）で比較する
        check(near(punishability_degree(0.6, std::vector<double>{0.2, -0.4, 0.5}), 0.5),
              "worst reply must be the minimum");
        // 相手が報復できない（最善応手が手より良い）なら度合い0
        check(near(punishability_degree(0.1, std::vector<double>{0.3}), 0.0), "no punishment gives 0");
        // 差が0の場合も度合い0
        check(near(punishability_degree(0.2, std::vector<double>{0.2}), 0.0), "zero gap gives 0");
        // 値域の両端では差が最大2になり、度合いは1
        check(near(punishability_degree(1.0, std::vector<double>{-1.0}), 1.0), "full range gives 1");
        // 度合いは常に0以上1以下
        check(punishability_degree(-1.0, std::vector<double>{1.0}) == 0.0, "lower clamp");

        // 閾値以上の手は教師になり、重みは度合いと同じ値になる
        const PunishabilityConfig config{0.5};
        const auto adopted = to_punishability_target("7g7f", 0.5, std::vector<double>{-0.5}, config);
        check(adopted.has_value(), "degree above threshold must be adopted");
        check(adopted->candidate_action == "7g7f", "action kept");
        check(near(adopted->degree, 0.5), "degree kept");
        check(near(adopted->weight, adopted->degree), "weight equals degree");
        check(adopted->source == "counterfactual", "source is counterfactual");

        // 閾値未満の手は教師にしない
        const auto rejected = to_punishability_target("2g2f", 0.2, std::vector<double>{-0.2}, config);
        check(!rejected.has_value(), "degree below threshold must be rejected");

        // 度合いが0の手は、閾値0でも教師にしない（重み0の教師を作らない）
        const auto zero = to_punishability_target("1g1f", 0.2, std::vector<double>{0.4}, PunishabilityConfig{0.0});
        check(!zero.has_value(), "zero degree must not become a target even with threshold 0");

        // 入力の検査: 非有限値・範囲外・応手が空を拒否する
        expect_invalid_degree(nan, std::vector<double>{0.0});
        expect_invalid_degree(inf, std::vector<double>{0.0});
        expect_invalid_degree(1.5, std::vector<double>{0.0});
        expect_invalid_degree(0.0, std::vector<double>{nan});
        expect_invalid_degree(0.0, std::vector<double>{-1.5});
        expect_invalid_degree(0.0, std::vector<double>{});

        // 採用条件と候補手の検査
        expect_invalid_target("", 0.5, std::vector<double>{-0.5}, config);
        expect_invalid_target("7g7f", 0.5, std::vector<double>{-0.5}, PunishabilityConfig{nan});
        expect_invalid_target("7g7f", 0.5, std::vector<double>{-0.5}, PunishabilityConfig{-0.1});
        expect_invalid_target("7g7f", 0.5, std::vector<double>{-0.5}, PunishabilityConfig{1.1});

        namespace pun = kadoka::punishability;

        // CVaR の既知値: 下位割合 0.5 なら下位2件（-1, 0）の平均 -0.5
        check(near(pun::reply_cvar(std::vector<double>{0.5, -1.0, 0.0, 1.0}, 0.5), -0.5), "cvar lower half");
        // alpha 1 は全件の平均 (-1 + 0 + 0.5 + 1) / 4 = 0.125
        check(near(pun::reply_cvar(std::vector<double>{0.5, -1.0, 0.0, 1.0}, 1.0), 0.125), "cvar alpha 1 is mean");
        // 下位1件になる小さい alpha は最悪応手と一致する
        check(near(pun::reply_cvar(std::vector<double>{0.5, -1.0, 0.0, 1.0}, 0.2), -1.0), "small alpha is worst reply");
        // 件数10で alpha 0.3 は下位3件（0.0, 0.1, 0.2）の平均 0.1。浮動小数の誤差で件数が増えない
        std::vector<double> ten;
        for (int i = 9; i >= 0; --i)
            ten.push_back(i / 10.0);
        check(near(pun::reply_cvar(ten, 0.3), 0.1), "cvar must not over-count by rounding");
        // CVaR による度合い: 手 0.5、下位半分の平均 -0.5 なら差 1.0 を幅 2 で割り 0.5
        check(near(pun::punishability_degree_cvar(0.5, std::vector<double>{-1.0, 0.0, 0.5, 1.0}, 0.5), 0.5),
              "cvar degree golden value");
        // alpha を十分小さくすると最悪応手の度合いと一致する
        check(near(pun::punishability_degree_cvar(0.6, std::vector<double>{0.2, -0.4, 0.5}, 0.1),
                   punishability_degree(0.6, std::vector<double>{0.2, -0.4, 0.5})),
              "small alpha cvar degree equals worst-case degree");
        // CVaR の不正入力（alpha が範囲外・NaN、応手が空）を拒否する
        expect_invalid_argument([&] { (void)pun::reply_cvar(std::vector<double>{0.0}, 0.0); }, "alpha 0 rejected");
        expect_invalid_argument([&] { (void)pun::reply_cvar(std::vector<double>{0.0}, 1.5); },
                                "alpha above 1 rejected");
        expect_invalid_argument([&] { (void)pun::reply_cvar(std::vector<double>{0.0}, nan); }, "alpha nan rejected");
        expect_invalid_argument([&] { (void)pun::reply_cvar(std::vector<double>{}, 0.5); }, "empty replies rejected");

        // 既知の source は3種類だけ
        check(pun::is_known_source("observed"), "observed is known");
        check(pun::is_known_source("counterfactual"), "counterfactual is known");
        check(pun::is_known_source("proven"), "proven is known");
        check(!pun::is_known_source("guess"), "unknown source is rejected");

        // 来歴: 教師の source と一致する来歴だけを設定できる
        const pun::PunishabilityProvenance provenance{"counterfactual", "engine-a", 3};
        const auto attached = pun::attach_provenance(*adopted, provenance);
        check(attached.provenance.has_value(), "provenance attached");
        check(attached.provenance->evaluator == "engine-a", "provenance evaluator kept");
        check(attached.provenance->search_depth == 3, "provenance depth kept");
        check(!adopted->provenance.has_value(), "source target keeps no provenance");
        expect_invalid_argument(
            [&] { (void)pun::attach_provenance(*adopted, pun::PunishabilityProvenance{"observed", "log", 0}); },
            "provenance source must match target");
        expect_invalid_argument(
            [&] { (void)pun::attach_provenance(*adopted, pun::PunishabilityProvenance{"counterfactual", "", 3}); },
            "empty evaluator rejected");
        expect_invalid_argument(
            [&] {
                (void)pun::attach_provenance(*adopted, pun::PunishabilityProvenance{"counterfactual", "engine-a", 0});
            },
            "counterfactual depth 0 rejected");
        expect_invalid_argument(
            [&] {
                (void)pun::attach_provenance(*adopted, pun::PunishabilityProvenance{"counterfactual", "engine-a", -1});
            },
            "negative depth rejected");
        // observed は探索を伴わないので深さ0でもよい
        const auto observed_target = pun::PunishabilityTarget{"7g7f", 0.5, 0.5, "observed", std::nullopt};
        check(pun::attach_provenance(observed_target, pun::PunishabilityProvenance{"observed", "game-log", 0})
                  .provenance.has_value(),
              "observed provenance with depth 0 accepted");

        // hidden false negative: 安全と判定し、実戦で咎められず、反事実では閾値以上の手だけを抽出する
        const std::vector<pun::ReviewedMove> reviewed{
            {"4e4d", true, false, 0.8},  // 抽出される
            {"6i7h", true, true, 0.8},   // 実戦で咎められたので対象外
            {"3g3f", false, false, 0.9}, // 安全と判定されていないので対象外
            {"5g5f", true, false, 0.1},  // 度合いが閾値未満なので対象外
            {"9g9f", true, false, 0.5},  // 閾値ちょうどは抽出される
        };
        check(pun::mine_hidden_false_negatives(reviewed, config) == std::vector<std::string>{"4e4d", "9g9f"},
              "hidden false negatives extracted in input order");
        expect_invalid_argument(
            [&] { (void)pun::is_hidden_false_negative(pun::ReviewedMove{"", true, false, 0.8}, config); },
            "empty action rejected");
        expect_invalid_argument(
            [&] { (void)pun::is_hidden_false_negative(pun::ReviewedMove{"4e4d", true, false, 1.5}, config); },
            "degree out of range rejected");

        // サンプリング: 優先度 1 安全高確信、2 実戦採用、3 閾値付近、4 不一致大 の順に予算まで選ぶ
        const std::vector<pun::SamplingCandidate> candidates{
            {"a", false, false, 0.5, 0.0},  // どの優先度にも当たらない
            {"b", false, true, 0.5, 0.0},   // 優先度2
            {"c", true, false, 0.5, 0.0},   // 優先度1
            {"d", false, false, 0.05, 0.0}, // 優先度3
            {"e", false, false, 0.5, 0.3},  // 優先度4
            {"f", false, true, 0.5, 0.0},   // 優先度2（入力の順は b の後）
        };
        check(pun::sample_for_relabeling(candidates, 2) == std::vector<std::string>{"c", "b"},
              "budget picks highest priority first");
        check(pun::sample_for_relabeling(candidates, 4) == std::vector<std::string>{"c", "b", "f", "d"},
              "same priority keeps input order");
        check(pun::sample_for_relabeling(candidates, 10) == std::vector<std::string>{"c", "b", "f", "d", "e"},
              "all prioritized candidates within budget");
        check(pun::sample_for_relabeling(candidates, 0).empty(), "zero budget selects nothing");
        expect_invalid_argument(
            [&] {
                const std::vector<pun::SamplingCandidate> bad{{"", true, false, 0.0, 0.0}};
                (void)pun::sample_for_relabeling(bad, 0);
            },
            "empty action rejected even with zero budget");
        expect_invalid_argument(
            [&] {
                const std::vector<pun::SamplingCandidate> bad{{"x", true, false, nan, 0.0}};
                (void)pun::sample_for_relabeling(bad, 1);
            },
            "nan distance rejected");
        expect_invalid_argument(
            [&] {
                const std::vector<pun::SamplingCandidate> bad{{"x", true, false, 0.0, 1.5}};
                (void)pun::sample_for_relabeling(bad, 1);
            },
            "disagreement out of range rejected");
        // false positive 候補: 浅い探索で危険、深い探索で安全な手
        const pun::DepthReview fp{"fp", 0.8, 0.1, 1, 3};
        check(pun::is_false_positive_candidate(fp, config), "shallow danger deep safe is a candidate");
        // 両方で危険な手は false positive 候補にしない
        check(!pun::is_false_positive_candidate(pun::DepthReview{"both", 0.8, 0.7, 1, 3}, config),
              "danger in both depths is not a candidate");
        // 浅い探索で安全な手は候補にしない
        check(!pun::is_false_positive_candidate(pun::DepthReview{"shallowsafe", 0.1, 0.0, 1, 3}, config),
              "shallow safe is not a candidate");
        // 閾値ちょうどの浅い危険は含み、深い閾値ちょうどは危険と判定する（候補にしない）
        check(pun::is_false_positive_candidate(pun::DepthReview{"edge", 0.5, 0.4, 2, 4}, config),
              "shallow threshold is included");
        check(!pun::is_false_positive_candidate(pun::DepthReview{"edge2", 0.9, 0.5, 2, 4}, config),
              "deep threshold counts as danger");
        const std::vector<pun::DepthReview> reviews{fp, pun::DepthReview{"both", 0.8, 0.7, 1, 3},
                                                    pun::DepthReview{"x", 0.6, 0.0, 1, 2}};
        check(pun::mine_false_positive_candidates(reviews, config) == std::vector<std::string>{"fp", "x"},
              "mine keeps input order");
        expect_invalid_argument(
            [&] { (void)pun::is_false_positive_candidate(pun::DepthReview{"", 0.8, 0.1, 1, 3}, config); },
            "empty action rejected");
        expect_invalid_argument(
            [&] { (void)pun::is_false_positive_candidate(pun::DepthReview{"x", nan, 0.1, 1, 3}, config); },
            "nan shallow degree rejected");
        expect_invalid_argument(
            [&] { (void)pun::is_false_positive_candidate(pun::DepthReview{"x", 0.8, 1.5, 1, 3}, config); },
            "deep degree out of range rejected");
        expect_invalid_argument(
            [&] { (void)pun::is_false_positive_candidate(pun::DepthReview{"x", 0.8, 0.1, 3, 3}, config); },
            "deep depth must be greater than shallow depth");
        expect_invalid_argument(
            [&] { (void)pun::is_false_positive_candidate(pun::DepthReview{"x", 0.8, 0.1, 0, 3}, config); },
            "shallow depth must be at least 1");
    } catch (const std::exception& error) {
        std::cerr << "kadoka_punishability_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_punishability_test passed\n";
    return 0;
}
