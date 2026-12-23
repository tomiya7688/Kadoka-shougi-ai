#include "kadoka/search_family/search_family.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::search_family;

/* {
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": ["1: 条件が偽なら例外を送出する"],
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "runtime_error": "期待条件が偽のとき" }
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "expect_invalid: 関数がinvalid_argumentを送出することを確かめる",
  "処理": ["1: 関数を実行し、invalid_argument以外なら失敗にする"],
  "引数": { "action": "実行する処理", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "runtime_error": "例外が出ないか別の例外のとき" }
} */
template <typename Action> void expect_invalid(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": "test_family_names_and_defaults: 系統名と既定の共通設定を確かめる",
  "処理": ["1: 4系統の名前を確かめる", "2: MCTS だけ深さ制限が無いことを確かめる", "3: 既定の値域が検査を通ることを確かめる"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "runtime_error": "期待と違うとき" }
} */
void test_family_names_and_defaults() {
    require(family_name(SearchFamily::alpha_beta) == "alpha_beta", "alpha_beta name");
    require(family_name(SearchFamily::mcts) == "mcts", "mcts name");
    require(family_name(SearchFamily::expectimax) == "expectimax", "expectimax name");
    require(family_name(SearchFamily::beam) == "beam", "beam name");
    require(default_config(SearchFamily::alpha_beta).budget.max_depth == 3, "alpha_beta default depth is 3");
    require(default_config(SearchFamily::mcts).budget.max_depth == 0, "mcts has no depth limit");
    require(default_config(SearchFamily::beam).beam_width == 8, "beam default width is 8");
    require(default_config(SearchFamily::mcts).budget.max_nodes == 1000000, "default node budget is 1000000");
    for (const auto family :
         {SearchFamily::alpha_beta, SearchFamily::mcts, SearchFamily::expectimax, SearchFamily::beam}) {
        validate_config(default_config(family));
    }
}

/* {
  "責務": "test_validate_config_rejects_out_of_range: 共通設定の範囲外の値を拒否することを確かめる",
  "処理": ["1: ノード数0、z の不正、探索係数の不正、Beam 幅0を拒否する", "2: MCTS の幅0は拒否しないことを確かめる"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "runtime_error": "期待と違うとき" }
} */
void test_validate_config_rejects_out_of_range() {
    auto config = default_config(SearchFamily::alpha_beta);
    config.budget.max_nodes = 0;
    expect_invalid([&] { validate_config(config); }, "max_nodes 0 must be rejected");
    config = default_config(SearchFamily::mcts);
    config.confidence_z = 0.0;
    expect_invalid([&] { validate_config(config); }, "z 0 must be rejected");
    config = default_config(SearchFamily::mcts);
    config.confidence_z = std::numeric_limits<double>::quiet_NaN();
    expect_invalid([&] { validate_config(config); }, "NaN z must be rejected");
    config = default_config(SearchFamily::mcts);
    config.exploration = -1.0;
    expect_invalid([&] { validate_config(config); }, "negative exploration must be rejected");
    config = default_config(SearchFamily::beam);
    config.beam_width = 0;
    expect_invalid([&] { validate_config(config); }, "beam width 0 must be rejected for beam");
    config = default_config(SearchFamily::mcts);
    config.beam_width = 0;
    validate_config(config);
}

/* {
  "責務": "test_separated_by_confidence: 信頼度による最善候補の判定を確かめる",
  "処理": ["1: 差が大きい時に真になることを確かめる", "2: 重なる時に偽になることを確かめる", "3: 試行回数1は偽になることを確かめる", "4: z が不正なら拒否することを確かめる"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "runtime_error": "期待と違うとき" }
} */
void test_separated_by_confidence() {
    const ArmStats best{100, 1.0, 1.0};
    require(separated_by_confidence(best, ArmStats{100, 0.5, 1.0}, 1.96), "clear gap must be separated");
    require(!separated_by_confidence(best, ArmStats{100, 0.9, 1.0}, 1.96), "overlapping arms must not be separated");
    require(!separated_by_confidence(ArmStats{1, 1.0, 0.0}, ArmStats{100, 0.0, 1.0}, 1.96),
            "count below 2 cannot be judged");
    expect_invalid([&] { static_cast<void>(separated_by_confidence(best, best, -1.0)); },
                   "negative z must be rejected");
    expect_invalid([&] { static_cast<void>(separated_by_confidence(ArmStats{2, 1.0, -1.0}, best, 1.96)); },
                   "negative variance must be rejected");
}

/* {
  "責務": "test_decide_stop_order_and_family_rules: 停止条件の優先順と系統ごとの規則を確かめる",
  "処理": [
    "1: ノード数の上限が最優先で止まることを確かめる",
    "2: 深さの上限で止まり、MCTS は深さで止まらないことを確かめる",
    "3: 信頼度による停止は mcts と expectimax だけに適用されることを確かめる"
  ],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "runtime_error": "期待と違うとき" }
} */
void test_decide_stop_order_and_family_rules() {
    const auto alpha = default_config(SearchFamily::alpha_beta);
    require(decide_stop(alpha, SearchProgress{1000000, 9, std::nullopt, std::nullopt}) == StopReason::node_budget,
            "node budget must win over depth");
    require(decide_stop(alpha, SearchProgress{10, 3, std::nullopt, std::nullopt}) == StopReason::depth_limit,
            "depth limit must stop alpha_beta");
    require(decide_stop(alpha, SearchProgress{10, 2, std::nullopt, std::nullopt}) == StopReason::none,
            "shallow alpha_beta must continue");
    const ArmStats best{100, 1.0, 1.0};
    const ArmStats second{100, 0.0, 1.0};
    require(decide_stop(alpha, SearchProgress{10, 1, best, second}) == StopReason::none,
            "alpha_beta must not stop by confidence");
    const auto mcts = default_config(SearchFamily::mcts);
    require(decide_stop(mcts, SearchProgress{10, 100, best, second}) == StopReason::confident,
            "mcts must stop when confident");
    require(decide_stop(mcts, SearchProgress{10, 100, std::nullopt, second}) == StopReason::none,
            "mcts without both arms must continue");
    require(decide_stop(default_config(SearchFamily::expectimax), SearchProgress{10, 1, best, second}) ==
                StopReason::confident,
            "expectimax must stop when confident");
}

/* {
  "責務": "test_expected_value: 確率ノードの期待値と入力の検査を確かめる",
  "処理": ["1: 重み付き和を確かめる", "2: 個数不一致・合計誤差・負の確率・非有限の値を拒否する"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "runtime_error": "期待と違うとき" }
} */
void test_expected_value() {
    const std::vector<double> probs{0.5, 0.5};
    const std::vector<double> values{1.0, 3.0};
    require(std::abs(expected_value(probs, values) - 2.0) < 1e-12, "expected value must be weighted sum");
    const std::vector<double> short_values{1.0};
    expect_invalid([&] { static_cast<void>(expected_value(probs, short_values)); }, "size mismatch must be rejected");
    const std::vector<double> sum_short{0.4, 0.5};
    expect_invalid([&] { static_cast<void>(expected_value(sum_short, values)); }, "probabilities must sum to 1");
    const std::vector<double> negative{1.5, -0.5};
    expect_invalid([&] { static_cast<void>(expected_value(negative, values)); },
                   "negative probability must be rejected");
    const std::vector<double> nan_values{1.0, std::numeric_limits<double>::quiet_NaN()};
    expect_invalid([&] { static_cast<void>(expected_value(probs, nan_values)); }, "NaN value must be rejected");
    expect_invalid([&] { static_cast<void>(expected_value(std::span<const double>{}, std::span<const double>{})); },
                   "empty chance node must be rejected");
}

/* {
  "責務": "test_select_beam: Beam の上位件数の選択を確かめる",
  "処理": ["1: 高い順に幅まで残すことを確かめる", "2: 同点は先の添字を残すことを確かめる", "3: 幅0と非有限のスコアを拒否する"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "runtime_error": "期待と違うとき" }
} */
void test_select_beam() {
    const std::vector<double> scores{1.0, 3.0, 3.0, 2.0};
    require((select_beam(scores, 2) == std::vector<std::size_t>{1, 2}), "beam keeps top two, tie by lower index");
    require((select_beam(scores, 10) == std::vector<std::size_t>{1, 2, 3, 0}), "beam keeps all when width is large");
    expect_invalid([&] { static_cast<void>(select_beam(scores, 0)); }, "beam width 0 must be rejected");
    const std::vector<double> bad{1.0, std::numeric_limits<double>::infinity()};
    expect_invalid([&] { static_cast<void>(select_beam(bad, 1)); }, "infinite score must be rejected");
}

} /* namespace */

int main() {
    try {
        test_family_names_and_defaults();
        test_validate_config_rejects_out_of_range();
        test_separated_by_confidence();
        test_decide_stop_order_and_family_rules();
        test_expected_value();
        test_select_beam();
    } catch (const std::exception& error) {
        std::cerr << "search_family_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
