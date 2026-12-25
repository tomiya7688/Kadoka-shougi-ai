#include "kadoka/student_of_games/information_set.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::student_of_games::action_values;
using kadoka::student_of_games::ActionValueSource;
using kadoka::student_of_games::Belief;
using kadoka::student_of_games::choose_action;
using kadoka::student_of_games::regret_matching_strategy;
using kadoka::student_of_games::select_best_action;

/*
{
  "責務": { "require": "Releaseでも回帰条件を評価し、失敗理由を報告する" },
  "処理": ["条件が偽なら例外を送出する"],
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": {},
  "副作用": "なし",
  "エラー": { "runtime_error": "期待条件が偽の場合" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": { "near": "2つの浮動小数が許容誤差内で等しいかを判定する" },
  "処理": ["差の絶対値を許容誤差と比べる"],
  "引数": { "lhs": "比較値", "rhs": "比較値" },
  "戻り値": { "same": "許容誤差内なら true" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-12;
}

/*
{
  "責務": { "expect_invalid": "関数が invalid_argument を投げることを確かめる" },
  "処理": ["関数を実行する", "invalid_argument なら true を返す"],
  "引数": { "action": "実行する処理" },
  "戻り値": { "thrown": "invalid_argument が投げられたら true" },
  "副作用": "action の副作用をそのまま含む",
  "エラー": "なし"
}
*/
template <typename Action> bool expect_invalid(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/*
{
  "責務": { "test_belief_normalizes_weights": "重みが合計1へ正規化され、不正な重みを拒むことを確かめる" },
  "処理": ["重み 2,6,2 から確率 0.2,0.6,0.2 を得るか確かめる", "空・負・合計0を拒むか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": { "runtime_error": "不一致の場合" }
}
*/
void test_belief_normalizes_weights() {
    const Belief belief(std::vector<double>{2.0, 6.0, 2.0});
    const auto p = belief.probabilities();
    require(p.size() == 3 && near(p[0], 0.2) && near(p[1], 0.6) && near(p[2], 0.2), "weights must be normalized");
    require(expect_invalid([] { static_cast<void>(Belief(std::vector<double>{})); }), "empty weights must be rejected");
    require(expect_invalid([] { static_cast<void>(Belief(std::vector<double>{1.0, -0.5})); }),
            "negative weight must be rejected");
    require(expect_invalid([] { static_cast<void>(Belief(std::vector<double>{0.0, 0.0})); }),
            "zero sum must be rejected");
    require(expect_invalid([] { static_cast<void>(Belief(std::vector<double>{1.0, std::nan("")})); }),
            "nan weight must be rejected");
}

/*
{
  "責務": { "test_bayes_update_matches_hand_computation": "尤度による Bayes 更新が手計算の事後分布と一致することを確かめる" },
  "処理": ["一様な事前分布に尤度 0.8,0.2 を掛けて 0.8,0.2 を得るか確かめる", "続けて尤度 1,1 を掛けても変わらないか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": { "runtime_error": "不一致の場合" }
}
*/
void test_bayes_update_matches_hand_computation() {
    Belief belief = Belief::uniform(2);
    const std::vector<double> likelihoods{0.8, 0.2};
    belief.update(likelihoods);
    require(near(belief.probabilities()[0], 0.8) && near(belief.probabilities()[1], 0.2), "posterior must be 0.8/0.2");
    const std::vector<double> neutral{1.0, 1.0};
    belief.update(neutral);
    require(near(belief.probabilities()[0], 0.8), "neutral observation must not change the belief");
}

/*
{
  "責務": { "test_contradictory_observation_is_rejected": "信念のもとで起こらない観測と不正な尤度を拒むことを確かめる" },
  "処理": ["確率0の状態だけが尤度を持つ観測を拒むか確かめる", "個数違い・負の尤度を拒むか確かめる", "失敗後も信念が変わらないか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": { "runtime_error": "不一致の場合" }
}
*/
void test_contradictory_observation_is_rejected() {
    Belief belief = Belief::point(2, 0);
    const std::vector<double> only_second{0.0, 1.0};
    require(expect_invalid([&] { belief.update(only_second); }), "zero-probability observation must be rejected");
    const std::vector<double> wrong_count{1.0};
    require(expect_invalid([&] { belief.update(wrong_count); }), "likelihood count mismatch must be rejected");
    const std::vector<double> negative{1.0, -1.0};
    require(expect_invalid([&] { belief.update(negative); }), "negative likelihood must be rejected");
    require(near(belief.probabilities()[0], 1.0), "failed update must keep the belief");
}

/*
{
  "責務": { "test_point_belief_is_perfect_information": "隠れた状態が1つの信念は、完全情報の値と一致することを確かめる" },
  "処理": ["点質量の期待値が該当の値に一致するか確かめる", "行動ごとの値が生の値と一致するか確かめる", "最良行動が生の値の最大と一致するか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": { "runtime_error": "不一致の場合" }
}
*/
void test_point_belief_is_perfect_information() {
    const std::vector<double> state_values{0.3, -0.2, 0.9};
    const Belief point = Belief::point(3, 2);
    require(near(point.expectation(state_values), 0.9), "point belief must return the state value");

    const std::vector<double> row0{0.1, 0.5, -0.4};
    const std::vector<double> row1{0.7, -0.1, 0.2};
    const std::vector<std::span<const double>> rows{row0, row1};
    const auto values = action_values(point, rows);
    require(values.size() == 2 && near(values[0], -0.4) && near(values[1], 0.2),
            "action values must equal the raw values");
    require(select_best_action(values) == std::optional<std::size_t>{1}, "best action must match the raw maximum");
}

/*
{
  "責務": { "test_information_changes_the_choice": "同じ表でも信念が変わると最良行動が変わることを確かめる" },
  "処理": ["一様な信念では行動0（平均5）が選ばれるか確かめる", "状態1に確定させると行動1が選ばれるか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": { "runtime_error": "不一致の場合" }
}
*/
void test_information_changes_the_choice() {
    const std::vector<double> row0{10.0, 0.0};
    const std::vector<double> row1{4.0, 4.0};
    const std::vector<std::span<const double>> rows{row0, row1};
    const auto uniform_values = action_values(Belief::uniform(2), rows);
    require(select_best_action(uniform_values) == std::optional<std::size_t>{0}, "uniform belief must choose action 0");

    const Belief observed = Belief::point(2, 1);
    const auto observed_values = action_values(observed, rows);
    require(select_best_action(observed_values) == std::optional<std::size_t>{1},
            "observed state must choose action 1");
}

/*
{
  "責務": { "test_best_action_ties_and_empty": "最良行動の同点は先の添字、行動が無ければ nullopt になることを確かめる" },
  "処理": ["同点で先の添字が返るか確かめる", "空で nullopt になるか確かめる", "非有限の値を拒むか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": { "runtime_error": "不一致の場合" }
}
*/
void test_best_action_ties_and_empty() {
    const std::vector<double> tied{0.5, 0.9, 0.9};
    require(select_best_action(tied) == std::optional<std::size_t>{1}, "tie must choose the earlier index");
    require(!select_best_action(std::span<const double>{}).has_value(), "no action must give nullopt");
    const std::vector<double> bad{0.5, std::nan("")};
    require(expect_invalid([&] { select_best_action(bad); }), "non-finite value must be rejected");
}

/*
{
  "責務": { "FixedSource": "行動ごとの評価の表を固定で返す、結線を確かめるための偽の供給元" },
  "フィールド": { "rows_": "返す評価の表" },
  "処理": ["保持した表を返す"],
  "補足": ["Core局面や学習器に接続しない試験用の実装"]
}
*/
class FixedSource final : public ActionValueSource {
  public:
    /*
    {
      "責務": { "FixedSource": "返す表を保持する" },
      "引数": { "rows": "返す評価の表" }
    }
    */
    explicit FixedSource(std::vector<std::vector<double>> rows) : rows_(std::move(rows)) {}

    /*
    {
      "責務": { "evaluate": "保持した表を返す" },
      "引数": { "belief": "信念（この偽の実装では使わない）" },
      "戻り値": { "rows": "保持した評価の表" },
      "副作用": "なし",
      "エラー": "なし"
    }
    */
    [[nodiscard]] std::vector<std::vector<double>> evaluate(const Belief& belief) const override {
        static_cast<void>(belief);
        return rows_;
    }

  private:
    std::vector<std::vector<double>> rows_;
};

/*
{
  "責務": { "test_choose_action_wires_source_and_belief": "供給元の表と信念から最良行動が選ばれ、表の形の誤りを拒むことを確かめる" },
  "処理": ["行動0が状態0で強く、状態1で弱い表を用意する", "信念を状態1に確定させると行動1が選ばれるか確かめる", "行の列数が違う表を拒むか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": { "runtime_error": "不一致の場合" }
}
*/
void test_choose_action_wires_source_and_belief() {
    const FixedSource source({{10.0, 0.0}, {4.0, 4.0}});
    require(choose_action(source, Belief::point(2, 1)) == std::optional<std::size_t>{1},
            "choose_action must use the belief");
    require(choose_action(source, Belief::uniform(2)) == std::optional<std::size_t>{0},
            "uniform belief must choose action 0");

    const FixedSource broken({{1.0, 2.0}, {3.0}});
    require(expect_invalid([&] { choose_action(broken, Belief::uniform(2)); }),
            "row with the wrong length must be rejected");
    const FixedSource none({});
    require(!choose_action(none, Belief::uniform(2)).has_value(), "no action must give nullopt");
}

/*
{
  "責務": { "test_regret_matching_follows_positive_regret": "正の後悔に比例する方策と、正の後悔が無い場合の一様な方策を確かめる" },
  "処理": ["後悔 2,-1,6 から確率 0.25,0,0.75 を得るか確かめる", "正の後悔が無い場合に一様になるか確かめる", "空と非有限・合計のオーバーフローを拒むか確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": "なし",
  "エラー": { "runtime_error": "不一致の場合" }
}
*/
void test_regret_matching_follows_positive_regret() {
    const auto mixed = regret_matching_strategy(std::vector<double>{2.0, -1.0, 6.0});
    require(mixed.size() == 3 && near(mixed[0], 0.25) && near(mixed[1], 0.0) && near(mixed[2], 0.75),
            "strategy must be proportional to positive regret");
    const auto uniform = regret_matching_strategy(std::vector<double>{-1.0, 0.0});
    require(uniform.size() == 2 && near(uniform[0], 0.5) && near(uniform[1], 0.5),
            "no positive regret must give the uniform strategy");
    require(regret_matching_strategy(std::vector<double>{}).empty(), "no action must give an empty strategy");
    require(expect_invalid([] { static_cast<void>(regret_matching_strategy(std::vector<double>{1.0, std::nan("")})); }),
            "nan regret must be rejected");
    require(expect_invalid([] { static_cast<void>(regret_matching_strategy(std::vector<double>{1e308, 1e308})); }),
            "overflowing positive regret sum must be rejected");
}

} // namespace

/*
{
  "責務": { "main": "情報集合の信念・Bayes更新・行動選択の試験を順に実行する" },
  "処理": ["各試験を実行する", "失敗があれば終了コード1を返す"],
  "引数": {},
  "戻り値": { "exit_code": "全て成功なら0" },
  "副作用": "標準エラーへ失敗理由を出す",
  "エラー": { "runtime_error": "いずれかの試験が失敗した場合（終了コード1）" }
}
*/
int main() {
    try {
        test_belief_normalizes_weights();
        test_bayes_update_matches_hand_computation();
        test_contradictory_observation_is_rejected();
        test_point_belief_is_perfect_information();
        test_information_changes_the_choice();
        test_best_action_ties_and_empty();
        test_choose_action_wires_source_and_belief();
        test_regret_matching_follows_positive_regret();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
