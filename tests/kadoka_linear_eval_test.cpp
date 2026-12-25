#include "kadoka/linear_eval/linear_eval.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::linear_eval::accumulate_pairwise_gradient;
using kadoka::linear_eval::add_l2_regularization;
using kadoka::linear_eval::BoundKind;
using kadoka::linear_eval::collect_teacher_pairs;
using kadoka::linear_eval::CollectionOutcome;
using kadoka::linear_eval::FixedPairTrainingConfig;
using kadoka::linear_eval::IncrementalLinearScore;
using kadoka::linear_eval::judge_search_order;
using kadoka::linear_eval::LeafCandidate;
using kadoka::linear_eval::LeafEvidence;
using kadoka::linear_eval::LinearEvaluator;
using kadoka::linear_eval::pairwise_softplus_loss;
using kadoka::linear_eval::PairwiseTrainingPair;
using kadoka::linear_eval::SearchOrderJudgement;
using kadoka::linear_eval::SearchValue;
using kadoka::linear_eval::SparseFeatureEntry;
using kadoka::linear_eval::SparseFeatures;
using kadoka::linear_eval::train_fixed_pairs;

/* {
  "責務": ["require: Releaseでも回帰条件を評価し、失敗理由を報告する"],
  "処理": ["1: 条件が偽なら例外を送出する"],
  "引数": ["condition: 期待条件", "message: 失敗理由"],
  "戻り値": ["なし"],
  "副作用": ["なし"],
  "エラー": ["条件が偽なら runtime_error"]
} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": ["near: 2つの実数が許容誤差内で一致するかを判定する"],
  "処理": ["1: 絶対誤差と相対誤差の大きい方が tolerance 以下か確認する"],
  "引数": ["a: 比較値", "b: 比較値", "tolerance: 許容誤差"],
  "戻り値": ["一致すれば true"],
  "副作用": ["なし"],
  "エラー": ["なし"]
} */
bool near(const double a, const double b, const double tolerance) {
    const double scale = std::max(1.0, std::max(std::fabs(a), std::fabs(b)));
    return std::fabs(a - b) <= tolerance * scale;
}

/* {
  "責務": ["random_features: 乱数で疎特徴を作る（添字は重複しない）"],
  "処理": ["1: 添字を shuffle して先頭 count 個を選ぶ 2: 値を一様乱数で与える"],
  "引数": ["rng: 乱数生成器", "feature_count: 重みの個数", "count: 特徴数"],
  "戻り値": ["疎特徴"],
  "副作用": ["rng の状態を進める"],
  "エラー": ["なし"]
} */
SparseFeatures random_features(std::mt19937& rng, const std::size_t feature_count, const std::size_t count) {
    std::vector<std::uint32_t> indices(feature_count);
    for (std::size_t i = 0; i < feature_count; ++i) {
        indices[i] = static_cast<std::uint32_t>(i);
    }
    std::shuffle(indices.begin(), indices.end(), rng);
    std::uniform_real_distribution<double> value_dist(-1.0, 1.0);
    SparseFeatures features;
    for (std::size_t i = 0; i < count; ++i) {
        features.push_back(SparseFeatureEntry{indices[i], value_dist(rng)});
    }
    return features;
}

/* {
  "責務": ["expect_throw: 例外が送出されることを検査する"],
  "処理": ["1: 関数を実行し、例外の有無を確認する"],
  "引数": ["action: 実行する処理", "message: 失敗時の理由"],
  "戻り値": ["なし"],
  "副作用": ["なし"],
  "エラー": ["例外が送出されなければ runtime_error"]
} */
template <typename Action> void expect_throw(Action action, const std::string& message) {
    bool thrown = false;
    try {
        action();
    } catch (const std::exception&) {
        thrown = true;
    }
    require(thrown, message);
}

/* {
  "責務": ["test_evaluate: 内積の値と初期重み0、重み増分の反映を検査する"],
  "処理": ["1: 既知の値で内積を比較する 2: add_to_weights 後の内積を比較する 3: 範囲外・重複・非有限・個数違いを拒否する"],
  "引数": ["なし"],
  "戻り値": ["なし"],
  "副作用": ["なし"],
  "エラー": ["条件が崩れれば runtime_error"]
} */
void test_evaluate() {
    LinearEvaluator zero(4);
    require(zero.feature_count() == 4, "重みの個数が一致しません");
    require(near(zero.evaluate({{0, 2.0}, {3, -5.0}}), 0.0, 1e-12), "初期重み0の評価値が0になりません");

    LinearEvaluator evaluator(std::vector<double>{1.0, 2.0, -3.0});
    require(near(evaluator.evaluate({{0, 1.0}, {2, 2.0}}), -5.0, 1e-12), "内積が一致しません");
    require(near(evaluator.evaluate({}), 0.0, 1e-12), "空の特徴の評価値が0になりません");

    evaluator.add_to_weights({0.5, 0.0, 1.0});
    require(near(evaluator.evaluate({{0, 1.0}, {2, 2.0}}), -2.5, 1e-12), "重み増分が反映されません");

    expect_throw([&] { static_cast<void>(evaluator.evaluate({{3, 1.0}})); }, "範囲外の添字を拒否しません");
    expect_throw([&] { static_cast<void>(evaluator.evaluate({{1, 1.0}, {1, 2.0}})); }, "重複した添字を拒否しません");
    expect_throw([&] { static_cast<void>(evaluator.evaluate({{1, std::nan("")}})); }, "NaN の特徴値を拒否しません");
    expect_throw([&] { evaluator.add_to_weights({1.0}); }, "増分の個数違いを拒否しません");
    expect_throw([] { const LinearEvaluator bad(std::vector<double>{1.0, INFINITY}); }, "無限大の重みを拒否しません");
}

/* {
  "責務": ["test_incremental: 差分更新の評価値が全件計算と一致することを、乱数の add/remove 列で検査する"],
  "処理": ["1: 固定 seed で add と remove を繰り返す 2: 各段で score と full_recompute を比較する 3: 重み変更後は recompute で一致させる"],
  "引数": ["なし"],
  "戻り値": ["なし"],
  "副作用": ["なし"],
  "エラー": ["差分と全件計算が許容誤差を超えると runtime_error"]
} */
void test_incremental() {
    constexpr std::size_t kFeatureCount = 64;
    std::mt19937 rng(439);
    std::uniform_real_distribution<double> weight_dist(-2.0, 2.0);
    std::vector<double> weights(kFeatureCount);
    for (double& weight : weights) {
        weight = weight_dist(rng);
    }
    LinearEvaluator evaluator(weights);
    IncrementalLinearScore incremental(evaluator);
    std::vector<SparseFeatures> active;
    for (int step = 0; step < 300; ++step) {
        const bool can_remove = !active.empty();
        if (!can_remove || (rng() % 3) != 0) {
            SparseFeatures features = random_features(rng, kFeatureCount, 1 + rng() % 6);
            incremental.add(features);
            active.push_back(features);
        } else {
            const std::size_t pick = rng() % active.size();
            incremental.remove(active[pick]);
            active.erase(active.begin() + static_cast<std::ptrdiff_t>(pick));
        }
        require(near(incremental.score(), incremental.full_recompute(), 1e-9), "差分更新と全件計算が一致しません");
    }

    /* 重みを変えた後は recompute で再同期する。 */
    evaluator.add_to_weights(std::vector<double>(kFeatureCount, 0.25));
    incremental.recompute();
    require(near(incremental.score(), incremental.full_recompute(), 1e-9), "recompute 後に一致しません");

    expect_throw([&] { incremental.add({{static_cast<std::uint32_t>(kFeatureCount), 1.0}}); },
                 "差分更新で範囲外の添字を拒否しません");
}

/* {
  "責務": ["test_loss_values: softplus 損失の既知値、単調性、極端な差での安定性を検査する"],
  "処理": ["1: 差0で log 2 を確認する 2: 教師が高いほど損失が小さいことを確認する 3: 極端な差で NaN と無限大が出ないことを確認する 4: 不正な tau を拒否する"],
  "引数": ["なし"],
  "戻り値": ["なし"],
  "副作用": ["なし"],
  "エラー": ["条件が崩れれば runtime_error"]
} */
void test_loss_values() {
    require(near(pairwise_softplus_loss(1.0, 1.0, 0.5), std::log(2.0), 1e-12), "差0の損失が log 2 になりません");
    require(pairwise_softplus_loss(2.0, 0.0, 1.0) < pairwise_softplus_loss(0.0, 0.0, 1.0),
            "教師手が高いほど損失が小さくなりません");
    const double huge = pairwise_softplus_loss(-1000.0, 1000.0, 1.0);
    require(std::isfinite(huge) && near(huge, 2000.0, 1e-9), "大きな差で損失が安定しません");
    const double reversed = pairwise_softplus_loss(1000.0, -1000.0, 1.0);
    require(std::isfinite(reversed) && reversed >= 0.0 && reversed < 1e-12, "教師手が十分高い場合の損失が安定しません");
    expect_throw([] { static_cast<void>(pairwise_softplus_loss(0.0, 0.0, 0.0)); }, "tau=0 を拒否しません");
    expect_throw([] { static_cast<void>(pairwise_softplus_loss(0.0, 0.0, -1.0)); }, "負の tau を拒否しません");
    expect_throw([] { static_cast<void>(pairwise_softplus_loss(0.0, 0.0, INFINITY)); }, "無限大の tau を拒否しません");
}

/* {
  "責務": ["test_pairwise_gradient: 特徴差の勾配が有限差分と一致し、1ステップで損失が減ることを検査する"],
  "処理": ["1: 乱数の重みと特徴で勾配を求める 2: 各重みを中心差分で数値微分して比較する 3: 小さな降下ステップで損失が減ることを確認する"],
  "引数": ["なし"],
  "戻り値": ["なし"],
  "副作用": ["なし"],
  "エラー": ["勾配が一致しない、または損失が減らない場合は runtime_error"]
} */
void test_pairwise_gradient() {
    constexpr std::size_t kFeatureCount = 24;
    constexpr double kTau = 0.5;
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> weight_dist(-1.0, 1.0);
    std::vector<double> weights(kFeatureCount);
    for (double& weight : weights) {
        weight = weight_dist(rng);
    }
    const SparseFeatures teacher = random_features(rng, kFeatureCount, 5);
    const SparseFeatures alternative = random_features(rng, kFeatureCount, 7);

    auto loss_at = [&](const std::vector<double>& w) {
        const LinearEvaluator evaluator(w);
        return pairwise_softplus_loss(evaluator.evaluate(teacher), evaluator.evaluate(alternative), kTau);
    };

    const LinearEvaluator evaluator(weights);
    std::vector<double> gradient(kFeatureCount, 0.0);
    const double loss = accumulate_pairwise_gradient(evaluator, teacher, alternative, kTau, gradient);
    require(near(loss, loss_at(weights), 1e-12), "勾配関数の損失が損失関数と一致しません");

    constexpr double kStep = 1e-6;
    for (std::size_t i = 0; i < kFeatureCount; ++i) {
        std::vector<double> plus = weights;
        std::vector<double> minus = weights;
        plus[i] += kStep;
        minus[i] -= kStep;
        const double numeric = (loss_at(plus) - loss_at(minus)) / (2.0 * kStep);
        require(near(gradient[i], numeric, 1e-6), "勾配が有限差分と一致しません");
    }

    std::vector<double> step(kFeatureCount);
    for (std::size_t i = 0; i < kFeatureCount; ++i) {
        step[i] = -0.05 * gradient[i];
    }
    LinearEvaluator updated = evaluator;
    updated.add_to_weights(step);
    require(loss_at(updated.weights()) < loss, "降下ステップで損失が減りません");

    std::vector<double> wrong_size(kFeatureCount - 1, 0.0);
    expect_throw([&] { accumulate_pairwise_gradient(evaluator, teacher, alternative, kTau, wrong_size); },
                 "勾配の個数違いを拒否しません");
}

/* {
  "責務": ["test_l2: L2 正則化の値と勾配 lambda*w、不正な lambda の拒否を検査する"],
  "処理": ["1: 既知の重みで値と勾配を比較する 2: 負の lambda を拒否する"],
  "引数": ["なし"],
  "戻り値": ["なし"],
  "副作用": ["なし"],
  "エラー": ["条件が崩れれば runtime_error"]
} */
void test_l2() {
    const LinearEvaluator evaluator(std::vector<double>{3.0, -4.0});
    std::vector<double> gradient(2, 0.0);
    const double penalty = add_l2_regularization(evaluator, 0.1, gradient);
    require(near(penalty, 0.1 * 0.5 * 25.0, 1e-12), "L2 正則化の値が一致しません");
    require(near(gradient[0], 0.3, 1e-12) && near(gradient[1], -0.4, 1e-12), "L2 正則化の勾配が一致しません");
    expect_throw([&] { add_l2_regularization(evaluator, -0.1, gradient); }, "負の lambda を拒否しません");
}

/* {
  "責務": ["test_same_features: 教師手と代替手の特徴が同じなら損失が log 2、勾配が0、重みが不変であることを検査する"],
  "処理": ["1: 同じ疎特徴の組で勾配を求め、勾配が0であることを確認する 2: 同じ組で固定 PV 学習を行い、重みと目的値が変わらないことを確認する"],
  "引数": ["なし"],
  "戻り値": ["なし"],
  "副作用": ["なし"],
  "エラー": ["条件が崩れれば runtime_error"]
} */
void test_same_features() {
    const LinearEvaluator evaluator(std::vector<double>{0.5, -0.25, 1.0});
    const SparseFeatures same{{0, 1.0}, {2, 0.5}};
    std::vector<double> gradient(3, 0.0);
    const double loss = accumulate_pairwise_gradient(evaluator, same, same, 1.0, gradient);
    require(near(loss, std::log(2.0), 1e-12), "同じ特徴の損失が log 2 になりません");
    require(near(gradient[0], 0.0, 1e-12) && near(gradient[1], 0.0, 1e-12) && near(gradient[2], 0.0, 1e-12),
            "同じ特徴の勾配が0になりません");

    LinearEvaluator trained = evaluator;
    const std::vector<PairwiseTrainingPair> pairs{{same, same}};
    const std::vector<double> objectives = train_fixed_pairs(trained, pairs, FixedPairTrainingConfig{1.0, 0.1, 0.0, 3});
    require(near(objectives.front(), std::log(2.0), 1e-12), "同じ特徴の目的値が log 2 になりません");
    require(near(trained.weights()[0], 0.5, 1e-12) && near(trained.weights()[1], -0.25, 1e-12) &&
                near(trained.weights()[2], 1.0, 1e-12),
            "同じ特徴の学習で重みが変わりました");
}

/* {
  "責務": ["test_fixed_pair_training: 教師優位の組で目的値が単調に減ること、役割を入れ替えると更新の符号が反転することを検査する"],
  "処理": ["1: 教師の特徴が index 0、代替が index 1 の組で学習し、目的値が単調非増加で減ることを確認する 2: 役割を入れ替えた組で1エポック学習し、重みの更新が逆向きになることを確認する 3: 空の組と不正な学習率を拒否する"],
  "引数": ["なし"],
  "戻り値": ["なし"],
  "副作用": ["なし"],
  "エラー": ["条件が崩れれば runtime_error"]
} */
void test_fixed_pair_training() {
    const SparseFeatures teacher{{0, 1.0}};
    const SparseFeatures alternative{{1, 1.0}};
    const std::vector<PairwiseTrainingPair> pairs{{teacher, alternative}};

    LinearEvaluator forward(std::vector<double>(2, 0.0));
    const std::vector<double> objectives =
        train_fixed_pairs(forward, pairs, FixedPairTrainingConfig{1.0, 0.1, 0.0, 30});
    require(objectives.size() == 30, "エポック数と目的値の個数が一致しません");
    for (std::size_t i = 1; i < objectives.size(); ++i) {
        require(objectives[i] <= objectives[i - 1] + 1e-12, "目的値が単調に減りません");
    }
    require(objectives.back() < objectives.front(), "学習後も目的値が減りません");
    require(forward.weights()[0] > 0.0 && forward.weights()[1] < 0.0, "教師手の特徴の重みが増えません");

    const std::vector<PairwiseTrainingPair> swapped{{alternative, teacher}};
    LinearEvaluator reversed(std::vector<double>(2, 0.0));
    static_cast<void>(train_fixed_pairs(reversed, swapped, FixedPairTrainingConfig{1.0, 0.1, 0.0, 1}));
    require(near(reversed.weights()[0], -0.05, 1e-12) && near(reversed.weights()[1], 0.05, 1e-12),
            "役割の入れ替えで更新の符号が反転しません");

    LinearEvaluator single(std::vector<double>(2, 0.0));
    static_cast<void>(train_fixed_pairs(single, pairs, FixedPairTrainingConfig{1.0, 0.1, 0.0, 1}));
    require(near(single.weights()[0], 0.05, 1e-12) && near(single.weights()[1], -0.05, 1e-12),
            "1エポックの更新量が一致しません");

    expect_throw(
        [&] {
            LinearEvaluator target(std::vector<double>(2, 0.0));
            static_cast<void>(
                train_fixed_pairs(target, std::vector<PairwiseTrainingPair>{}, FixedPairTrainingConfig{}));
        },
        "空の組を拒否しません");
    expect_throw(
        [&] {
            LinearEvaluator target(std::vector<double>(2, 0.0));
            static_cast<void>(train_fixed_pairs(target, pairs, FixedPairTrainingConfig{1.0, 0.0, 0.0, 1}));
        },
        "学習率0を拒否しません");
}

/* {
  "責務": ["test_search_order: 境界種別による探索値の大小判定が、確定する場合と保留する場合を正しく分けることを検証する"],
  "処理": ["1: 正確値同士の大小と同点を検査する 2: 下界・上界と正確値の組で確定と保留を検査する 3: 非有限値を拒否することを検査する"],
  "引数": ["なし"],
  "戻り値": ["なし"],
  "副作用": ["失敗時は例外を送出する"],
  "エラー": ["期待と異なる判定や拒否漏れは require が例外を送出する"],
  "補足": ["Issue #439 の境界種別による比較可能性の検査（仮定ではなく区間判定の定義に基づく）"]
} */
void test_search_order() {
    const auto exact = [](double v) { return SearchValue{v, BoundKind::Exact}; };
    const auto lower = [](double v) { return SearchValue{v, BoundKind::Lower}; };
    const auto upper = [](double v) { return SearchValue{v, BoundKind::Upper}; };

    require(judge_search_order(exact(1.0), exact(0.5)) == SearchOrderJudgement::TeacherHigher,
            "正確値で教師が高い判定になりません");
    require(judge_search_order(exact(0.5), exact(1.0)) == SearchOrderJudgement::AlternativeHigher,
            "正確値で代替が高い判定になりません");
    require(judge_search_order(exact(1.0), exact(1.0)) == SearchOrderJudgement::Undecided, "同点が保留になりません");

    require(judge_search_order(lower(2.0), exact(1.0)) == SearchOrderJudgement::TeacherHigher,
            "下界の教師が確定しません");
    require(judge_search_order(exact(1.0), upper(0.5)) == SearchOrderJudgement::TeacherHigher,
            "上界の代替が確定しません");
    require(judge_search_order(lower(1.0), exact(1.0)) == SearchOrderJudgement::Undecided,
            "下界と同値の境界が保留になりません");
    require(judge_search_order(exact(1.0), upper(1.0)) == SearchOrderJudgement::Undecided,
            "上界と同値の境界が保留になりません");
    require(judge_search_order(upper(3.0), lower(0.0)) == SearchOrderJudgement::Undecided,
            "重なる区間が保留になりません");
    require(judge_search_order(lower(0.0), upper(3.0)) == SearchOrderJudgement::Undecided,
            "重なる区間が保留になりません");
    require(judge_search_order(lower(5.0), upper(-5.0)) == SearchOrderJudgement::TeacherHigher,
            "下界と上界の確定が反映されません");
    require(judge_search_order(upper(1.0), lower(2.0)) == SearchOrderJudgement::AlternativeHigher,
            "上界と下界の確定が反映されません");

    expect_throw([&] { static_cast<void>(judge_search_order(exact(std::nan("")), exact(0.0))); },
                 "NaN の探索値を拒否しません");
    expect_throw([&] { static_cast<void>(judge_search_order(lower(0.0), upper(INFINITY))); },
                 "無限大の探索値を拒否しません");
}

/* {
  "責務": ["test_collection: 教師手と代替手の PV 末端から、採用・除外・保留の規則と記録を検証する"],
  "処理": ["1: 教師手の不合法と末端欠損で局面全体が除外されることを確認する 2: 代替手ごとの採否と添字の記録を確認する 3: 採用組の特徴が教師と代替の末端であることを確認する 4: NaN の探索値を拒否することを確認する"],
  "引数": ["なし"],
  "戻り値": ["なし"],
  "副作用": ["なし"],
  "エラー": ["検証に失敗すると runtime_error"]
} */
void test_collection() {
    const SparseFeatures teacher_features{{0, 1.0}};
    const SparseFeatures alternative_features{{1, 2.0}};
    const auto leaf = [](double v, BoundKind bound, const SparseFeatures& features) {
        return LeafCandidate{true, LeafEvidence{features, SearchValue{v, bound}}};
    };
    const LeafCandidate illegal{false, LeafEvidence{teacher_features, SearchValue{1.0, BoundKind::Exact}}};
    const LeafCandidate no_leaf{true, std::nullopt};

    const auto illegal_teacher = collect_teacher_pairs(illegal, {leaf(0.0, BoundKind::Exact, alternative_features)});
    require(illegal_teacher.teacher_outcome == CollectionOutcome::TeacherIllegal, "不合法な教師手を除外しません");
    require(illegal_teacher.pairs.empty() && illegal_teacher.records.empty(), "教師手の除外で記録が残ります");

    const auto missing_teacher = collect_teacher_pairs(no_leaf, {leaf(0.0, BoundKind::Exact, alternative_features)});
    require(missing_teacher.teacher_outcome == CollectionOutcome::TeacherLeafMissing, "教師の末端欠損を除外しません");
    require(missing_teacher.pairs.empty() && missing_teacher.records.empty(), "末端欠損で記録が残ります");

    const LeafCandidate teacher = leaf(1.0, BoundKind::Exact, teacher_features);
    const std::vector<LeafCandidate> alternatives{
        leaf(0.5, BoundKind::Exact, alternative_features), // 0: 教師が真に高い
        leaf(2.0, BoundKind::Exact, alternative_features), // 1: 代替が真に高い
        leaf(1.0, BoundKind::Exact, alternative_features), // 2: 同点
        LeafCandidate{false, LeafEvidence{alternative_features, SearchValue{0.0, BoundKind::Exact}}}, // 3: 不合法
        LeafCandidate{true, std::nullopt},                                                            // 4: 末端欠損
        leaf(-3.0, BoundKind::Upper, alternative_features), // 5: 上界で教師が確定
    };
    const auto result = collect_teacher_pairs(teacher, alternatives);
    require(result.teacher_outcome == CollectionOutcome::Used, "利用可能な教師手が使われません");
    require(result.records.size() == alternatives.size(), "代替手ごとの記録数が一致しません");
    const std::vector<CollectionOutcome> expected{
        CollectionOutcome::Used,
        CollectionOutcome::AlternativeHigher,
        CollectionOutcome::Undecided,
        CollectionOutcome::AlternativeIllegal,
        CollectionOutcome::AlternativeLeafMissing,
        CollectionOutcome::Used,
    };
    for (std::size_t i = 0; i < expected.size(); ++i) {
        require(result.records[i].alternative_index == i, "記録の添字がずれています");
        require(result.records[i].outcome == expected[i], "代替手の採否が規則と一致しません");
    }
    require(result.pairs.size() == 2, "採用組の件数が一致しません");
    require(result.pairs[0].teacher.size() == 1 && result.pairs[0].teacher[0].index == 0 &&
                result.pairs[0].teacher[0].value == 1.0,
            "採用組の教師の特徴が末端ではありません");
    require(result.pairs[0].alternative.size() == 1 && result.pairs[0].alternative[0].index == 1 &&
                result.pairs[0].alternative[0].value == 2.0,
            "採用組の代替の特徴が末端ではありません");

    const auto lower_teacher = collect_teacher_pairs(leaf(2.0, BoundKind::Lower, teacher_features),
                                                     {leaf(1.0, BoundKind::Exact, alternative_features)});
    require(lower_teacher.records.size() == 1 && lower_teacher.records[0].outcome == CollectionOutcome::Used,
            "下界の教師が確定として採用されません");

    expect_throw(
        [&] {
            static_cast<void>(
                collect_teacher_pairs(teacher, {leaf(std::nan(""), BoundKind::Exact, alternative_features)}));
        },
        "NaN の代替探索値を拒否しません");
}

} /* namespace */

int main() {
    try {
        test_evaluate();
        test_incremental();
        test_loss_values();
        test_pairwise_gradient();
        test_l2();
        test_same_features();
        test_fixed_pair_training();
        test_search_order();
        test_collection();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_linear_eval_test 失敗: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_linear_eval_test 成功\n";
    return 0;
}
