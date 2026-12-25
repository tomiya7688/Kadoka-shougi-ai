#include "kadoka/embodied/compute_backend.hpp"
#include "kadoka/embodied/world_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <iterator>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace kadoka::embodied;

/*
{
  "責務": {
    "require": "Releaseでも回帰条件を評価し、失敗理由を報告する"
  },
  "処理": [
    "条件が偽なら例外を送出する"
  ],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": {},
  "エラー": [
    "期待条件が偽なら runtime_error"
  ],
  "副作用": {}
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "make_config": "テスト用の小さな設定を作る"
  },
  "処理": [
    "観測4次元・行動3つの設定を作る",
    "指定 profile と seed を入れる"
  ],
  "引数": {
    "profile": "計算上限",
    "seed": "乱数seed"
  },
  "戻り値": {
    "ModelConfig": "テスト用設定"
  },
  "エラー": {},
  "副作用": {}
}
*/
ModelConfig make_config(const ComputeProfile& profile, const std::uint64_t seed) {
    ModelConfig config;
    config.observation_dim = 4;
    config.action_count = 3;
    config.learning_rate = 0.05;
    config.seed = seed;
    config.profile = profile;
    return config;
}

/*
{
  "責務": {
    "legal_rule": "隠れた環境の合法性（テストの正解。モデルへは渡さない）"
  },
  "処理": [
    "0"
  ],
  "引数": {
    "observation": "観測",
    "action": "行動"
  },
  "戻り値": {
    "bool": "合法なら true"
  },
  "エラー": {},
  "副作用": {}
}
*/
bool legal_rule(const std::vector<double>& observation, const std::size_t action) {
    return !(action == 2 && observation[0] < 0.0);
}

/*
{
  "責務": {
    "step_environment": "隠れた環境を1手進め、実遷移を作る"
  },
  "処理": [
    "合法なら線形な回転で次状態を作る",
    "不合法なら状態を変えない",
    "1"
  ],
  "引数": {
    "observation": "現在の観測",
    "action": "行動"
  },
  "戻り値": {
    "Transition": "実遷移"
  },
  "エラー": {},
  "副作用": {}
}
*/
Transition step_environment(const std::vector<double>& observation, const std::size_t action) {
    Transition t;
    t.observation = observation;
    t.action = action;
    t.legal = legal_rule(observation, action);
    t.next_observation = observation;
    if (t.legal) {
        const double sign = action == 0 ? 1.0 : -1.0;
        for (std::size_t i = 0; i < 4; ++i)
            t.next_observation[i] = 0.5 * observation[i] + 0.3 * sign * observation[(i + 1) % 4];
    }
    t.terminal = t.legal && t.next_observation[1] > 0.9;
    t.reward = t.legal ? t.next_observation[2] : -1.0;
    return t;
}

/*
{
  "責務": {
    "make_trajectory": "連続する実遷移の列を作る（reality check の連続性を満たす）"
  },
  "処理": [
    "乱数で観測と行動を決める",
    "終局後は観測を振り直す",
    "次観測を次の観測にする"
  ],
  "引数": {
    "count": "遷移数",
    "seed": "乱数seed",
    "independent": "true なら毎手、観測を乱数で振り直す（学習用の独立サンプル）"
  },
  "戻り値": {
    "std": ":vector<Transition>: 遷移列"
  },
  "エラー": {},
  "副作用": {}
}
*/
std::vector<Transition> make_trajectory(const std::size_t count, const std::uint64_t seed,
                                        const bool independent = false) {
    std::mt19937_64 rng(seed);
    std::uniform_real_distribution<double> value(-1.0, 1.0);
    std::uniform_int_distribution<std::size_t> action(0, 2);
    std::vector<double> observation(4, 0.0);
    for (double& v : observation)
        v = value(rng);
    std::vector<Transition> result;
    for (std::size_t i = 0; i < count; ++i) {
        Transition t = step_environment(observation, action(rng));
        observation = t.next_observation;
        if (t.terminal || independent) {
            for (double& v : observation)
                v = value(rng);
        }
        result.push_back(t);
    }
    return result;
}

/*
{
  "責務": {
    "test_profiles": "GTX1080 Standard の上限と clamp を検査する"
  },
  "処理": [
    "Standard の値を確認する",
    "Strong が Standard より大きいことを確認する",
    "clamp が上限を超えないことを確認する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": [
    "条件違反は runtime_error"
  ],
  "副作用": {}
}
*/
void test_profiles() {
    const ComputeProfile standard = standard_profile();
    require(standard.latent_dim == 32 && standard.max_rollout == 4 && standard.max_batch == 64,
            "standard profile values");
    const ComputeProfile strong = strong_profile();
    require(strong.latent_dim > standard.latent_dim && strong.max_rollout > standard.max_rollout,
            "strong must be larger than standard");
    const ComputeProfile clamped = clamp_profile(strong, standard);
    require(clamped.latent_dim == standard.latent_dim, "latent_dim must be clamped to Standard");
    require(clamped.max_rollout == standard.max_rollout, "rollout must be clamped to Standard");
    require(clamped.max_batch == standard.max_batch, "batch must be clamped to Standard");
    require(clamped.ensemble_size == standard.ensemble_size, "ensemble must be clamped to Standard");
    require(clamped.name == strong.name, "clamp keeps requested name");
}

/*
{
  "責務": {
    "test_invalid_inputs": "不正な設定と入力が拒否されることを検査する"
  },
  "処理": [
    "行動数0の設定を拒否する",
    "次元の不一致を拒否する",
    "行動indexの範囲外を拒否する",
    "非有限値を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": [
    "拒否されない場合は runtime_error"
  ],
  "副作用": {}
}
*/
void test_invalid_inputs() {
    ModelConfig bad = make_config(standard_profile(), 1);
    bad.action_count = 0;
    bool thrown = false;
    try {
        LatentWorldModel model(bad);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "action_count 0 must be rejected");

    LatentWorldModel model(make_config(standard_profile(), 1));
    thrown = false;
    try {
        model.encode({1.0, 2.0});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "observation dimension mismatch must be rejected");

    const std::vector<double> latent = model.encode({0.1, 0.2, 0.3, 0.4});
    thrown = false;
    try {
        model.next_latent(latent, 3);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "action out of range must be rejected");

    thrown = false;
    try {
        model.encode({0.1, std::nan(""), 0.3, 0.4});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "non-finite observation must be rejected");
}

/*
{
  "責務": {
    "test_learning_and_heads": "潜在遷移・合法性 head が実遷移から学習されることを検査する"
  },
  "処理": [
    "同じ学習データで学習前後の損失を比べる",
    "合法性 head が不合法行動を低く、合法行動を高く予測することを確認する",
    "学習結果が同じ seed で再現することを確認する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": [
    "条件違反は runtime_error"
  ],
  "副作用": {}
}
*/
void test_learning_and_heads() {
    const std::vector<Transition> data = make_trajectory(300, 11, true);
    LatentWorldModel model(make_config(standard_profile(), 7));
    const double first = model.train(data, 1);
    const double later = model.train(data, 200);
    require(std::isfinite(first) && std::isfinite(later), "losses must be finite");
    require(later < first, "training must reduce loss");

    /* 観測[0] が正の状態では行動2も合法、負の状態では不合法として学ぶ。 */
    const std::vector<double> positive = model.encode({0.8, 0.1, -0.2, 0.3});
    const std::vector<double> negative = model.encode({-0.8, 0.1, -0.2, 0.3});
    require(model.legal_probability(positive, 2) > 0.5, "legal action must be predicted legal");
    require(model.legal_probability(negative, 2) < 0.5, "illegal action must be predicted illegal");
    require(model.meter().update_steps > 0, "update steps must be counted");

    LatentWorldModel a(make_config(standard_profile(), 3));
    LatentWorldModel b(make_config(standard_profile(), 3));
    const double loss_a = a.train(data, 3);
    const double loss_b = b.train(data, 3);
    require(loss_a == loss_b, "same seed must reproduce training loss");
}

/*
{
  "責務": {
    "test_ensemble_uncertainty": "ensemble disagreement が有限で、member 数と計算量を正しく返すことを検査する"
  },
  "処理": [
    "ensemble を学習する",
    "不確実性が有限で非負なことを確認する",
    "member 数と計測の加算を確認する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": [
    "条件違反は runtime_error"
  ],
  "副作用": {}
}
*/
void test_ensemble_uncertainty() {
    const std::vector<Transition> data = make_trajectory(120, 21);
    WorldModelEnsemble ensemble(make_config(standard_profile(), 5));
    require(ensemble.size() == standard_profile().ensemble_size, "ensemble size must follow profile");
    ensemble.train(data, 5);
    const std::vector<double> z = ensemble.encode({0.2, -0.4, 0.5, 0.1});
    const EnsemblePrediction p = ensemble.predict(z, 0);
    require(std::isfinite(p.uncertainty) && p.uncertainty >= 0.0, "uncertainty must be finite and non-negative");
    require(p.uncertainty > 0.0, "different member seeds must disagree");
    require(p.legal_probability >= 0.0 && p.legal_probability <= 1.0, "legal probability must be in [0,1]");
    require(ensemble.meter().inference_calls > 0, "inference must be counted");
}

/*
{
  "責務": {
    "test_reality_check": "想像と実遷移の比較（1-step, k-step, 合法性, 終局, 相関）を検査する"
  },
  "処理": [
    "連続する軌跡で reality check を実行する",
    "件数が正で誤差が有限なことを確認する",
    "-1,1",
    "k=0 を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": [
    "条件違反は runtime_error"
  ],
  "副作用": {}
}
*/
void test_reality_check() {
    const std::vector<Transition> data = make_trajectory(150, 31);
    WorldModelEnsemble ensemble(make_config(standard_profile(), 9));
    ensemble.train(data, 20);
    const RealityReport report = reality_check(ensemble, data, 3);
    require(report.one_step_samples > 0, "one-step samples must exist");
    require(report.k_step_samples > 0, "k-step samples must exist on a continuous trajectory");
    require(std::isfinite(report.one_step_error) && std::isfinite(report.k_step_error), "errors must be finite");
    require(report.legality_accuracy >= 0.0 && report.legality_accuracy <= 1.0, "legality accuracy range");
    require(report.uncertainty_error_correlation >= -1.0 && report.uncertainty_error_correlation <= 1.0,
            "correlation range");
    require(report.action_top_k_recall > 0.0, "top-k recall must be positive after training");

    bool thrown = false;
    try {
        reality_check(ensemble, data, 0);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "k=0 must be rejected");
}

/*
{
  "責務": {
    "test_planner_trust_region": "imagination planner が合法候補を選び、不確実性で想像を短くすることを検査する"
  },
  "処理": [
    "学習済み ensemble で計画する",
    "選んだ行動が合法確率の閾値以上なことを確認する",
    "信頼領域の閾値が低いと1step になることを確認する",
    "閾値が高いと想像 step が増えることを確認する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": [
    "条件違反は runtime_error"
  ],
  "副作用": {}
}
*/
void test_planner_trust_region() {
    const std::vector<Transition> data = make_trajectory(150, 41);
    WorldModelEnsemble ensemble(make_config(standard_profile(), 13));
    ensemble.train(data, 20);
    const std::vector<double> observation = {0.6, -0.2, 0.4, 0.1};
    const std::size_t top_k = standard_profile().top_k_actions;

    PlanOptions strict;
    strict.horizon = 4;
    strict.trust_uncertainty = 0.0;
    const PlanResult short_plan = plan_with_imagination(ensemble, observation, strict);
    require(short_plan.found, "a legal action must be found");
    require(short_plan.action < 3, "chosen action must be a valid index");
    require(short_plan.rollout_steps <= top_k, "uncertain root must use one-step imagination");

    PlanOptions loose = strict;
    loose.trust_uncertainty = 1e9;
    const PlanResult long_plan = plan_with_imagination(ensemble, observation, loose);
    require(long_plan.found, "loose trust must still find a legal action");
    require(long_plan.rollout_steps > short_plan.rollout_steps, "trusted root must allow longer imagination");
    require(ensemble.member(0).meter().imagination_steps > 0, "imagination steps must be counted");

    PlanOptions invalid = loose;
    invalid.discount = 2.0;
    bool thrown = false;
    try {
        plan_with_imagination(ensemble, observation, invalid);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "discount outside [0,1] must be rejected");
}

/*
{
  "責務": {
    "test_planner_edge_cases": "想像 planner の空候補と終局での打ち切りを検査する"
  },
  "処理": [
    "合法確率の閾値を 1.0 にすると候補が空になり found=false を返す",
    "全行動が合法で終局になる学習済み model では、各候補は 1 step で打ち切られる"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": [
    "条件違反は runtime_error"
  ],
  "副作用": {}
}
*/
void test_planner_edge_cases() {
    const std::vector<double> observation = {0.6, -0.2, 0.4, 0.1};
    const ComputeProfile profile = standard_profile();

    /* 空候補: 合法確率は 1 未満なので、閾値 1.0 では候補が残らない。 */
    WorldModelEnsemble untrained(make_config(profile, 17));
    const std::vector<double> z0 = untrained.encode(observation);
    for (std::size_t a = 0; a < 3; ++a)
        require(untrained.predict(z0, a).legal_probability < 1.0, "legal probability must stay below 1.0");
    PlanOptions none;
    none.horizon = 4;
    none.legal_threshold = 1.0;
    const PlanResult empty_plan = plan_with_imagination(untrained, observation, none);
    require(!empty_plan.found, "no candidate above the legal threshold must give found=false");
    require(empty_plan.value == 0.0, "empty plan must not carry a value");
    require(empty_plan.rollout_steps == 0, "empty plan must not imagine");

    /* 終局: 全遷移が合法かつ終局の学習データで、想像は候補ごとに 1 step で止まる。 */
    std::vector<Transition> terminal_data = make_trajectory(150, 43, true);
    for (Transition& t : terminal_data) {
        t.legal = true;
        t.terminal = true;
    }
    WorldModelEnsemble terminal_model(make_config(profile, 19));
    terminal_model.train(terminal_data, 20);
    const std::vector<double> z1 = terminal_model.encode(observation);
    const std::size_t candidates = 3;
    for (std::size_t a = 0; a < candidates; ++a) {
        require(terminal_model.predict(z1, a).legal_probability >= 0.5, "all actions must be learned as legal");
        require(terminal_model.predict(z1, a).terminal_probability >= 0.5, "next state must be learned as terminal");
    }
    PlanOptions terminal_options;
    terminal_options.horizon = 4;
    terminal_options.trust_uncertainty = 1e9;
    const PlanResult terminal_plan = plan_with_imagination(terminal_model, observation, terminal_options);
    require(terminal_plan.found, "a legal action must be found in the terminal model");
    require(terminal_plan.rollout_steps == candidates, "terminal next state must stop each candidate after one step");
}

/*
{
  "責務": {
    "test_planner_tie_break": "計画の候補選択の同点規則を検査する"
  },
  "処理": [
    "found が false なら最初の候補を採用する",
    "評価値が大きい候補を採用する",
    "同点なら行動 index が小さい候補を採用する",
    "同点で大きい index は採用しない"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": {},
  "副作用": {}
}
*/
void test_planner_tie_break() {
    require(prefer_plan_candidate(0.0, 5, false, 0.0, 0), "the first candidate must be taken when nothing is found");
    require(prefer_plan_candidate(1.5, 2, true, 1.0, 0), "a higher score must win regardless of index");
    require(!prefer_plan_candidate(0.5, 1, true, 1.0, 0), "a lower score must not win");
    require(prefer_plan_candidate(1.0, 1, true, 1.0, 3), "a tie must pick the smaller index");
    require(!prefer_plan_candidate(1.0, 4, true, 1.0, 3), "a tie with a larger index must not win");
    require(!prefer_plan_candidate(1.0, 3, true, 1.0, 3), "the same action must not replace itself");
}

/*
{
  "責務": {
    "test_muscle_memory": "頻出 transition の skill 化と採用条件を検査する"
  },
  "処理": [
    "十分な回数と低誤差で採用される",
    "回数不足と高誤差では採用されない",
    "不確実性が高いと Planning になる",
    "不正な誤差を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": [
    "条件違反は runtime_error"
  ],
  "副作用": {}
}
*/
void test_muscle_memory() {
    MuscleMemory memory(3, 0.05);
    const std::vector<double> latent = {0.10, -0.42, 0.33};
    require(!memory.lookup(latent).has_value(), "empty memory must not hit");
    memory.record(latent, 2, 0.01);
    memory.record(latent, 2, 0.02);
    require(!memory.lookup(latent).has_value(), "hits below threshold must not be used");
    memory.record(latent, 2, 0.01);
    const std::optional<std::size_t> hit = memory.lookup(latent);
    require(hit.has_value() && *hit == 2, "frequent low-error skill must be used");
    require(memory.size() == 1, "one key expected");

    MuscleMemory noisy(1, 0.05);
    noisy.record(latent, 1, 0.5);
    require(!noisy.lookup(latent).has_value(), "high-error skill must not be used");

    require(choose_mode(true, 0.1, 0.5) == DecisionMode::FastMuscle, "known and certain uses muscle memory");
    require(choose_mode(true, 0.9, 0.5) == DecisionMode::Planning, "uncertain state uses planning");
    require(choose_mode(false, 0.0, 0.5) == DecisionMode::Planning, "unknown state uses planning");

    bool thrown = false;
    try {
        memory.record(latent, 0, -1.0);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "negative prediction error must be rejected");
}

/*
{
  "責務": {
    "test_priority_curriculum": "SamplingPriority の式と選択を検査する"
  },
  "処理": [
    "式どおりの和を確認する",
    "最大候補を選ぶ",
    "同点は小さい index を選ぶ",
    "空入力と負の値を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": [
    "条件違反は runtime_error"
  ],
  "副作用": {}
}
*/
void test_priority_curriculum() {
    const PriorityTerms terms{1.0, 2.0, 3.0, 4.0, 5.0};
    require(sampling_priority(terms, PriorityWeights{}) == 15.0, "default weights must give the plain sum");

    PriorityWeights weights;
    weights.model_error = 0.0;
    require(sampling_priority(terms, weights) == 13.0, "weight must scale its term (15 - 2)");

    const std::vector<PriorityTerms> candidates = {
        {0.5, 0.1, 0.1, 0.1, 0.1},
        {0.1, 0.9, 0.9, 0.1, 0.1},
        {0.1, 0.9, 0.9, 0.1, 0.1},
    };
    require(select_by_priority(candidates, PriorityWeights{}) == 1, "ties must pick the lowest index");

    bool thrown = false;
    try {
        select_by_priority({}, PriorityWeights{});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "empty candidates must be rejected");

    thrown = false;
    try {
        sampling_priority(PriorityTerms{-1.0, 0.0, 0.0, 0.0, 0.0}, PriorityWeights{});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "negative term must be rejected");
}

/*
{
  "責務": {
    "test_variant_shock": "variant change を予測誤差の急増として検知し、予算を一時的に増やすことを検査する"
  },
  "処理": [
    "安定した誤差では shock しないことを確認する",
    "急増で shock と予算2倍を確認する",
    "boost が時間で元に戻ることを確認する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": [
    "条件違反は runtime_error"
  ],
  "副作用": {}
}
*/
void test_variant_shock() {
    VariantShockDetector detector(0.2, 3.0, 2);
    for (int i = 0; i < 10; ++i)
        require(!detector.observe(0.1), "stable error must not be a shock");
    require(detector.search_budget_multiplier() == 1, "stable state keeps normal budget");
    require(detector.observe(1.0), "error spike must be detected as shock");
    require(detector.search_budget_multiplier() == 2, "shock doubles the search budget");
    require(!detector.observe(0.1), "second step is not a new shock");
    require(!detector.observe(0.1), "third step is not a new shock");
    require(detector.search_budget_multiplier() == 1, "boost must expire after boost_steps");
}

/*
{
  "責務": {
    "test_transfer": "cross-game transfer で encoder と dynamics が引き継がれ、行動と head が再初期化されることを検査する"
  },
  "処理": [
    "別 seed の転移元と転移先を作る",
    "転移後に encoder の出力が一致することを確認する",
    "次元不一致を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": [
    "条件違反は runtime_error"
  ],
  "副作用": {}
}
*/
void test_transfer() {
    const std::vector<Transition> data = make_trajectory(80, 51);
    LatentWorldModel source(make_config(standard_profile(), 100));
    source.train(data, 3);
    LatentWorldModel target(make_config(standard_profile(), 200));
    const std::vector<double> observation = {0.3, 0.2, -0.1, 0.4};
    require(source.encode(observation) != target.encode(observation), "different seeds must give different encoders");
    target.transfer_from(source);
    require(source.encode(observation) == target.encode(observation), "transfer must copy the encoder");

    ModelConfig other = make_config(standard_profile(), 300);
    other.observation_dim = 5;
    LatentWorldModel mismatch(other);
    bool thrown = false;
    try {
        mismatch.transfer_from(source);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "observation dimension mismatch must be rejected in transfer");
}

/*
{
  "責務": {
    "test_backend_selection": "GPU 有無でバックエンドが自動選択され、CPU と GPU が同等であることを検査する"
  },
  "処理": [
    "select_backend の結果と gpu_detected の整合を確認する",
    "GPU 未検出なら CPU を選んだことを確認する",
    "GPU 検出時は CPU 基準実装と matvec の結果を比較する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {"標準出力": "選択理由を出力する"},
  "エラー": ["期待が偽なら runtime_error"]
}
*/
void test_backend_selection() {
    BackendSelection selection;
    const auto backend = select_backend(&selection);
    require(backend != nullptr, "バックエンドが null");
    std::cout << "backend: " << selection.reason << '\n';
    require(backend->kind() == selection.kind, "kind と selection が不一致");
    const auto cpu = make_cpu_backend();
    const std::vector<double> w = {1, 2, 3, 4, 5, 6};
    const std::vector<double> x = {0.5, -1.0, 2.0};
    const auto expected = cpu->matvec(w, 2, 3, x);
    require(std::fabs(expected[0] - 4.5) < 1e-12 && std::fabs(expected[1] - 9.0) < 1e-12, "CPU matvec が不正");
    bool rejected = false;
    try {
        cpu->matvec(w, 2, 2, x);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "サイズ不一致を拒否していない");
    if (!selection.gpu_detected) {
        require(selection.kind == BackendKind::Cpu, "GPU 未検出なのに CPU を選んでいない");
        require(selection.reason.find("GPU 未検出で CPU を選択") != std::string::npos, "理由が不正");
        require(make_cuda_backend() == nullptr, "GPU 未検出なのに CUDA 実装がある");
        return;
    }
    require(selection.kind == BackendKind::Cuda, "GPU 検出時に CUDA を選んでいない");
    const auto got = backend->matvec(w, 2, 3, x);
    for (std::size_t i = 0; i < expected.size(); ++i)
        require(std::fabs(got[i] - expected[i]) < 1e-9, "CUDA と CPU の結果が不一致");
}

/*
{
  "責務": {
    "test_compute_profile_limits": "GTX1080 Standard の上限が学習と計画の大きさを制限することを検査する"
  },
  "処理": [
    "Standard の rollout 上限で想像 step が超えないことを確認する",
    "0 の上限を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "エラー": [
    "条件違反は runtime_error"
  ],
  "副作用": {}
}
*/
void test_compute_profile_limits() {
    ComputeProfile tiny = standard_profile();
    tiny.max_rollout = 2;
    tiny.top_k_actions = 3;
    WorldModelEnsemble ensemble(make_config(tiny, 17));
    PlanOptions options;
    options.horizon = 10;
    options.trust_uncertainty = 1e9;
    const PlanResult result = plan_with_imagination(ensemble, {0.1, 0.2, 0.3, 0.4}, options);
    require(result.rollout_steps <= 3 * 2, "rollout must be capped by profile top-k and max_rollout");

    ComputeProfile zero = standard_profile();
    zero.max_batch = 0;
    bool thrown = false;
    try {
        LatentWorldModel model(make_config(zero, 1));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "zero batch limit must be rejected");
}

} /* namespace */

/*
{
  "責務": {
    "test_failure_and_benchmark_names": "失敗様式と Pure ベンチマークの名前が設計書の表記と一致し、定義外を拒否することを検査する"
  },
  "処理": [
    "失敗様式12種の名前が一意で大文字スネークケースであることを確認する",
    "既知の名前と一致することを確認する",
    "定義外の値を渡すと例外になることを確認する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {},
  "エラー": ["期待が偽なら runtime_error"]
}
*/
void test_failure_and_benchmark_names() {
    const std::vector<std::pair<FailureMode, std::string>> expected = {
        {FailureMode::MuscleMemoryWrong, "MUSCLE_MEMORY_WRONG"},
        {FailureMode::LatentRuleAliasing, "LATENT_RULE_ALIASING"},
        {FailureMode::ModelExploitation, "MODEL_EXPLOITATION"},
        {FailureMode::ImaginationDrift, "IMAGINATION_DRIFT"},
        {FailureMode::ActionSpaceBlindness, "ACTION_SPACE_BLINDNESS"},
        {FailureMode::PredictionConfidentlyWrong, "PREDICTION_CONFIDENTLY_WRONG"},
        {FailureMode::NoveltyAddiction, "NOVELTY_ADDICTION"},
        {FailureMode::StrongOpponentTunnel, "STRONG_OPPONENT_TUNNEL"},
        {FailureMode::WeakOpponentOverfit, "WEAK_OPPONENT_OVERFIT"},
        {FailureMode::TransferNegative, "TRANSFER_NEGATIVE"},
        {FailureMode::VariantShockFailure, "VARIANT_SHOCK_FAILURE"},
        {FailureMode::ComputeDrownedByWorldModel, "COMPUTE_DROWNED_BY_WORLD_MODEL"},
    };
    std::vector<std::string> seen;
    for (const auto& [mode, name] : expected) {
        require(failure_mode_name(mode) == name, "失敗様式の名前が設計書と不一致: " + name);
        seen.push_back(name);
    }
    std::sort(seen.begin(), seen.end());
    require(std::adjacent_find(seen.begin(), seen.end()) == seen.end(), "失敗様式の名前が重複");
    require(std::size(expected) == 12, "失敗様式は Issue #331 の12種であること");

    require(pure_benchmark_name(PureBenchmark::LatentGameDiscoveryV1) == "pure_latent_game_discovery_v1",
            "pure_latent_game_discovery_v1 の名前が不一致");
    require(pure_benchmark_name(PureBenchmark::WorldModelRuleLearningV1) == "pure_world_model_rule_learning_v1",
            "pure_world_model_rule_learning_v1 の名前が不一致");

    bool thrown = false;
    try {
        (void)failure_mode_name(static_cast<FailureMode>(999));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "定義外の FailureMode を拒否すること");
    thrown = false;
    try {
        (void)pure_benchmark_name(static_cast<PureBenchmark>(999));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "定義外の PureBenchmark を拒否すること");
}

int main() {
    struct Case {
        const char* name;
        void (*run)();
    };
    const Case cases[] = {
        {"profiles", test_profiles},
        {"invalid_inputs", test_invalid_inputs},
        {"learning_and_heads", test_learning_and_heads},
        {"ensemble_uncertainty", test_ensemble_uncertainty},
        {"reality_check", test_reality_check},
        {"planner_trust_region", test_planner_trust_region},
        {"planner_edge_cases", test_planner_edge_cases},
        {"planner_tie_break", test_planner_tie_break},
        {"muscle_memory", test_muscle_memory},
        {"priority_curriculum", test_priority_curriculum},
        {"variant_shock", test_variant_shock},
        {"transfer", test_transfer},
        {"compute_profile_limits", test_compute_profile_limits},
        {"backend_selection", test_backend_selection},
        {"failure_and_benchmark_names", test_failure_and_benchmark_names},
    };
    int passed = 0;
    for (const Case& test_case : cases) {
        try {
            test_case.run();
            ++passed;
            std::cout << "PASS " << test_case.name << '\n';
        } catch (const std::exception& error) {
            std::cerr << "FAIL " << test_case.name << ": " << error.what() << '\n';
            return 1;
        }
    }
    std::cout << "passed " << passed << " / " << std::size(cases) << '\n';
    return 0;
}
