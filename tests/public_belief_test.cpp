#include "kadoka/belief_search/public_belief.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::belief_search::Hypothesis;
using kadoka::belief_search::PlayerView;
using kadoka::belief_search::PublicBelief;

/* {
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": ["1: 条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": {},
  "エラー": "期待条件が偽なら runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "near: 2つの浮動小数が許容誤差内で等しいかを判定する",
  "処理": ["1: 差の絶対値を許容誤差と比べる"],
  "引数": {"lhs": "左辺", "rhs": "右辺"},
  "戻り値": {"near": "差が1e-12未満なら true"},
  "エラー": "なし"
} */
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-12;
}

/* {
  "責務": "sample_belief: 検査に使う3状態の信念を作る",
  "処理": ["1: 重み 2, 1, 1 の候補を公開情報 public-A のもとで作る"],
  "引数": {},
  "戻り値": {"belief": "合計1に正規化された信念"},
  "エラー": "なし"
} */
PublicBelief sample_belief() {
    return PublicBelief("public-A", {Hypothesis{"hand-1", 2.0}, Hypothesis{"hand-2", 1.0}, Hypothesis{"hand-3", 1.0}});
}

/* {
  "責務": "expect_invalid: 生成処理が invalid_argument を送出することを確かめる",
  "処理": ["1: 関数を実行し、invalid_argument が出なければ失敗にする"],
  "引数": {"action": "実行する生成処理", "message": "失敗理由"},
  "戻り値": {},
  "エラー": "invalid_argument が出ないなら runtime_error"
} */
template <typename Action> void expect_invalid(Action action, const std::string& message) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, message);
}

/* {
  "責務": "normalizes_weights: 重みが合計1に正規化され、比率が保たれることを検査する",
  "処理": ["1: 確率の和が1になるかを確かめる", "2: 重みの比率 2:1:1 が保たれるかを確かめる"],
  "引数": {},
  "戻り値": {},
  "エラー": "条件が偽なら runtime_error"
} */
void normalizes_weights() {
    const PublicBelief belief = sample_belief();
    double total = 0.0;
    for (const Hypothesis& hypothesis : belief.hypotheses())
        total += hypothesis.weight;
    require(near(total, 1.0), "確率の和が1になりません");
    require(near(belief.probability_of("hand-1"), 0.5), "重み2の候補が0.5になりません");
    require(near(belief.probability_of("hand-2"), 0.25), "重み1の候補が0.25になりません");
}

/* {
  "責務": "queries_probability_and_expectation: 未知の状態は0、期待値は確率重み付き平均になることを検査する",
  "処理": ["1: 信念に無い状態の確率が0になるかを確かめる", "2: 期待値が 0.5*4 + 0.25*8 + 0.25*0 = 4 になるかを確かめる"],
  "引数": {},
  "戻り値": {},
  "エラー": "条件が偽なら runtime_error"
} */
void queries_probability_and_expectation() {
    const PublicBelief belief = sample_belief();
    require(near(belief.probability_of("unknown"), 0.0), "未知の状態の確率が0になりません");
    const std::vector<double> values{4.0, 8.0, 0.0};
    require(near(belief.expectation(values), 4.0), "確率重み付き平均が一致しません");
}

/* {
  "責務": "most_likely_keeps_first_on_tie: 最尤の候補を返し、同点では先の候補を残すことを検査する",
  "処理": ["1: 最大の重みの候補が選ばれるかを確かめる", "2: 同点の2候補のうち先の候補が選ばれるかを確かめる"],
  "引数": {},
  "戻り値": {},
  "エラー": "条件が偽なら runtime_error"
} */
void most_likely_keeps_first_on_tie() {
    require(sample_belief().most_likely().hidden_state == "hand-1", "最尤の候補が違います");
    const PublicBelief tied("public-B", {Hypothesis{"x", 1.0}, Hypothesis{"y", 1.0}});
    require(tied.most_likely().hidden_state == "x", "同点では先の候補を残す規則に反します");
}

/* {
  "責務": "accepts_by_public_observation_only: 公開情報だけで信念の条件を判定し、秘匿情報は判定に使わないことを検査する",
  "処理": ["1: 公開情報が一致する見え方を受け入れるかを確かめる", "2: 秘匿情報が違っても受け入れるかを確かめる", "3: 公開情報が違えば拒否するかを確かめる"],
  "引数": {},
  "戻り値": {},
  "エラー": "条件が偽なら runtime_error"
} */
void accepts_by_public_observation_only() {
    const PublicBelief belief = sample_belief();
    require(belief.accepts(PlayerView{"public-A", "my-hand-1"}), "公開情報が一致する見え方を拒否しました");
    require(belief.accepts(PlayerView{"public-A", "my-hand-2"}), "秘匿情報の違いで判定が変わりました");
    require(!belief.accepts(PlayerView{"public-B", "my-hand-1"}), "公開情報が違う見え方を受け入れました");
}

/* {
  "責務": "rejects_invalid_input: 不正な入力が invalid_argument で拒否されることを検査する",
  "処理": ["1: 空の公開情報を拒否するかを確かめる", "2: 候補が空を拒否するかを確かめる", "3: 秘匿状態の空と重複を拒否するかを確かめる", "4: 負・非有限・合計0の重みを拒否するかを確かめる", "5: 値の数の不一致と非有限の値を拒否するかを確かめる"],
  "引数": {},
  "戻り値": {},
  "エラー": "拒否されない入力があれば runtime_error"
} */
void rejects_invalid_input() {
    expect_invalid([] { PublicBelief("", {Hypothesis{"a", 1.0}}); }, "空の公開情報を受け入れました");
    expect_invalid([] { PublicBelief("p", {}); }, "候補が空を受け入れました");
    expect_invalid([] { PublicBelief("p", {Hypothesis{"", 1.0}}); }, "空の秘匿状態を受け入れました");
    expect_invalid([] { PublicBelief("p", {Hypothesis{"a", 1.0}, Hypothesis{"a", 1.0}}); },
                   "重複した秘匿状態を受け入れました");
    expect_invalid([] { PublicBelief("p", {Hypothesis{"a", -1.0}, Hypothesis{"b", 2.0}}); },
                   "負の重みを受け入れました");
    expect_invalid([] { PublicBelief("p", {Hypothesis{"a", std::numeric_limits<double>::quiet_NaN()}}); },
                   "非有限の重みを受け入れました");
    expect_invalid([] { PublicBelief("p", {Hypothesis{"a", 0.0}, Hypothesis{"b", 0.0}}); },
                   "合計0の重みを受け入れました");

    const PublicBelief belief = sample_belief();
    const std::vector<double> short_values{1.0, 2.0};
    expect_invalid([&] { return belief.expectation(short_values); }, "値の数の不一致を受け入れました");
    const std::vector<double> bad_values{1.0, std::numeric_limits<double>::infinity(), 0.0};
    expect_invalid([&] { return belief.expectation(bad_values); }, "非有限の値を受け入れました");
}

} // namespace

int main() {
    try {
        normalizes_weights();
        queries_probability_and_expectation();
        most_likely_keeps_first_on_tie();
        accepts_by_public_observation_only();
        rejects_invalid_input();
    } catch (const std::exception& error) {
        std::cerr << "public_belief_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "public_belief_test: all checks passed\n";
    return 0;
}
