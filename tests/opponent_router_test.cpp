#include "kadoka/opponent/matrix_policy.hpp"
#include "kadoka/opponent/opponent_router.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <vector>

/*
{
  "責務": { "check": "条件がfalseならテストを失敗させる" },
  "処理": ["条件を確かめ、偽なら失敗理由を例外で通知する"],
  "引数": { "condition": "検証条件", "message": "失敗理由" },
  "戻り値": {},
  "エラー": { "std::runtime_error": "条件が偽" }
}
*/
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "expect_invalid_argument": "関数がstd::invalid_argumentを送出することを検証する" },
  "処理": ["関数を呼び、invalid_argumentが出れば成功、出なければ失敗にする"],
  "引数": { "action": "検証する処理", "message": "失敗理由" },
  "戻り値": {},
  "エラー": { "std::runtime_error": "invalid_argumentが送出されなかった" }
}
*/
template <typename Action> void expect_invalid_argument(Action action, const char* message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": { "observe_n": "同じカテゴリの行動を指定回数だけ観測として記録する" },
  "処理": ["指定回数だけobserveを呼ぶ"],
  "引数": { "model": "記録先のモデル", "category": "観測するカテゴリ", "times": "観測回数" },
  "戻り値": {},
  "副作用": { "model": "観測回数を増やす" }
}
*/
void observe_n(kadoka::opponent::OpponentModel& model, const std::size_t category, const int times) {
    for (int i = 0; i < times; ++i)
        model.observe(category);
}

/*
{
  "責務": { "test_model_estimates": "事後分布・偏り・信頼度の式を固定値で検査する" },
  "処理": [
    "観測が無い時は一様分布、偏り0、信頼度0になることを確かめる",
    "既知の観測から事後平均と偏りを計算し、期待値と比べる",
    "観測の順序を変えても結果が同じことを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": { "std::runtime_error": "期待値と一致しない" }
}
*/
void test_model_estimates() {
    kadoka::opponent::OpponentModel empty(4);
    check(empty.observation_count() == 0, "empty model has no observations");
    check(empty.confidence() == 0.0, "no observation gives zero confidence");
    check(empty.skew() == 0.0, "no observation gives zero skew");
    for (const double p : empty.posterior())
        check(std::abs(p - 0.25) < 1e-12, "empty posterior is uniform");

    /* カテゴリ2を3回、カテゴリ0を1回観測する。事前擬似観測数1で事後平均を求めると、カテゴリ2は(3+1)/(4+4)=0.5 */
    kadoka::opponent::OpponentModel model(4);
    observe_n(model, 2, 3);
    model.observe(0);
    const std::vector<double> posterior = model.posterior();
    check(std::abs(posterior[2] - 0.5) < 1e-12, "posterior of the most frequent category");
    check(std::abs(posterior[0] - 0.25) < 1e-12, "posterior of a seen category");
    check(std::abs(posterior[1] - 0.125) < 1e-12, "posterior of an unseen category");
    check(model.top_category() == 2, "top category is the most frequent one");
    /* skew = (0.5-0.25)/(1-0.25) = 1/3 */
    check(std::abs(model.skew() - 1.0 / 3.0) < 1e-12, "skew is normalized");
    /* confidence = 4/(4+20) * 1/3 */
    check(std::abs(model.confidence() - (4.0 / 24.0) / 3.0) < 1e-12, "confidence formula");

    /* 観測の順序に依らず、同じ観測回数なら同じ結果 */
    kadoka::opponent::OpponentModel reordered(4);
    reordered.observe(0);
    observe_n(reordered, 2, 3);
    check(reordered.confidence() == model.confidence(), "confidence ignores order");
}

/*
{
  "責務": { "test_uniform_opponent_stays_robust": "一様な行動の相手は、観測を増やしても搾取の条件を満たさないことを検査する" },
  "処理": [
    "全カテゴリを同じ回数観測する",
    "信頼度が0になり、ルーターがrobustを選ぶことを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": { "std::runtime_error": "一様な相手で搾取を選んだ、または信頼度が0でない" }
}
*/
void test_uniform_opponent_stays_robust() {
    kadoka::opponent::OpponentModel model(3);
    for (int round = 0; round < 100; ++round)
        for (std::size_t category = 0; category < 3; ++category)
            model.observe(category);
    check(model.skew() < 1e-12, "uniform behaviour has zero skew");
    check(model.confidence() < 1e-12, "uniform behaviour has zero confidence");
    kadoka::opponent::ExploitRouter router({}, {});
    const auto decision = router.route(model, true);
    check(!decision.use_exploit, "uniform opponent must not be exploited");
    check(decision.reason == kadoka::opponent::RouteReason::kLowConfidence, "uniform opponent is low confidence");
}

/*
{
  "責務": { "test_router_gate": "未知相手・観測不足・信頼度不足・条件達成の順に振り分けることを検査する" },
  "処理": [
    "候補が無ければrobustを選ぶ",
    "観測が0回の相手はrobustを選ぶ",
    "観測が最低数に届かなければrobustを選ぶ",
    "偏りの強い相手に十分な観測があれば搾取を選び、使用回数を1増やす"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": { "std::runtime_error": "振り分けの理由または使用回数が期待と異なる" }
}
*/
void test_router_gate() {
    kadoka::opponent::OpponentModel model(4);
    kadoka::opponent::ExploitRouter router({}, {});

    auto decision = router.route(model, false);
    check(!decision.use_exploit && decision.reason == kadoka::opponent::RouteReason::kNoExploitCandidate,
          "no candidate routes to robust");

    decision = router.route(model, true);
    check(!decision.use_exploit && decision.reason == kadoka::opponent::RouteReason::kUnknownOpponent,
          "unseen opponent routes to robust");

    /* 偏りが強くても、最低観測回数の30回に届くまではrobust */
    observe_n(model, 1, 20);
    decision = router.route(model, true);
    check(!decision.use_exploit && decision.reason == kadoka::opponent::RouteReason::kInsufficientObservations,
          "too few observations route to robust");

    observe_n(model, 1, 80);
    decision = router.route(model, true);
    check(decision.use_exploit, "strong and sufficient evidence allows exploit");
    check(decision.reason == kadoka::opponent::RouteReason::kConfidenceGatePassed, "gate passed reason");
    check(decision.confidence >= 0.5, "decision reports the confidence used");
    check(router.exploit_used() == 1, "exploit use is counted");
}

/*
{
  "責務": { "test_budget_and_rollback": "使用回数の上限と、損失の累積による停止を検査する" },
  "処理": [
    "使用回数の上限に達すると搾取を選ばない",
    "損失が上限以下の間は停止しない",
    "損失が上限を超えると以後の搾取を止め、後の良い結果で戻らないことを確かめる",
    "resetで状態が初期化されることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": { "std::runtime_error": "停止・上限の判定が期待と異なる" }
}
*/
void test_budget_and_rollback() {
    kadoka::opponent::OpponentModel model(4);
    observe_n(model, 1, 100);

    kadoka::opponent::ExploitRouter capped({}, {/*max_exploit_decisions=*/1, /*max_deficit=*/1.0});
    check(capped.route(model, true).use_exploit, "first exploit is within budget");
    auto decision = capped.route(model, true);
    check(!decision.use_exploit && decision.reason == kadoka::opponent::RouteReason::kBudgetExhausted,
          "exploit count budget stops further exploits");

    kadoka::opponent::ExploitRouter router({}, {/*max_exploit_decisions=*/100, /*max_deficit=*/1.0});
    router.record_outcome(0.5);
    router.record_outcome(-0.4);
    check(!router.rolled_back(), "losses within budget do not roll back");
    check(std::abs(router.deficit() - 0.4) < 1e-12, "only negative results add deficit");
    router.record_outcome(-0.7);
    check(router.rolled_back(), "deficit above budget rolls back");
    decision = router.route(model, true);
    check(!decision.use_exploit && decision.reason == kadoka::opponent::RouteReason::kRolledBack,
          "rolled back router stays robust");
    router.record_outcome(5.0);
    check(router.rolled_back(), "later good results do not undo rollback");

    router.reset();
    check(!router.rolled_back() && router.deficit() == 0.0 && router.exploit_used() == 0,
          "reset clears rollback state");
    check(router.route(model, true).use_exploit, "exploit works again after reset");
}

/*
{
  "責務": { "test_invalid_inputs": "無効な入力を拒否することを検査する" },
  "処理": [
    "カテゴリ数が2未満、事前値が0以下などの設定を拒否する",
    "範囲外のカテゴリと有限でない結果を拒否する",
    "信頼度の条件が0から1の範囲外なら拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": { "std::runtime_error": "無効な入力が受理された" }
}
*/
void test_invalid_inputs() {
    expect_invalid_argument([] { kadoka::opponent::OpponentModel(1); }, "one category is rejected");
    expect_invalid_argument([] { kadoka::opponent::OpponentModel(2, 0.0); }, "zero prior is rejected");
    expect_invalid_argument([] { kadoka::opponent::OpponentModel(2, 1.0, std::nan("")); },
                            "nan sample scale is rejected");

    kadoka::opponent::OpponentModel model(3);
    expect_invalid_argument([&model] { model.observe(3); }, "out of range category is rejected");
    check(model.observation_count() == 0, "rejected observation is not counted");

    kadoka::opponent::ExploitRouter router({}, {});
    expect_invalid_argument([&router] { router.record_outcome(std::nan("")); }, "nan outcome is rejected");
    expect_invalid_argument(
        [] { kadoka::opponent::ExploitRouter({/*min_observations=*/30, /*min_confidence=*/1.5}, {}); },
        "confidence above one is rejected");
    expect_invalid_argument(
        [] { kadoka::opponent::ExploitRouter({}, {/*max_exploit_decisions=*/1, /*max_deficit=*/-1.0}); },
        "negative deficit budget is rejected");
}

/*
{
  "責務": { "main": "相手モデルとexploitルーターの振り分け・予算・rollbackを検査する" },
  "処理": [
    "推定式と観測順の独立性を確かめる",
    "一様な相手が搾取されないことを確かめる",
    "振り分けの順序を確かめる",
    "使用回数の上限とrollbackを確かめる",
    "無効な入力の拒否を確かめる"
  ],
  "引数": {},
  "戻り値": { "exit_code": "全て成功なら0、失敗なら1" },
  "エラー": { "std::exception": "いずれかの検査が失敗した" }
}
*/
/*
{
  "責務": { "test_matrix_policy": "利得表から求める robust 手（maxmin）と搾取手（期待利得最大）の番号・評価値、同値の扱い、無効入力の拒否を検証する" },
  "処理": [
    "既知の2x2利得表で robust 手と搾取手が一致しない例を確かめる",
    "分布が一様な時と1カテゴリへ集中した時の搾取手を確かめる",
    "同値の時に小さい番号を選ぶことを確かめる",
    "形・分布・有限性の不正入力を invalid_argument で拒否することを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": { "std::runtime_error": "期待値と違う、または不正入力が拒否されなかった" }
}
*/
void test_matrix_policy() {
    // 行は自分の行動、列は相手のカテゴリ。行0は最悪利得が大きく、行1は相手の偏りに合わせて利得が大きい。
    const std::vector<std::vector<double>> payoff = {{2.0, 2.0}, {-1.0, 5.0}};
    const auto uniform = kadoka::opponent::choose_matrix_policy(payoff, {0.5, 0.5});
    check(uniform.robust_action == 0, "maxmin の robust 手が違う");
    check(uniform.robust_value == 2.0, "robust 手の最悪利得が違う");
    // 一様分布では両行の期待利得が2.0で同値のため、小さい番号の行動0を選ぶ。
    check(uniform.exploit_action == 0, "一様分布の搾取手は同値の先頭のはず");
    check(std::fabs(uniform.exploit_value - 2.0) < 1e-12, "一様分布の期待利得が違う");

    const auto focused = kadoka::opponent::choose_matrix_policy(payoff, {0.1, 0.9});
    check(focused.robust_action == 0, "集中分布でも robust 手は変わらないはず");
    check(focused.exploit_action == 1, "集中分布の搾取手が違う");
    check(std::fabs(focused.exploit_value - 4.4) < 1e-12, "集中分布の期待利得が違う");

    // 全行動が同じ評価の時は、小さい番号の行動を選ぶ。
    const auto tie = kadoka::opponent::choose_matrix_policy({{1.0, 1.0}, {1.0, 1.0}}, {0.3, 0.7});
    check(tie.robust_action == 0 && tie.exploit_action == 0, "同値の時は先頭の行動を選ぶはず");

    expect_invalid_argument([] { kadoka::opponent::choose_matrix_policy({}, {1.0}); }, "空の利得表が拒否されなかった");
    expect_invalid_argument([] { kadoka::opponent::choose_matrix_policy({{1.0, 2.0}, {1.0}}, {0.5, 0.5}); },
                            "行の長さ不一致が拒否されなかった");
    expect_invalid_argument([] { kadoka::opponent::choose_matrix_policy({{1.0, NAN}}, {0.5, 0.5}); },
                            "非有限の利得が拒否されなかった");
    expect_invalid_argument([&payoff] { kadoka::opponent::choose_matrix_policy(payoff, {1.0}); },
                            "分布の長さ不一致が拒否されなかった");
    expect_invalid_argument([&payoff] { kadoka::opponent::choose_matrix_policy(payoff, {-0.5, 1.5}); },
                            "負の確率が拒否されなかった");
    expect_invalid_argument([&payoff] { kadoka::opponent::choose_matrix_policy(payoff, {0.2, 0.2}); },
                            "合計が1でない分布が拒否されなかった");
}

int main() {
    try {
        test_model_estimates();
        test_uniform_opponent_stays_robust();
        test_router_gate();
        test_budget_and_rollback();
        test_invalid_inputs();
        test_matrix_policy();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_opponent_router_test passed\n";
    return 0;
}
