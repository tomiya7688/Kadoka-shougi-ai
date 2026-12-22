#include "kadoka/mahiru/calibration.hpp"
#include "kadoka/mahiru/distribution.hpp"
#include "kadoka/mahiru/risk_policy.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

using namespace kadoka::mahiru;

/*
{
  "責務": {
    "check": "条件が false ならテストを失敗させる"
  },
  "処理": ["1: 条件を確認する", "2: false なら失敗理由を例外で通知する"],
  "引数": {
    "condition": "検証条件",
    "message": "失敗理由"
  },
  "戻り値": "なし"
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "near": "2つの実数が許容差内で等しいかを判定する"
  },
  "処理": ["1: 差の絶対値が eps 以下か調べる"],
  "引数": {
    "a": "比較する値",
    "b": "比較する値",
    "eps": "許容差"
  },
  "戻り値": "許容差内なら true"
}
*/
bool near(const double a, const double b, const double eps = 1e-9) {
    return std::fabs(a - b) <= eps;
}

/*
{
  "責務": {
    "expect_invalid": "関数が std::invalid_argument を投げることを確認する"
  },
  "処理": ["1: 関数を呼ぶ", "2: invalid_argument が投げられなければ失敗にする"],
  "引数": {
    "f": "検査する関数",
    "message": "失敗理由"
  },
  "戻り値": "なし"
}
*/
template <typename F> void expect_invalid(F f, const char* message) {
    try {
        f();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

// 検査に使う支持点（5ビン、両端と0を含む）
const std::vector<double> kSupport{-1.0, -0.5, 0.0, 0.5, 1.0};

/*
{
  "責務": { "dist": "検査用の支持点と確率から結果分布を作る" },
  "処理": ["1: kSupport と確率から make_outcome_distribution を呼ぶ"],
  "引数": { "p": "5ビンの確率" },
  "戻り値": "検証済みの結果分布"
}
*/
OutcomeDistribution dist(const std::vector<double>& p) {
    return make_outcome_distribution(kSupport, p);
}

/*
{
  "責務": { "candidate": "通常の候補（強制結果なし）を作る" },
  "処理": ["1: 分布を作り、強制結果なしの RiskCandidate を返す"],
  "引数": { "p": "5ビンの確率" },
  "戻り値": "RiskCandidate"
}
*/
RiskCandidate candidate(const std::vector<double>& p) {
    RiskCandidate c;
    c.distribution = dist(p);
    return c;
}

/*
{
  "責務": { "forced_candidate": "強制結果つきの候補を作る" },
  "処理": ["1: 分布と強制結果と手数を設定する"],
  "引数": {
    "p": "5ビンの確率",
    "result": "強制結果",
    "plies": "強制結果までの手数"
  },
  "戻り値": "RiskCandidate"
}
*/
RiskCandidate forced_candidate(const std::vector<double>& p, const ForcedResult result, const int plies) {
    RiskCandidate c;
    c.distribution = dist(p);
    c.forced = result;
    c.forced_plies = plies;
    return c;
}

/*
{
  "責務": { "context": "局面文脈を作る" },
  "処理": ["1: 優勢度と局面段階を設定する"],
  "引数": {
    "advantage": "手番側の評価",
    "phase": "局面段階"
  },
  "戻り値": "RiskContext"
}
*/
RiskContext context(const double advantage, const GamePhase phase = GamePhase::Middle) {
    RiskContext c;
    c.advantage = advantage;
    c.phase = phase;
    return c;
}

/*
{
  "責務": { "test_distribution_separates_same_mean": "同じ平均値でも安定・大崩れ・引き分け・逆転を区別できることを確認する" },
  "処理": [
    "1: 平均0の安定分布と、両端に半分ずつ分かれる分布を作る",
    "2: 平均・分散・下側CVaR・上側CVaRを比べる"
  ],
  "引数": {},
  "戻り値": "なし。失敗時は例外"
}
*/
void test_distribution_separates_same_mean() {
    const OutcomeDistribution stable = dist({0.0, 0.0, 1.0, 0.0, 0.0});
    const OutcomeDistribution risky = dist({0.5, 0.0, 0.0, 0.0, 0.5});
    const DistributionLevels levels{};
    const DistributionMetrics s = measure_distribution(stable, levels, 0.2);
    const DistributionMetrics r = measure_distribution(risky, levels, 0.2);
    check(near(s.expected_value, 0.0) && near(r.expected_value, 0.0), "平均値が一致しません");
    check(near(s.variance, 0.0) && near(r.variance, 1.0), "分散が区別できません");
    check(near(s.cvar_lower, 0.0) && near(r.cvar_lower, -1.0), "下側CVaRが区別できません");
    check(near(s.cvar_upper, 0.0) && near(r.cvar_upper, 1.0), "上側CVaRが区別できません");
    check(near(s.win_probability, 0.0) && near(r.win_probability, 0.5), "勝率が区別できません");
    check(near(r.downside_probability, 0.5) && near(r.comeback_probability, 0.5), "下振れ・逆転の確率が不正です");
    check(near(r.entropy, std::log(2.0) / std::log(5.0)), "正規化エントロピーが不正です");
    check(near(s.entropy, 0.0), "一点分布のエントロピーは0である必要があります");
    check(near(cvar_lower(risky, 1.0), 0.0) && near(cvar_upper(risky, 1.0), 0.0),
          "alpha=1 は平均と一致する必要があります");
}

/*
{
  "責務": { "test_uniform_support_and_quantile": "一様支持点と分位点の計算を確認する" },
  "処理": ["1: 4ビンの中点を確認する", "2: 両端に半分ずつの分布の分位点を確認する"],
  "引数": {},
  "戻り値": "なし。失敗時は例外"
}
*/
void test_uniform_support_and_quantile() {
    const std::vector<double> support = uniform_support(4);
    check(support.size() == 4 && near(support[0], -0.75) && near(support[3], 0.75), "一様支持点が不正です");
    const OutcomeDistribution risky = dist({0.5, 0.0, 0.0, 0.0, 0.5});
    check(near(quantile_value(risky, 0.5), -1.0), "中央分位点が不正です");
    check(near(quantile_value(risky, 0.9), 1.0), "上側分位点が不正です");
}

/*
{
  "責務": { "test_winning_prefers_downside_protection": "優勢では同じ平均なら下振れの小さい候補を選ぶことを確認する" },
  "処理": [
    "1: 平均0.6の大崩れ候補と安定候補を作る",
    "2: 優勢の文脈で選ぶ"
  ],
  "引数": {},
  "戻り値": "なし。失敗時は例外"
}
*/
void test_winning_prefers_downside_protection() {
    const std::vector<RiskCandidate> candidates{
        candidate({0.1, 0.0, 0.0, 0.4, 0.5}), // 平均0.6、下側CVaR -0.25
        candidate({0.0, 0.0, 0.0, 0.8, 0.2}), // 平均0.6、下側CVaR 0.5
    };
    const RiskDecision decision = select_risk_move(candidates, context(0.5), default_risk_policy_params());
    check(decision.regime == RiskRegime::Winning, "優勢の区分になっていません");
    check(decision.index == 1, "優勢で下振れの小さい候補を選んでいません");
    check(decision.reason == SelectionReason::PolicyScore, "理由が不正です");
}

/*
{
  "責務": { "test_even_prefers_win_probability": "互角では平均より勝率を優先することを確認する" },
  "処理": [
    "1: 平均の高いが勝率の低い候補と、勝率1の候補を作る",
    "2: 互角の文脈で選ぶ"
  ],
  "引数": {},
  "戻り値": "なし。失敗時は例外"
}
*/
void test_even_prefers_win_probability() {
    const std::vector<RiskCandidate> candidates{
        candidate({0.0, 0.0, 0.4, 0.0, 0.6}), // 平均0.6、勝率0.6
        candidate({0.0, 0.0, 0.0, 1.0, 0.0}), // 平均0.5、勝率1.0
        candidate({0.3, 0.0, 0.0, 0.0, 0.7}), // 平均0.4、勝率0.7
    };
    const RiskDecision decision = select_risk_move(candidates, context(0.0), default_risk_policy_params());
    check(decision.regime == RiskRegime::Even, "互角の区分になっていません");
    check(decision.index == 1, "互角で勝率の高い候補を選んでいません");
}

/*
{
  "責務": { "test_losing_prefers_upside_tail": "劣勢では同じ平均なら上振れの大きい候補を選ぶことを確認する" },
  "処理": [
    "1: 平均-0.2で上振れのない候補と、上振れのある候補を作る",
    "2: 劣勢の文脈で選ぶ"
  ],
  "引数": {},
  "戻り値": "なし。失敗時は例外"
}
*/
void test_losing_prefers_upside_tail() {
    const std::vector<RiskCandidate> candidates{
        candidate({0.2, 0.0, 0.8, 0.0, 0.0}), // 平均-0.2、上側CVaR 0
        candidate({0.4, 0.0, 0.4, 0.0, 0.2}), // 平均-0.2、上側CVaR 1
    };
    const RiskDecision decision = select_risk_move(candidates, context(-0.5), default_risk_policy_params());
    check(decision.regime == RiskRegime::Losing, "劣勢の区分になっていません");
    check(decision.index == 1, "劣勢で上振れの大きい候補を選んでいません");
}

/*
{
  "責務": { "test_endgame_forced_result_first": "終盤と強制結果の優先順を確認する" },
  "処理": [
    "1: 分布の良い候補と、手数の違う強制勝ち・強制負けを作る",
    "2: 強制勝ちの最短を選ぶことを確認する",
    "3: 強制勝ちがなければ強制負けを避けて分布で選ぶことを確認する"
  ],
  "引数": {},
  "戻り値": "なし。失敗時は例外"
}
*/
void test_endgame_forced_result_first() {
    const std::vector<RiskCandidate> with_win{
        candidate({0.0, 0.0, 0.0, 0.0, 1.0}), // 分布は最良
        forced_candidate({1.0, 0.0, 0.0, 0.0, 0.0}, ForcedResult::Win, 5),
        forced_candidate({1.0, 0.0, 0.0, 0.0, 0.0}, ForcedResult::Win, 3),
        forced_candidate({0.0, 0.0, 0.0, 0.0, 1.0}, ForcedResult::Loss, 2),
    };
    const RiskDecision win = select_risk_move(with_win, context(0.0, GamePhase::Endgame), default_risk_policy_params());
    check(win.regime == RiskRegime::Endgame, "終盤の区分になっていません");
    check(win.index == 2, "強制勝ちの最短を選んでいません");
    check(win.reason == SelectionReason::ForcedWin && near(win.score, 1.0), "強制勝ちの理由が不正です");

    const std::vector<RiskCandidate> no_win{
        candidate({0.0, 0.0, 0.0, 0.0, 1.0}),
        candidate({1.0, 0.0, 0.0, 0.0, 0.0}),
        forced_candidate({0.0, 0.0, 0.0, 0.0, 1.0}, ForcedResult::Loss, 2),
    };
    const RiskDecision policy =
        select_risk_move(no_win, context(0.0, GamePhase::Endgame), default_risk_policy_params());
    check(policy.index == 0, "強制負けを避けて分布で選んでいません");
    check(policy.reason == SelectionReason::PolicyScore, "終盤の理由が不正です");
}

/*
{
  "責務": { "test_all_forced_loss_delays_longest": "全候補が強制負けなら、負けを最も遅らせる候補を選ぶことを確認する" },
  "処理": ["1: 手数の違う強制負けの候補を作る", "2: 最も長い手数の候補を選ぶことを確認する"],
  "引数": {},
  "戻り値": "なし。失敗時は例外"
}
*/
void test_all_forced_loss_delays_longest() {
    const std::vector<RiskCandidate> candidates{
        forced_candidate({0.0, 0.0, 0.0, 0.0, 1.0}, ForcedResult::Loss, 3),
        forced_candidate({0.0, 0.0, 0.0, 0.0, 1.0}, ForcedResult::Loss, 7),
        forced_candidate({0.0, 0.0, 0.0, 0.0, 1.0}, ForcedResult::Loss, 7),
    };
    const RiskDecision decision = select_risk_move(candidates, context(0.0), default_risk_policy_params());
    check(decision.index == 1, "負けを遅らせる候補を選んでいません");
    check(decision.reason == SelectionReason::ForcedLossOnly && near(decision.score, -1.0), "強制負けの理由が不正です");
}

/*
{
  "責務": { "test_tie_and_trace": "同点は添字の小さい方を選び、trace に再現用の記録を残すことを確認する" },
  "処理": ["1: 同じ分布の2候補を作る", "2: 添字0が選ばれ、trace に区分と版が入ることを確認する"],
  "引数": {},
  "戻り値": "なし。失敗時は例外"
}
*/
void test_tie_and_trace() {
    const std::vector<RiskCandidate> candidates{
        candidate({0.0, 0.0, 1.0, 0.0, 0.0}),
        candidate({0.0, 0.0, 1.0, 0.0, 0.0}),
    };
    const RiskDecision decision = select_risk_move(candidates, context(0.0), default_risk_policy_params());
    check(decision.index == 0, "同点で添字の小さい方を選んでいません");
    check(decision.trace.find("regime=even") != std::string::npos, "traceに区分がありません");
    check(decision.trace.find("policy=mahiru_policy_v1") != std::string::npos, "traceに方針の版がありません");
}

/*
{
  "責務": { "test_invalid_inputs": "不正な入力が std::invalid_argument で拒否されることを確認する" },
  "処理": [
    "1: 空の候補、NaN の優勢度、合計が1でない分布、昇順でない支持点、alpha=0、境界の逆転を試す",
    "2: いずれも例外になることを確認する"
  ],
  "引数": {},
  "戻り値": "なし。失敗時は例外"
}
*/
void test_invalid_inputs() {
    const RiskPolicyParams params = default_risk_policy_params();
    expect_invalid([&] { select_risk_move({}, context(0.0), params); }, "空の候補を拒否しません");
    expect_invalid(
        [&] {
            select_risk_move(std::vector<RiskCandidate>{candidate({0.0, 0.0, 1.0, 0.0, 0.0})}, context(std::nan("")),
                             params);
        },
        "NaN の優勢度を拒否しません");
    expect_invalid([&] { make_outcome_distribution(kSupport, {0.5, 0.0, 0.0, 0.0, 0.0}); },
                   "合計が1でない分布を拒否しません");
    expect_invalid([&] { make_outcome_distribution({0.0, -0.5, 0.5, 1.0}, {0.25, 0.25, 0.25, 0.25}); },
                   "昇順でない支持点を拒否しません");
    expect_invalid([&] { cvar_lower(dist({0.0, 0.0, 1.0, 0.0, 0.0}), 0.0); }, "alpha=0 を拒否しません");
    RiskPolicyParams bad = params;
    bad.losing_advantage = 0.5;
    expect_invalid([&] { choose_regime(context(0.0), bad); }, "境界の逆転を拒否しません");
    expect_invalid([&] { choose_policy_from_league({}, 1, 0.0); }, "空のリーグ結果を拒否しません");
}

/*
{
  "責務": { "test_league_policy_selection": "リーグ結果から基準を上回る方針だけを採用することを確認する" },
  "処理": [
    "1: 基準の勝率0.5に対し、勝率0.7と0.52の方針を比べる",
    "2: 差が min_gain 以上なら採用し、未満なら基準を残すことを確認する",
    "3: 対局数の足りない方針は候補にしないことを確認する"
  ],
  "引数": {},
  "戻り値": "なし。失敗時は例外"
}
*/
void test_league_policy_selection() {
    RiskPolicyParams alt = default_risk_policy_params();
    alt.version = "mahiru_policy_v1_alt";
    const std::vector<LeagueArmResult> adopt{
        LeagueArmResult{default_risk_policy_params(), 50, 0, 50},
        LeagueArmResult{alt, 70, 0, 30},
    };
    const PolicyChoice chosen = choose_policy_from_league(adopt, 50, 0.05);
    check(chosen.adopted && chosen.index == 1, "基準を上回る方針を採用していません");

    const std::vector<LeagueArmResult> keep{
        LeagueArmResult{default_risk_policy_params(), 50, 0, 50},
        LeagueArmResult{alt, 52, 0, 48},
    };
    const PolicyChoice kept = choose_policy_from_league(keep, 50, 0.05);
    check(!kept.adopted && kept.index == 0, "差が足りないのに方針を変えています");

    const std::vector<LeagueArmResult> short_games{
        LeagueArmResult{default_risk_policy_params(), 50, 0, 50},
        LeagueArmResult{alt, 10, 0, 0},
    };
    const PolicyChoice short_choice = choose_policy_from_league(short_games, 50, 0.05);
    check(!short_choice.adopted && short_choice.index == 0, "対局数の足りない方針を選んでいます");

    const std::vector<LeagueArmResult> baseline_short{
        LeagueArmResult{default_risk_policy_params(), 10, 0, 0},
    };
    expect_invalid([&] { choose_policy_from_league(baseline_short, 50, 0.05); }, "基準の対局数不足を拒否しません");
}

/*
{
  "責務": { "test_win_calibration": "予測勝率の校正指標（Brier・ECE・log-loss）を確認する" },
  "処理": [
    "1: 完全に当たる予測で指標が0になることを確認する",
    "2: 予測0.9に対し勝ち率0.5の集団で ECE 0.4 と Brier 0.41 になることを確認する"
  ],
  "引数": {},
  "戻り値": "なし。失敗時は例外"
}
*/
void test_win_calibration() {
    const std::vector<WinSample> perfect{
        WinSample{1.0, ActualResult::Win},
        WinSample{0.0, ActualResult::Loss},
    };
    const WinCalibrationReport p = measure_win_calibration(perfect, 10);
    check(near(p.brier_score, 0.0) && near(p.expected_calibration_error, 0.0), "完全な予測の指標が0になりません");
    check(near(p.log_loss, 0.0, 1e-9), "完全な予測の log-loss が0になりません");

    std::vector<WinSample> biased;
    for (int i = 0; i < 10; ++i)
        biased.push_back(WinSample{0.9, i < 5 ? ActualResult::Win : ActualResult::Loss});
    const WinCalibrationReport b = measure_win_calibration(biased, 10);
    check(b.count == 10 && near(b.mean_predicted_win, 0.9) && near(b.observed_win_rate, 0.5), "平均が不正です");
    check(near(b.expected_calibration_error, 0.4), "ECE が不正です");
    check(near(b.brier_score, 0.41), "Brier が不正です");
    expect_invalid([&] { measure_win_calibration(std::vector<WinSample>{WinSample{1.5, ActualResult::Win}}, 10); },
                   "範囲外の予測勝率を拒否しません");
}

/*
{
  "責務": { "test_quantile_coverage": "分位点カバレッジが実際の値の位置を正しく数えることを確認する" },
  "処理": [
    "1: 両端に半分ずつの分布で、q=0.5 のとき -1 だけが覆われることを確認する",
    "2: q=0.9 では両方が覆われることを確認する"
  ],
  "引数": {},
  "戻り値": "なし。失敗時は例外"
}
*/
void test_quantile_coverage() {
    const OutcomeDistribution risky = dist({0.5, 0.0, 0.0, 0.0, 0.5});
    const std::vector<QuantileSample> samples{
        QuantileSample{risky, -1.0},
        QuantileSample{risky, 1.0},
    };
    check(near(quantile_coverage(samples, 0.5), 0.5), "q=0.5 のカバレッジが不正です");
    check(near(quantile_coverage(samples, 0.9), 1.0), "q=0.9 のカバレッジが不正です");
}

} // namespace

int main() {
    const std::vector<std::pair<const char*, void (*)()>> tests{
        {"distribution_separates_same_mean", test_distribution_separates_same_mean},
        {"uniform_support_and_quantile", test_uniform_support_and_quantile},
        {"winning_prefers_downside_protection", test_winning_prefers_downside_protection},
        {"even_prefers_win_probability", test_even_prefers_win_probability},
        {"losing_prefers_upside_tail", test_losing_prefers_upside_tail},
        {"endgame_forced_result_first", test_endgame_forced_result_first},
        {"all_forced_loss_delays_longest", test_all_forced_loss_delays_longest},
        {"tie_and_trace", test_tie_and_trace},
        {"invalid_inputs", test_invalid_inputs},
        {"league_policy_selection", test_league_policy_selection},
        {"win_calibration", test_win_calibration},
        {"quantile_coverage", test_quantile_coverage},
    };
    for (const auto& [name, fn] : tests) {
        try {
            fn();
            std::cout << "PASS " << name << '\n';
        } catch (const std::exception& e) {
            std::cerr << "FAIL " << name << ": " << e.what() << '\n';
            return 1;
        }
    }
    return 0;
}
