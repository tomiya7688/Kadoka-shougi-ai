#include "kadoka/return_distribution/return_distribution.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::return_distribution::lower_tail_mean;
using kadoka::return_distribution::mean;
using kadoka::return_distribution::OutcomeTable;
using kadoka::return_distribution::ReturnDistribution;
using kadoka::return_distribution::RiskPreference;
using kadoka::return_distribution::select_by_preference;
using kadoka::return_distribution::utility;
using kadoka::return_distribution::validate_distribution;
using kadoka::return_distribution::variance;

/* {
  "責務": {"require": "Releaseでも回帰条件を評価し、失敗理由を報告する"},
  "処理": ["条件が偽なら runtime_error を送出する"],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": {},
  "エラー": {"std::runtime_error": "期待条件が偽"}
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {"near": "2つの浮動小数が許容誤差内で等しいかを判定する"},
  "処理": ["差の絶対値を許容誤差と比べる"],
  "引数": {
    "left": "比較する値",
    "right": "比較する値",
    "tolerance": "許容誤差"
  },
  "戻り値": {"equal": "許容誤差内で等しければ true"}
} */
bool near(const double left, const double right, const double tolerance = 1e-9) {
    return std::fabs(left - right) <= tolerance;
}

/* {
  "責務": {"throws_invalid": "関数がstd::invalid_argumentを送出するかを調べる"},
  "処理": ["関数を呼び、invalid_argument が出たかを返す"],
  "引数": {"action": "呼び出す処理"},
  "戻り値": {"thrown": "invalid_argument が送出されれば true"}
} */
template <typename Action> bool throws_invalid(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* {
  "責務": {"check_mean_and_variance": "期待値と分散が、同じ期待値でも分布の広さで区別できることを検証する"},
  "処理": ["期待値0で分散1の2値分布を作る", "期待値0で分散0の分布と比べる"],
  "戻り値": {}
} */
void check_mean_and_variance() {
    const ReturnDistribution wide{{-1.0, 1.0}, {0.5, 0.5}};
    const ReturnDistribution narrow{{0.0}, {1.0}};
    require(near(mean(wide), 0.0), "期待値が一致しません");
    require(near(variance(wide), 1.0), "分散が一致しません");
    require(near(mean(narrow), 0.0) && near(variance(narrow), 0.0), "一点分布の分散が0になりません");
}

/* {
  "責務": {"check_preference_changes_choice": "期待値が同じでも、危険度の好みで選ぶ候補が変わることを検証する"},
  "処理": ["安定した候補と逆転を狙う候補を並べる", "好みの重みの符号と大きさで選択が変わることを確かめる"],
  "戻り値": {}
} */
void check_preference_changes_choice() {
    const std::vector<ReturnDistribution> candidates{
        {{-1.0, 1.0}, {0.5, 0.5}},
        {{0.0}, {1.0}},
    };
    const auto stable = select_by_preference(candidates, RiskPreference{0.5});
    require(stable.has_value() && *stable == 1, "安定を好む時に安定な候補を選べません");
    const auto reversal = select_by_preference(candidates, RiskPreference{-0.5});
    require(reversal.has_value() && *reversal == 0, "逆転を狙う時に分散の大きい候補を選べません");
    /* 効用が同じ時は番号の小さい候補を選ぶ。 */
    const auto neutral = select_by_preference(candidates, RiskPreference{0.0});
    require(neutral.has_value() && *neutral == 0, "同じ効用の時に番号の小さい候補を選べません");
    require(!select_by_preference(std::span<const ReturnDistribution>{}, RiskPreference{0.0}).has_value(),
            "候補が無い時に nullopt を返しません");
    require(near(utility(candidates[0], RiskPreference{0.5}), -0.5), "効用の値が一致しません");
}

/* {
  "責務": {"check_lower_tail_mean": "下側の割合の期待値（CVaR）が、値の並びに依らず正しいことを検証する"},
  "処理": ["値の順を変えた同じ分布で、alpha ごとの下側期待値を比べる"],
  "戻り値": {}
} */
void check_lower_tail_mean() {
    const ReturnDistribution sorted{{-1.0, 0.0, 1.0}, {0.2, 0.5, 0.3}};
    const ReturnDistribution shuffled{{1.0, -1.0, 0.0}, {0.3, 0.2, 0.5}};
    for (const ReturnDistribution* distribution : {&sorted, &shuffled}) {
        require(near(lower_tail_mean(*distribution, 0.2), -1.0), "alpha=0.2 の下側期待値が一致しません");
        require(near(lower_tail_mean(*distribution, 0.5), -0.4), "alpha=0.5 の下側期待値が一致しません");
        require(near(lower_tail_mean(*distribution, 1.0), mean(*distribution)), "alpha=1 が期待値と一致しません");
    }
}

/* {
  "責務": {"check_invalid_inputs": "不正な分布・alpha・好みが拒否されることを検証する"},
  "処理": ["個数の違い、負の確率、合計の誤り、非有限値、alpha と重みの範囲外を試す"],
  "戻り値": {}
} */
void check_invalid_inputs() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    require(throws_invalid([] { validate_distribution(ReturnDistribution{{0.0, 1.0}, {1.0}}); }),
            "個数の違いを拒否しません");
    require(throws_invalid([] { validate_distribution(ReturnDistribution{{0.0, 1.0}, {1.5, -0.5}}); }),
            "負の確率を拒否しません");
    require(throws_invalid([] { validate_distribution(ReturnDistribution{{0.0, 1.0}, {0.5, 0.4}}); }),
            "合計が1でない分布を拒否しません");
    require(throws_invalid([nan] { validate_distribution(ReturnDistribution{{nan}, {1.0}}); }),
            "非有限の結果値を拒否しません");
    require(throws_invalid([] { validate_distribution(ReturnDistribution{{}, {}}); }), "空の分布を拒否しません");
    require(throws_invalid([] { static_cast<void>(lower_tail_mean(ReturnDistribution{{0.0}, {1.0}}, 0.0)); }),
            "alpha=0 を拒否しません");
    require(throws_invalid([] { static_cast<void>(lower_tail_mean(ReturnDistribution{{0.0}, {1.0}}, 1.5)); }),
            "alpha>1 を拒否しません");
    require(
        throws_invalid([nan] { static_cast<void>(utility(ReturnDistribution{{0.0}, {1.0}}, RiskPreference{nan})); }),
        "非有限の好みを拒否しません");
}

/* {
  "責務": {"check_outcome_table": "文脈ごとの結果の回数から分布を予測し、観測の無い文脈は一様分布になることを検証する"},
  "処理": [
    "観測の無い文脈が一様分布になることを確かめる",
    "疑似回数と観測回数から事後平均を計算する",
    "他の文脈へ観測が混ざらないことを確かめる"
  ],
  "戻り値": {}
} */
void check_outcome_table() {
    OutcomeTable table({-1.0, 0.0, 1.0}, 1.0);
    const ReturnDistribution unseen = table.predict(8);
    for (const double probability : unseen.probabilities)
        require(near(probability, 1.0 / 3.0), "観測の無い文脈が一様分布になりません");

    for (int i = 0; i < 3; ++i)
        table.observe(7, 2);
    const ReturnDistribution learned = table.predict(7);
    require(near(learned.probabilities[0], 1.0 / 6.0), "疑似回数を含む事後平均が一致しません");
    require(near(learned.probabilities[1], 1.0 / 6.0), "疑似回数を含む事後平均が一致しません");
    require(near(learned.probabilities[2], 4.0 / 6.0), "観測回数が事後平均へ反映されません");
    require(near(table.observed_weight(7), 3.0) && near(table.observed_weight(8), 0.0), "観測重みの合計が一致しません");
    require(near(table.predict(8).probabilities[2], 1.0 / 3.0), "他の文脈へ観測が混ざりました");
    require(throws_invalid([&table] { table.observe(7, 3); }), "範囲外の結果値番号を拒否しません");
    require(throws_invalid([&table] { table.observe(7, 0, 0.0); }), "重みが0の観測を拒否しません");
    require(throws_invalid([] { OutcomeTable(std::vector<double>{0.0}, 0.0); }), "疑似回数0を拒否しません");
}

/* {
  "責務": {"check_learned_choice": "対局結果から更新した分布を、危険度の好みで選び分けられることを検証する"},
  "処理": [
    "分岐A は引き分けばかり、分岐B は勝敗が割れていると観測する",
    "期待値は同じで、安定を好む時は分岐A、逆転を狙う時は分岐B が選ばれることを確かめる"
  ],
  "戻り値": {}
} */
void check_learned_choice() {
    OutcomeTable table({-1.0, 0.0, 1.0}, 1.0);
    for (int i = 0; i < 10; ++i)
        table.observe(1, 1);
    for (int i = 0; i < 5; ++i) {
        table.observe(2, 0);
        table.observe(2, 2);
    }
    const std::vector<ReturnDistribution> candidates{table.predict(1), table.predict(2)};
    const auto stable = select_by_preference(candidates, RiskPreference{0.5});
    require(stable.has_value() && *stable == 0, "安定を好む時に引き分けの多い分岐を選べません");
    const auto reversal = select_by_preference(candidates, RiskPreference{-0.5});
    require(reversal.has_value() && *reversal == 1, "逆転を狙う時に勝敗の割れる分岐を選べません");
}

} /* namespace */

int main() {
    try {
        check_mean_and_variance();
        check_preference_changes_choice();
        check_lower_tail_mean();
        check_invalid_inputs();
        check_outcome_table();
        check_learned_choice();
    } catch (const std::exception& error) {
        std::cerr << "return_distribution_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "return_distribution_test: all checks passed\n";
    return 0;
}
