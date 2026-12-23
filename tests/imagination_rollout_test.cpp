#undef NDEBUG
#include "kadoka/imagination/imagination_rollout.hpp"

#include <cassert>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <vector>

using namespace kadoka::imagination;

namespace {

/* {
  "責務": "[near: 浮動小数の比較を許容誤差つきで行う]",
  "引数": "[lhs: 比較する一方] [rhs: 比較するもう一方]",
  "戻り値": "[差が許容誤差以内ならtrue]"
} */
bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) < 1e-9;
}

/* {
  "責務": "[expect_throws: 関数が std::invalid_argument を投げることを確かめる]",
  "引数": "[action: 試す処理]"
} */
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

/* {
  "責務": "[counter_model: 行動の番号を潜在特徴に足し、報酬を特徴そのもの・終端確率を指定値にする世界モデルを作る]",
  "引数": "[reward_scale: 報酬に掛ける係数] [end_probability: 常に返す終端確率]",
  "戻り値": "[作った世界モデル]"
} */
WorldModel counter_model(double reward_scale, double end_probability) {
    WorldModel model;
    model.step = [](const Latent& state, std::size_t action) {
        Latent next = state;
        next.features[0] += static_cast<double>(action);
        return next;
    };
    model.reward = [reward_scale](const Latent& state) { return reward_scale * state.features[0]; };
    model.terminal = [end_probability](const Latent&) { return end_probability; };
    return model;
}

/* {
  "責務": "[test_enumerate: 行動列の列挙が辞書順で全件を作り、上限と不正値を拒否することを確かめる]"
} */
void test_enumerate() {
    const std::vector<std::vector<std::size_t>> sequences = enumerate_action_sequences(2, 3, 100);
    assert(sequences.size() == 8);
    assert((sequences.front() == std::vector<std::size_t>{0, 0, 0}));
    assert((sequences[1] == std::vector<std::size_t>{0, 0, 1}));
    assert((sequences[2] == std::vector<std::size_t>{0, 1, 0}));
    assert((sequences.back() == std::vector<std::size_t>{1, 1, 1}));

    // 3^4 = 81 件は上限 80 で拒否し、上限 81 では受け入れる。
    expect_throws([] { enumerate_action_sequences(3, 4, 80); });
    assert(enumerate_action_sequences(3, 4, 81).size() == 81);
    expect_throws([] { enumerate_action_sequences(0, 2, 10); });
    expect_throws([] { enumerate_action_sequences(2, 0, 10); });
}

/* {
  "責務": "[test_discounted_sum: 割引報酬の合計が手計算と一致し、終端なしでは生存確率が1のままであることを確かめる]"
} */
void test_discounted_sum() {
    // 状態は 0 → 1 → 3 と動き、報酬は状態そのもの。割引 0.5 なので 1 + 0.5 * 3 = 2.5。
    const WorldModel model = counter_model(1.0, 0.0);
    const RolloutConfig config{2, 0.5, 100};
    const ImaginedReturn result = imagine_sequence(model, Latent{{0.0}}, {1, 2}, config);
    assert(near(result.total_return, 2.5));
    assert(near(result.survival, 1.0));
    assert(result.steps_used == 2);
}

/* {
  "責務": "[test_terminal_weighting: 終端確率で生存確率と報酬が重み付けされ、終端に当たれば打ち切られることを確かめる]"
} */
void test_terminal_weighting() {
    // 終端確率 0.5、報酬 1、割引 1。1 ステップ目は 1、2 ステップ目は生存 0.5 で 0.5 を加える。
    WorldModel constant = counter_model(0.0, 0.5);
    constant.reward = [](const Latent&) { return 1.0; };
    const RolloutConfig config{2, 1.0, 100};
    const ImaginedReturn partial = imagine_sequence(constant, Latent{{0.0}}, {0, 0}, config);
    assert(near(partial.total_return, 1.5));
    assert(near(partial.survival, 0.25));
    assert(partial.steps_used == 2);

    // 終端確率 1 なら 1 ステップ目で生存確率が 0 になり、以降は数えず打ち切る。
    const WorldModel certain = counter_model(1.0, 1.0);
    const ImaginedReturn stopped = imagine_sequence(certain, Latent{{0.0}}, {1, 1}, config);
    assert(near(stopped.total_return, 1.0));
    assert(near(stopped.survival, 0.0));
    assert(stopped.steps_used == 1);
}

/* {
  "責務": "[test_plan_best: 最善の行動列と同点時の辞書順先頭の選択、評価数を確かめる]"
} */
void test_plan_best() {
    // 行動 a の報酬は累積の状態値。割引 1、地平線 2、行動 3 種なら最善は {2, 2}、評価数は 9。
    const WorldModel model = counter_model(1.0, 0.0);
    const RolloutConfig config{2, 1.0, 100};
    const ImaginationPlan plan = plan_best_sequence(model, Latent{{0.0}}, 3, config);
    assert((plan.actions == std::vector<std::size_t>{2, 2}));
    // 地平線 2 の報酬は 1 ステップ目が a、2 ステップ目が a + b なので、合計は 2a + b。最大は 6。
    assert(near(plan.value, 6.0));
    assert(plan.evaluated == 9);

    // 報酬がどの行動でも 0 なら同点になり、辞書順で先頭の {0, 0} を選ぶ。
    const WorldModel flat = counter_model(0.0, 0.0);
    const ImaginationPlan tie = plan_best_sequence(flat, Latent{{0.0}}, 3, config);
    assert((tie.actions == std::vector<std::size_t>{0, 0}));
    assert(near(tie.value, 0.0));
}

/* {
  "責務": "[test_rejects_invalid_input: 不正な割引率・終端確率・未設定の関数・長すぎる行動列を拒否することを確かめる]"
} */
void test_rejects_invalid_input() {
    const WorldModel model = counter_model(1.0, 0.0);
    expect_throws([&] { imagine_sequence(model, Latent{{0.0}}, {0}, RolloutConfig{1, 1.5, 100}); });
    expect_throws([&] { imagine_sequence(model, Latent{{0.0}}, {0}, RolloutConfig{1, -0.1, 100}); });
    expect_throws([&] { imagine_sequence(model, Latent{{0.0}}, {0, 0}, RolloutConfig{1, 0.9, 100}); });

    const WorldModel bad_end = counter_model(1.0, 1.2);
    expect_throws([&] { imagine_sequence(bad_end, Latent{{0.0}}, {0}, RolloutConfig{1, 0.9, 100}); });

    WorldModel missing;
    expect_throws([&] { imagine_sequence(missing, Latent{{0.0}}, {0}, RolloutConfig{1, 0.9, 100}); });
}

} // namespace

int main() {
    test_enumerate();
    test_discounted_sum();
    test_terminal_weighting();
    test_plan_best();
    test_rejects_invalid_input();
    return 0;
}
