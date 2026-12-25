/* {
  "責務": {"latent_jepa_test": "JEPA型潜在予測器の構成検査・決定性・勾配検査・EMA追従・崩壊のablation・損失低下を検証する"},
  "依存": ["kadoka_shogi_latent_jepa"]
} */

#include "kadoka/latent_jepa/jepa_core.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::latent_jepa::CollapseReport;
using kadoka::latent_jepa::LatentJepa;
using kadoka::latent_jepa::LatentJepaConfig;
using kadoka::latent_jepa::Transition;

int failures = 0;

/* 条件が偽なら失敗を数えて表示する */
void expect(bool condition, const std::string& message) {
    if (!condition) {
        ++failures;
        std::printf("FAIL: %s\n", message.c_str());
    }
}

/* 2つの値が許容誤差内で等しいか調べる */
bool near(double lhs, double rhs, double tolerance) {
    return std::fabs(lhs - rhs) <= tolerance;
}

/* 投げられるべき例外が投げられたかを調べる */
template <typename Fn>
bool throws_invalid(Fn fn) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* 検査用の決定的な乱数（xorshift64。処理系に依存しない） */
class Xorshift {
  public:
    explicit Xorshift(std::uint64_t seed) : state_(seed) {}

    /* [0, 1) の一様乱数を返す */
    double next_unit() {
        state_ ^= state_ << 13;
        state_ ^= state_ >> 7;
        state_ ^= state_ << 17;
        return static_cast<double>(state_ >> 11) * 0x1.0p-53;
    }

  private:
    std::uint64_t state_;
};

/* 固定 seed の合成遷移。隠れ状態 s（3次元）を線形に動かし、観測 x = M s を見せる。
   行動は one-hot で、次状態 s' = R s + G a。見えない隠れ状態の上で予測可能な世界を作る */
std::vector<Transition> make_synthetic_transitions(std::size_t count, std::uint64_t seed) {
    constexpr std::size_t kHidden = 3;
    constexpr std::size_t kInput = 12;
    constexpr std::size_t kActions = 4;
    Xorshift rng(seed);
    auto uniform_symmetric = [&rng](double bound) { return (2.0 * rng.next_unit() - 1.0) * bound; };

    /* 世界の固定行列（seed から決まる） */
    std::vector<double> observe(kInput * kHidden);
    for (double& v : observe) {
        v = uniform_symmetric(1.0);
    }
    std::vector<double> dynamics(kHidden * kHidden);
    for (double& v : dynamics) {
        v = uniform_symmetric(0.5);
    }
    std::vector<double> action_effect(kHidden * kActions);
    for (double& v : action_effect) {
        v = uniform_symmetric(0.5);
    }

    auto observe_state = [&](const std::vector<double>& s) {
        std::vector<double> x(kInput, 0.0);
        for (std::size_t r = 0; r < kInput; ++r) {
            for (std::size_t c = 0; c < kHidden; ++c) {
                x[r] += observe[r * kHidden + c] * s[c];
            }
        }
        return x;
    };

    std::vector<Transition> transitions;
    transitions.reserve(count);
    std::vector<double> state(kHidden);
    for (double& v : state) {
        v = uniform_symmetric(1.0);
    }
    for (std::size_t n = 0; n < count; ++n) {
        const std::size_t action_index = static_cast<std::size_t>(rng.next_unit() * kActions) % kActions;
        std::vector<double> next(kHidden, 0.0);
        for (std::size_t r = 0; r < kHidden; ++r) {
            for (std::size_t c = 0; c < kHidden; ++c) {
                next[r] += dynamics[r * kHidden + c] * state[c];
            }
            next[r] += action_effect[r * kActions + action_index];
        }
        Transition t;
        t.observation = observe_state(state);
        t.action.assign(kActions, 0.0);
        t.action[action_index] = 1.0;
        t.next_observation = observe_state(next);
        transitions.push_back(t);
        state = next;
    }
    return transitions;
}

/* 検査用の小さな構成（入力12・潜在3・行動4。合成世界の次元に合わせる） */
LatentJepaConfig small_config() {
    LatentJepaConfig config;
    config.input_dim = 12;
    config.latent_dim = 3;
    config.action_dim = 4;
    config.learning_rate = 0.01;
    config.ema_momentum = 0.9;
    /* 勾配検査では hinge を常に有効にし、微分可能な領域で検査する */
    config.variance_target = 10.0;
    config.variance_weight = 25.0;
    config.covariance_weight = 1.0;
    config.invariance_weight = 25.0;
    config.seed = 7;
    return config;
}

/* 構成の値域外が拒否されること */
void test_config_validation() {
    LatentJepaConfig base = small_config();
    expect(throws_invalid([&] { LatentJepaConfig c = base; c.input_dim = 0; LatentJepa j(c); }),
           "input_dim=0 は拒否する");
    expect(throws_invalid([&] { LatentJepaConfig c = base; c.latent_dim = 1; LatentJepa j(c); }),
           "latent_dim=1 は拒否する（共分散に2件必要）");
    expect(throws_invalid([&] { LatentJepaConfig c = base; c.learning_rate = 0.0; LatentJepa j(c); }),
           "学習率0は拒否する");
    expect(throws_invalid([&] { LatentJepaConfig c = base; c.ema_momentum = 1.0; LatentJepa j(c); }),
           "EMA係数1は拒否する（[0,1)）");
    expect(throws_invalid([&] { LatentJepaConfig c = base; c.variance_target = -1.0; LatentJepa j(c); }),
           "gamma が負は拒否する");
    expect(throws_invalid([&] { LatentJepaConfig c = base; c.covariance_weight = -0.5; LatentJepa j(c); }),
           "負の重みは拒否する");
    expect(!throws_invalid([&] { LatentJepa j(base); }), "正しい構成は受理する");
}

/* 同じ seed は同じ重み、違う seed は違う重みになること */
void test_deterministic_initialization() {
    LatentJepa a(small_config());
    LatentJepa b(small_config());
    expect(a.encoder_weights() == b.encoder_weights(), "同じ seed の W は一致する");
    expect(a.predictor_weights() == b.predictor_weights(), "同じ seed の V は一致する");
    expect(a.target_weights() == a.encoder_weights(), "EMA 教師は開始時点の W と一致する");

    LatentJepaConfig other = small_config();
    other.seed = 8;
    LatentJepa c(other);
    expect(a.encoder_weights() != c.encoder_weights(), "違う seed の W は異なる");
}

/* 次元の不一致と非有限値が拒否されること */
void test_shape_checks() {
    LatentJepa model(small_config());
    const std::vector<double> wrong_observation{1.0, 2.0};
    expect(throws_invalid([&] { static_cast<void>(model.encode(wrong_observation)); }), "観測の件数不一致は拒否する");
    std::vector<double> nan_observation(12, 0.0);
    nan_observation[4] = std::nan("");
    expect(throws_invalid([&] { static_cast<void>(model.encode(nan_observation)); }), "NaN の観測は拒否する");
    const std::vector<double> latent{0.1, 0.2, 0.3};
    const std::vector<double> wrong_action{1.0};
    expect(throws_invalid([&] { static_cast<void>(model.predict(latent, wrong_action)); }), "行動の件数不一致は拒否する");
    const std::vector<double> predicted = model.predict(latent, std::vector<double>{1.0, 0.0, 0.0, 0.0});
    expect(predicted.size() == 3, "予測は潜在次元と同じ件数");
}

/* 勾配検査: 解析的な勾配が中心差分と一致すること（W と V の全成分） */
void test_gradient_matches_finite_difference() {
    LatentJepa model(small_config());
    const std::vector<Transition> batch = make_synthetic_transitions(6, 11);
    const auto analytic = model.compute_gradients(batch);
    const double step = 1e-6;
    double worst = 0.0;

    std::vector<double> encoder = model.encoder_weights();
    std::vector<double> predictor = model.predictor_weights();
    for (std::size_t i = 0; i < encoder.size(); ++i) {
        std::vector<double> plus = encoder;
        std::vector<double> minus = encoder;
        plus[i] += step;
        minus[i] -= step;
        model.set_online_weights(plus, predictor);
        const double up = model.loss(batch).total;
        model.set_online_weights(minus, predictor);
        const double down = model.loss(batch).total;
        const double numeric = (up - down) / (2.0 * step);
        worst = std::fmax(worst, std::fabs(numeric - analytic.encoder[i]) / std::fmax(1.0, std::fabs(numeric)));
    }
    model.set_online_weights(encoder, predictor);
    for (std::size_t i = 0; i < predictor.size(); ++i) {
        std::vector<double> plus = predictor;
        std::vector<double> minus = predictor;
        plus[i] += step;
        minus[i] -= step;
        model.set_online_weights(encoder, plus);
        const double up = model.loss(batch).total;
        model.set_online_weights(encoder, minus);
        const double down = model.loss(batch).total;
        const double numeric = (up - down) / (2.0 * step);
        worst = std::fmax(worst, std::fabs(numeric - analytic.predictor[i]) / std::fmax(1.0, std::fabs(numeric)));
    }
    std::printf("gradient check: worst relative error = %.3e\n", worst);
    expect(worst < 1e-5, "解析的な勾配は中心差分と一致する（相対誤差 1e-5 未満）");
}

/* train_step が重みを更新し、EMA 教師を m W_ema + (1-m) W へ追従させること */
void test_train_step_updates_and_ema() {
    LatentJepaConfig config = small_config();
    LatentJepa model(config);
    const std::vector<Transition> batch = make_synthetic_transitions(8, 3);
    const std::vector<double> before_target = model.target_weights();
    const std::vector<double> before_encoder = model.encoder_weights();
    model.train_step(batch);
    expect(model.encoder_weights() != before_encoder, "train_step は W を更新する");
    bool ema_ok = true;
    for (std::size_t i = 0; i < before_target.size(); ++i) {
        const double expected = config.ema_momentum * before_target[i] +
                                (1.0 - config.ema_momentum) * model.encoder_weights()[i];
        ema_ok = ema_ok && near(model.target_weights()[i], expected, 1e-12);
    }
    expect(ema_ok, "EMA 教師は m W_ema + (1-m) W に一致する");
}

/* 合成世界の上で、予測誤差（不変性損失）が学習で下がること */
void test_invariance_decreases_on_fixture() {
    LatentJepaConfig config = small_config();
    config.variance_target = 1.0;
    config.ema_momentum = 0.99;
    config.learning_rate = 0.01;
    LatentJepa model(config);
    const std::vector<Transition> batch = make_synthetic_transitions(256, 21);
    const double start = model.loss(batch).invariance;
    for (int step = 0; step < 300; ++step) {
        model.train_step(batch);
    }
    const double end = model.loss(batch).invariance;
    std::printf("invariance: start=%.6f end=%.6f\n", start, end);
    expect(end < start * 0.5, "300 step の学習で不変性損失が半分以下になる");
}

/* 崩壊の ablation: 分散・共分散の正則化がある時は潜在が潰れず、無い時は潰れること */
void test_regularization_prevents_collapse() {
    const std::vector<Transition> batch = make_synthetic_transitions(256, 21);
    std::vector<std::vector<double>> observations;
    observations.reserve(batch.size());
    for (const Transition& t : batch) {
        observations.push_back(t.observation);
    }

    LatentJepaConfig regularized;
    regularized.latent_dim = 4;
    regularized.input_dim = 12;
    regularized.action_dim = 4;
    regularized.learning_rate = 0.01;
    regularized.ema_momentum = 0.99;
    regularized.variance_target = 1.0;
    regularized.variance_weight = 25.0;
    regularized.covariance_weight = 1.0;
    regularized.invariance_weight = 25.0;
    regularized.seed = 5;

    LatentJepaConfig ablated = regularized;
    ablated.variance_weight = 0.0;
    ablated.covariance_weight = 0.0;

    LatentJepa with_reg(regularized);
    LatentJepa without_reg(ablated);
    for (int step = 0; step < 300; ++step) {
        with_reg.train_step(batch);
        without_reg.train_step(batch);
    }
    const CollapseReport reg_report = with_reg.collapse_report(observations);
    const CollapseReport ablated_report = without_reg.collapse_report(observations);
    std::printf("regularized: mean_std=%.4f min_std=%.4f max_corr=%.4f\n", reg_report.mean_std,
                reg_report.min_std, reg_report.max_abs_correlation);
    std::printf("ablated:     mean_std=%.4f min_std=%.4f max_corr=%.4f\n", ablated_report.mean_std,
                ablated_report.min_std, ablated_report.max_abs_correlation);
    expect(reg_report.min_std > 0.5 * regularized.variance_target,
           "正則化ありでは全次元の標準偏差が gamma の半分を超える");
    expect(ablated_report.mean_std < 0.5 * reg_report.mean_std,
           "正則化なしでは標準偏差が正則化ありの半分未満に潰れる（崩壊の検出）");
}

/* 同じ入力・同じ構成なら、学習結果が一致すること（決定性） */
void test_training_is_reproducible() {
    LatentJepaConfig config = small_config();
    LatentJepa first(config);
    LatentJepa second(config);
    const std::vector<Transition> batch = make_synthetic_transitions(16, 9);
    for (int step = 0; step < 20; ++step) {
        first.train_step(batch);
        second.train_step(batch);
    }
    expect(first.encoder_weights() == second.encoder_weights(), "同じ条件の学習で W が一致する");
    expect(first.predictor_weights() == second.predictor_weights(), "同じ条件の学習で V が一致する");
}

}  // namespace

int main() {
    test_config_validation();
    test_deterministic_initialization();
    test_shape_checks();
    test_gradient_matches_finite_difference();
    test_train_step_updates_and_ema();
    test_invariance_decreases_on_fixture();
    test_regularization_prevents_collapse();
    test_training_is_reproducible();
    if (failures != 0) {
        std::printf("latent_jepa_test: %d 件失敗\n", failures);
        return 1;
    }
    std::printf("latent_jepa_test: すべて成功\n");
    return 0;
}
